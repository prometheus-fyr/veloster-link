//! ultrabench - CarPlay Ultra on the bench: a dongle running OCBM on a PC, this car's climate data, no car needed.
//!
//!   ultrabench                 window; ordinary CarPlay with climate in the dock
//!   ultrabench --ultra         ask the iPhone for CarPlay Ultra (forget the car on the phone before the first time)
//!   --size 1280x720            another screen than the car's 800x480
//!   --secs N                   stop after N seconds
//!   --tcp HOST:PORT            the fake dongle (fakebox) instead of USB
//!   --print                    only print the configuration
//!
//! Keys: up/down temperature, left/right fan, A auto, C A/C, O on/off, M airflow, K new key picture, Esc quit.
//! There is no sound and no microphone. Everything that matters also goes to ultrabench.log.
use ocbm_proto as p;
use std::io::Write;
use std::sync::mpsc::{Receiver, channel};
use std::time::{Duration, Instant};
use ultrabench::{car::Car, config, link::{Link, Messages}, video::{Decoder, Decrypt, Screen}};

enum Event { Control(Vec<u8>), Vehicle(Vec<u8>), Video(u64, u64, bool), Closed(String) }

struct Log(Option<std::fs::File>, Instant);
impl Log {
    fn say(&mut self, s: &str) {
        let line = format!("[{:8.2}] {s}", self.1.elapsed().as_secs_f32());
        println!("{line}");
        if let Some(f) = &mut self.0 { let _ = writeln!(f, "{line}"); }
    }
}

fn main() {
    let mut o = config::Options { w: 800, h: 480, fps: 30, ultra: false, night: false };
    let (mut tcp, mut secs, mut print) = (None, 0, false);
    let mut a = std::env::args().skip(1);
    while let Some(x) = a.next() {
        match x.as_str() {
            "--ultra" => o.ultra = true,
            "--print" => print = true,
            "--tcp" => tcp = a.next(),
            "--secs" => secs = a.next().and_then(|s| s.parse().ok()).unwrap_or(0),
            "--size" => match a.next().and_then(|s| { let (w, h) = s.split_once('x')?; Some((w.parse().ok()?, h.parse().ok()?)) }) {
                Some((w, h)) if (320..=1920).contains(&w) && (240..=1080).contains(&h) => (o.w, o.h) = (w, h),
                _ => quit("--size wants something like 800x480"),
            },
            _ => quit("unknown option; see the top of src/main.rs"),
        }
    }
    let mut car = Car::new(o.ultra);
    let yaml = config::yaml(&o, &car.description()).unwrap_or_else(|e| quit(&e));
    if print { println!("{yaml}"); return }

    let mut log = Log(std::fs::File::create("ultrabench.log").ok(), Instant::now());
    let link = match tcp {
        Some(t) => std::net::TcpStream::connect(t).and_then(Link::tcp).map_err(|e| e.to_string()),
        None => Link::usb(),
    }.unwrap_or_else(|e| quit(&e));
    let screen = Screen::new(o.w, o.h);
    let decoder = Decoder::start(screen.clone()).unwrap_or_else(|e| quit(&e));
    let (tx, rx) = channel();
    { let link = link.clone(); std::thread::spawn(move || receive(link, decoder, tx)); }

    if !hello(&link, &rx, &mut log) { quit("the dongle does not answer") }
    let now = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |d| d.as_secs());
    link.send(p::CH_CTRL, &[&[p::CT_SETTIME][..], &now.to_le_bytes()].concat());
    link.send(p::CH_CTRL, &p::subscribe_payload(yaml.as_bytes(), false));
    log.say(&format!("configuration sent: {}, {}x{}, {} bytes. Now pair the iPhone with the dongle over Bluetooth", if o.ultra { "Ultra" } else { "ordinary CarPlay" }, o.w, o.h, yaml.len()));
    run(&o, link, &rx, &mut car, &screen, &mut log, secs);
}

fn quit(s: &str) -> ! { eprintln!("ultrabench: {s}"); std::process::exit(2) }

