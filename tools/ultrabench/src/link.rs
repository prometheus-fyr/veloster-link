//! The OCBM connection: over USB to the dongle, or over TCP to the fake dongle.
use ocbm_proto as p;
use std::io::{Read, Write};
use std::net::TcpStream;
use std::sync::atomic::{AtomicU32, Ordering};
use std::sync::{Arc, Mutex};
use std::time::Duration;

pub const VID: u16 = 0x1314;
pub const PID: u16 = 0x2d00;

enum Pipe {
    Usb { h: rusb::DeviceHandle<rusb::GlobalContext>, ep_in: u8, ep_out: u8 },
    Tcp(TcpStream),
}

/// Reading and writing may happen on different threads.
#[derive(Clone)]
pub struct Link {
    pipe: Arc<Pipe>,
    tx: Arc<Mutex<()>>,
    seq: Arc<AtomicU32>,
}

impl Link {
    pub fn tcp(s: TcpStream) -> std::io::Result<Self> {
        s.set_nodelay(true)?;
        s.set_read_timeout(Some(Duration::from_millis(5)))?;
        Ok(Self::new(Pipe::Tcp(s)))
    }

    pub fn usb() -> Result<Self, String> {
        let list = rusb::devices().map_err(|e| format!("USB: {e}"))?;
        let mut stock = false;
        for d in list.iter() {
            let Ok(dd) = d.device_descriptor() else { continue };
            if dd.vendor_id() != VID { continue }
            if dd.product_id() != PID { stock |= matches!(dd.product_id(), 0x1520 | 0x1521); continue }
            let cfg = d.active_config_descriptor().map_err(|e| format!("USB configuration: {e}"))?;
            for i in cfg.interfaces() {
                for alt in i.descriptors() {
                    let bulk = |dir| alt.endpoint_descriptors()
                        .find(|e| e.transfer_type() == rusb::TransferType::Bulk && e.direction() == dir).map(|e| e.address());
                    if let (Some(ep_in), Some(ep_out)) = (bulk(rusb::Direction::In), bulk(rusb::Direction::Out)) {
                        let h = d.open().map_err(|e| format!("the dongle is there but does not open ({e}). On Windows it needs the WinUSB driver, see README"))?;
                        h.claim_interface(alt.interface_number()).map_err(|e| format!("claim: {e}. Is another program using it?"))?;
                        return Ok(Self::new(Pipe::Usb { h, ep_in, ep_out }));
                    }
                }
            }
        }
        Err(if stock { "this dongle still runs Carlinkit's own firmware, not OCBM".into() } else { "no OCBM dongle (1314:2d00) found".into() })
    }

    fn new(p: Pipe) -> Self { Self { pipe: Arc::new(p), tx: Arc::default(), seq: Arc::default() } }

    /// One message; longer ones are split with the first / last marks.
    pub fn send(&self, ch: u16, payload: &[u8]) -> bool {
        let _one = self.tx.lock().unwrap();
        let n = payload.chunks(p::MAX_PAYLOAD).count().max(1);
        for i in 0..n {
            let part = &payload[i * p::MAX_PAYLOAD..payload.len().min((i + 1) * p::MAX_PAYLOAD)];
            let flags = if i == 0 { p::F_SOM } else { 0 } | if i + 1 == n { p::F_EOM } else { 0 };
            let mut f = Vec::with_capacity(p::HDR_LEN + part.len());
            p::frame_into(&mut f, ch, flags, self.seq.fetch_add(1, Ordering::Relaxed), part);
            if !self.write(&f) { return false }
        }
        true
    }

    fn write(&self, mut b: &[u8]) -> bool {
        match &*self.pipe {
            Pipe::Tcp(s) => { let mut s = s; s.write_all(b).is_ok() }
            Pipe::Usb { h, ep_out, .. } => {
                while !b.is_empty() {
                    match h.write_bulk(*ep_out, b, Duration::from_secs(2)) { Ok(n) if n > 0 => b = &b[n..], _ => return false }
                }
                true
            }
        }
    }

    /// Ok(0) = nothing within the timeout
    pub fn read(&self, buf: &mut [u8]) -> Result<usize, String> {
        match &*self.pipe {
            Pipe::Tcp(s) => match { let mut s = s; s.read(buf) } {
                Ok(0) => Err("closed".into()),
                Ok(n) => Ok(n),
                Err(e) if matches!(e.kind(), std::io::ErrorKind::WouldBlock | std::io::ErrorKind::TimedOut) => Ok(0),
                Err(e) => Err(e.to_string()),
            },
            Pipe::Usb { h, ep_in, .. } => match h.read_bulk(*ep_in, buf, Duration::from_millis(100)) {
                Ok(n) => Ok(n),
                Err(rusb::Error::Timeout) => Ok(0),
                Err(e) => Err(e.to_string()),
            },
        }
    }
}

/// A byte stream inside a channel: `[magic?][u32 BE length][message]`. Finds its place again after damage.
pub struct Messages { buf: Vec<u8>, magic: &'static [u8], max: usize }
impl Messages {
    pub fn new(magic: &'static [u8], max: usize) -> Self { Self { buf: Vec::new(), magic, max } }
    pub fn clear(&mut self) { self.buf.clear() }
    pub fn push(&mut self, b: &[u8]) { self.buf.extend_from_slice(b) }
    pub fn next(&mut self) -> Option<Vec<u8>> {
        let m = self.magic.len();
        loop {
            if self.buf.len() < m + 4 { return None }
            let len = u32::from_be_bytes(self.buf[m..m + 4].try_into().unwrap()) as usize;
            if self.buf[..m] != *self.magic || len == 0 || len > self.max { self.buf.remove(0); continue }
            if self.buf.len() < m + 4 + len { return None }
            let msg = self.buf[m + 4..m + 4 + len].to_vec();
            self.buf.drain(..m + 4 + len);
            return Some(msg);
        }
    }
}
