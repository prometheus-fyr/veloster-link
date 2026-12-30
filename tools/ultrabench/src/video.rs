//! The phone's picture: decrypt, turn into a plain H.264 stream, let ffmpeg decode it.
use chacha20poly1305::{ChaCha20Poly1305, KeyInit, aead::{Aead, Payload}};
use std::io::{Read, Write};
use std::process::{Child, ChildStdin, Command, Stdio};
use std::sync::{Arc, Mutex, atomic::{AtomicU64, Ordering}};

#[derive(Default)]
pub struct Decrypt { cipher: Option<ChaCha20Poly1305>, nal: usize, params: Vec<u8>, pub frames: u64, pub failed: u64 }

impl Decrypt {
    /// one message of the video channel → bytes for the decoder
    pub fn message(&mut self, m: &[u8]) -> Option<Vec<u8>> {
        let m = m.strip_prefix(b"SEAV")?;
        match *m.first()? {
            0 if m.len() >= 33 => {
                self.cipher = Some(ChaCha20Poly1305::new_from_slice(&m[1..33]).ok()?);
                None
            }
            1 if m.len() >= 137 => {
                let (seq, header, body) = (&m[1..9], &m[9..137], &m[137..]);
                match header[4] {
                    0 => {
                        let mut nonce = [0; 12];
                        nonce[4..].copy_from_slice(seq);
                        match self.cipher.as_ref()?.decrypt(&nonce.into(), Payload { msg: body, aad: header }) {
                            Ok(plain) => { self.frames += 1; Some(annexb(&plain, if self.nal == 0 { 4 } else { self.nal })) }
                            Err(_) => { self.failed += 1; None }
                        }
                    }
                    1 => { let (nal, sets) = avcc(body)?; self.nal = nal; self.params = sets.clone(); Some(sets) }
                    _ => None,
                }
            }
            _ => None,
        }
    }
}

/// the decoder description: length size, and the parameter sets as a plain stream. Refuses H.265.
fn avcc(b: &[u8]) -> Option<(usize, Vec<u8>)> {
    // the box may put the MP4 sample entry around it
    let b = match b.windows(4).position(|w| w == b"avcC") { Some(i) => &b[i + 4..], None => b };
    if b.len() < 7 || b[0] != 1 { return None }
    let (nal, mut at, mut out) = ((b[4] & 3) as usize + 1, 5, Vec::new());
    for mask in [0x1f, 0xff] {
        let n = *b.get(at)? & mask;
        at += 1;
        for _ in 0..n {
            let len = u16::from_be_bytes([*b.get(at)?, *b.get(at + 1)?]) as usize;
            out.extend_from_slice(&[0, 0, 0, 1]);
            out.extend_from_slice(b.get(at + 2..at + 2 + len)?);
            at += 2 + len;
        }
    }
    Some((nal, out))
}

fn annexb(b: &[u8], size: usize) -> Vec<u8> {
    let (mut at, mut out) = (0, Vec::with_capacity(b.len() + 16));
    while at + size <= b.len() {
        let len = b[at..at + size].iter().fold(0usize, |a, &x| a << 8 | x as usize);
        at += size;
        let end = (at + len).min(b.len());
        out.extend_from_slice(&[0, 0, 0, 1]);
        out.extend_from_slice(&b[at..end]);
        at = end;
    }
    out
}

pub struct Screen { pub w: usize, pub h: usize, pixels: Mutex<Vec<u32>>, pub count: AtomicU64 }
impl Screen {
    pub fn new(w: usize, h: usize) -> Arc<Self> {
        Arc::new(Self { w, h, pixels: Mutex::new(vec![0; w * h]), count: AtomicU64::new(0) })
    }
    pub fn copy_to(&self, to: &mut Vec<u32>) { to.clone_from(&self.pixels.lock().unwrap()) }
}

/// ffmpeg.exe as the decoder: H.264 in, pixels out into `screen`
pub struct Decoder { child: Child, input: Option<ChildStdin> }
impl Decoder {
    pub fn start(screen: Arc<Screen>) -> Result<Self, String> {
        let size = format!("{}:{}", screen.w, screen.h);
        let mut child = Command::new(std::env::var("FFMPEG").unwrap_or("ffmpeg".into()))
            .args(["-hide_banner", "-loglevel", "error", "-threads", "1", "-avioflags", "direct", "-flags", "low_delay", "-probesize", "32768",
                   "-analyzeduration", "0", "-f", "h264", "-i", "pipe:0", "-fps_mode", "passthrough", "-vf", &format!("scale={size}"),
                   "-f", "rawvideo", "-pix_fmt", "bgr0", "-flush_packets", "1", "pipe:1"])
            .stdin(Stdio::piped()).stdout(Stdio::piped()).stderr(Stdio::null()).spawn()
            .map_err(|e| format!("ffmpeg does not start ({e}). Install it, or set FFMPEG to its path"))?;
        let (input, mut out) = (child.stdin.take(), child.stdout.take().unwrap());
        std::thread::spawn(move || {
            let mut raw = vec![0u8; screen.w * screen.h * 4];
            while out.read_exact(&mut raw).is_ok() {
                let mut to = screen.pixels.lock().unwrap();
                for (d, s) in to.iter_mut().zip(raw.chunks_exact(4)) { *d = u32::from_le_bytes([s[0], s[1], s[2], 0]) }
                drop(to);
                screen.count.fetch_add(1, Ordering::Relaxed);
            }
        });
        Ok(Self { child, input })
    }
    pub fn feed(&mut self, b: &[u8]) -> bool { self.input.as_mut().is_some_and(|i| i.write_all(b).and_then(|_| i.flush()).is_ok()) }
}
impl Drop for Decoder { fn drop(&mut self) { self.input = None; let _ = self.child.kill(); let _ = self.child.wait(); } }

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn parameter_sets_and_lengths() {
        let c = [1, 100, 0, 31, 0xff, 0xe1, 0, 2, 0x67, 9, 1, 0, 1, 0x68];
        let (n, s) = avcc(&c).unwrap();
        assert_eq!((n, s), (4, vec![0, 0, 0, 1, 0x67, 9, 0, 0, 0, 1, 0x68]));
        assert!(avcc(&c[..9]).is_none(), "cut short");
        assert_eq!(annexb(&[0, 0, 0, 1, 7, 0, 0, 0, 9, 8], 4), [0, 0, 0, 1, 7, 0, 0, 0, 1, 8], "a length beyond the end");
    }
}