fn hello(link: &Link, rx: &Receiver<Event>, log: &mut Log) -> bool {
    let nonce = (std::process::id() ^ std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(1, |d| d.subsec_nanos())).max(1);
    for _ in 0..3 {
        link.send(p::CH_CTRL, &[&[p::CT_HELLO, p::VERSION][..], &nonce.to_le_bytes(), b"ultrabench"].concat());
        let until = Instant::now() + Duration::from_millis(1500);
        while let Ok(e) = rx.recv_timeout(until.saturating_duration_since(Instant::now())) {
            match e {
                Event::Control(m) if m.len() >= 6 && m[0] == p::CT_HELLO_ACK => {
                    log.say(&format!("OCBM version {}, abilities {:#x}", m[1], u32::from_le_bytes(m[2..6].try_into().unwrap())));
                    return true;
                }
                Event::Closed(e) => { log.say(&format!("connection lost: {e}")); return false }
                _ => {}
            }
        }
    }
    false
}

/// everything from the dongle, on its own thread; the picture never waits for the window
fn receive(link: Link, mut decoder: Decoder, tx: std::sync::mpsc::Sender<Event>) {
    let (mut reasm, mut out, mut tmp) = (p::Reassembler::new(), vec![0; p::MAX_PAYLOAD], vec![0; 65536]);
    let (mut video, mut vehicle) = (Messages::new(b"", 8 << 20), Messages::new(b"DSTR", p::DS_SEAM_MAX));
    let (mut crypt, mut control) = (Decrypt::default(), Vec::new());
    loop {
        let n = match link.read(&mut tmp) { Ok(n) => n, Err(e) => { let _ = tx.send(Event::Closed(e)); return } };
        reasm.push(&tmp[..n]);
        while let Some((ch, flags, n)) = reasm.next(&mut out) {
            let b = &out[..n];
            match ch {
                p::CH_VIDEO => {
                    if flags & p::F_NEW_SOURCE != 0 { video.clear() }
                    video.push(b);
                    while let Some(m) = video.next() {
                        let (ok, bad) = (crypt.frames, crypt.failed);
                        let ran = crypt.message(&m).is_none_or(|d| decoder.feed(&d));
                        if (crypt.frames, crypt.failed) != (ok, bad) && tx.send(Event::Video(crypt.frames, crypt.failed, ran)).is_err() { return }
                    }
                }
                p::CH_DATASTREAM => { vehicle.push(b); while let Some(m) = vehicle.next() { if tx.send(Event::Vehicle(m)).is_err() { return } } }
                p::CH_CTRL => {
                    if flags & p::F_SOM != 0 { control.clear() }
                    control.extend_from_slice(b);
                    if flags & p::F_EOM != 0 && tx.send(Event::Control(std::mem::take(&mut control))).is_err() { return }
                }
                _ => {}
            }
        }
    }
}

fn run(o: &config::Options, link: Link, rx: &Receiver<Event>, car: &mut Car, screen: &Screen, log: &mut Log, secs: u64) {
    use minifb::{Key, KeyRepeat, MouseButton, MouseMode, Window, WindowOptions};
    let mut w = Window::new("ultrabench", o.w, o.h, WindowOptions { resize: true, scale_mode: minifb::ScaleMode::AspectRatioStretch, ..Default::default() })
        .unwrap_or_else(|e| quit(&format!("no window: {e}")));
    w.set_target_fps(60);
    let (start, mut beat, mut pixels, mut shown) = (Instant::now(), Instant::now() - Duration::from_secs(1), vec![0u32; o.w * o.h], 0);
    let mut streams: Vec<(u32, bool)> = Vec::new();         // open vehicle streams, high priority or not
    let (mut frames, mut failed, mut finger, mut told) = (0, 0, None::<(u16, u16)>, false);
    let send = |stream: u32, m: &[u8]| link.send(p::CH_DATASTREAM, &p::ds_frame(&p::ds_data_encode(stream, *b"asyn", *b"cmnd", 0, 0, m)));
    while w.is_open() && !w.is_key_down(Key::Escape) && (secs == 0 || start.elapsed().as_secs() < secs) {
        if beat.elapsed() >= Duration::from_secs(1) { beat = Instant::now(); link.send(p::CH_CTRL, &[p::CT_HEARTBEAT]); }
        while let Ok(e) = rx.try_recv() {
            match e {
                Event::Control(m) if m.len() >= 2 && m[0] == p::CT_SESSION_EVENT => {
                    log.say(match m[1] { p::SEV_HOST_PRESENT => "dongle: ready", p::SEV_HOST_GONE => "dongle: stopped",
                        p::SEV_PHONE_PRESENT => "dongle: a phone is there", p::SEV_PHONE_ABSENT => "dongle: no phone", _ => "dongle: ?" });
                    if m[1] == p::SEV_PHONE_ABSENT { streams.clear() }
                }
                Event::Control(_) => {}
                Event::Vehicle(m) => match m[0] {
                    p::DS_OPEN if m.len() >= 45 => {
                        let (id, kind) = (u32::from_be_bytes(m[1..5].try_into().unwrap()), String::from_utf8_lossy(&m[9..45]).into_owned());
                        if kind == config::HIGH || kind == config::NORMAL { streams.push((id, kind == config::HIGH)); log.say(&format!("vehicle data channel {id} open: the iPhone wants climate data")) }
                    }
                    p::DS_CLOSE if m.len() >= 5 => { let id = u32::from_be_bytes(m[1..5].try_into().unwrap()); streams.retain(|s| s.0 != id); log.say(&format!("vehicle data channel {id} closed")) }
                    p::DS_ERR => log.say(&format!("the dongle could not pass on vehicle data: {:?}", &m[1..])),
                    _ => if let Some(d) = p::ds_data_decode(&m) {
                        let Some(s) = streams.iter().find(|s| s.0 == d.stream).copied() else { continue };
                        let (answers, line) = car.heard(s.1, d.payload);
                        log.say(&line);
                        for a in answers { send(s.0, &a); }
                    },
                },
                Event::Video(n, bad, ran) => {
                    if frames == 0 && n > 0 { log.say("first picture") }
                    if bad > failed && failed == 0 { log.say("a picture could not be decrypted") }
                    if !ran && !told { told = true; log.say("ffmpeg has ended; no more picture") }
                    (frames, failed) = (n, bad);
                }
                Event::Closed(e) => { log.say(&format!("connection lost: {e}")); return }
            }
        }
        let before = car.sim.clone();
        for k in w.get_keys_pressed(KeyRepeat::Yes) {
            match k {
                Key::Up => car.sim.warmer(5), Key::Down => car.sim.warmer(-5), Key::Right => car.sim.blow(1), Key::Left => car.sim.blow(-1),
                Key::A => car.sim.auto = !car.sim.auto, Key::C => car.sim.ac = !car.sim.ac, Key::O => car.sim.on = !car.sim.on, Key::M => car.sim.next_mode(),
                Key::K => { link.send(p::CH_INPUT, &[p::INPUT_KEYFRAME]); }
                _ => {}
            }
        }
        if car.sim != before {
            let news = car.changed();
            log.say(&format!("car: {}{}", car.sim.text(), if streams.is_empty() { "  (no phone listening)" } else { "" }));
            if let Some(s) = streams.iter().find(|s| s.1).or(streams.first()) { for m in news { send(s.0, &m); } }
        }
        let at = w.get_mouse_pos(MouseMode::Clamp).map(|(x, y)| ((x / o.w as f32 * 65535.0) as u16, (y / o.h as f32 * 65535.0) as u16));
        let down = w.get_mouse_down(MouseButton::Left);
        let phase = match (finger, at) {
            (None, Some(_)) if down => Some(p::TOUCH_DOWN), (Some(_), _) if !down => Some(p::TOUCH_UP),
            (Some(f), Some(a)) if f != a => Some(p::TOUCH_MOVE), _ => None };
        if let (Some(ph), Some((x, y))) = (phase, at.or(finger)) {
            let ([a, b], [c, d]) = (x.to_le_bytes(), y.to_le_bytes());
            link.send(p::CH_INPUT, &[p::INPUT_TOUCH, ph, a, b, c, d, 0]);
            finger = if ph == p::TOUCH_UP { None } else { Some((x, y)) };
        }
        let n = screen.count.load(std::sync::atomic::Ordering::Relaxed);
        if n != shown { shown = n; screen.copy_to(&mut pixels) }
        w.set_title(&format!("ultrabench  |  {}  |  pictures {frames}{}", car.sim.text(), if streams.is_empty() { "" } else { "  |  climate connected" }));
        if w.update_with_buffer(&pixels, o.w, o.h).is_err() { break }
    }
    link.send(p::CH_CTRL, &[p::CT_STOP]);
    log.say(&format!("end: {frames} pictures, {shown} shown, {failed} not decrypted"));
}
