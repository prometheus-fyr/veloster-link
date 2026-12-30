//! fakebox - plays an OCBM dongle with an iPhone behind it, for trying ultrabench without either.
//!   fakebox clip.h264      then: ultrabench --tcp 127.0.0.1:9900
//! It shows the clip, asks for the climate data the way a phone does, and prints what it is told. Built from OCBM's
//! protocol file and LIVI's message format; it cannot say whether a real iPhone would be content.
use chacha20poly1305::{ChaCha20Poly1305, KeyInit, aead::{Aead, Payload}};
use livi_vehicle::opack::{Value, dict};
use ocbm_proto as p;
use std::time::{Duration, Instant};
use ultrabench::{car::{opened, packed}, config, link::{Link, Messages}};

const NAMES: &[(i64, &str)] = &[(514, "on"), (515, "ac"), (520, "driver"), (534, "passenger"), (525, "fan"), (530, "auto"),
    (549, "upper"), (554, "middle"), (559, "lower"), (5634, "outside")];

fn ask(command: &str, values: Value) -> Vec<u8> {
    packed(&dict([("command", Value::str(command)), ("transactionID", Value::Int(7)), ("values", values)]))
}
fn text(v: &Value) -> String {
    match v { Value::Bool(b) => b.to_string(), Value::Int(n) => n.to_string(), Value::Real(f) => f.to_string(), _ => "...".into() }
}

fn main() {
    let clip = std::env::args().nth(1).map(|f| std::fs::read(f).expect("clip")).unwrap_or_default();
    let listen = std::net::TcpListener::bind("127.0.0.1:9900").expect("port 9900");
    println!("fake dongle on 127.0.0.1:9900");
    let link = Link::tcp(listen.accept().expect("accept").0).unwrap();
    let (mut r, mut out, mut tmp) = (p::Reassembler::new(), vec![0; p::MAX_PAYLOAD], vec![0; 65536]);
    let (mut ctl, mut ds, mut pictures, mut at, mut seq) = (Vec::new(), Messages::new(b"DSTR", p::DS_SEAM_MAX), Vec::new(), 0, 0u64);
    let key = ChaCha20Poly1305::new_from_slice(&[7; 32]).unwrap();
    let (mut next, mut started, mut beats, mut wrote) = (Instant::now(), None::<Instant>, 0, false);
    let vehicle = |m: &[u8]| link.send(p::CH_DATASTREAM, &p::ds_frame(m));
    let phone = |m: &[u8]| vehicle(&p::ds_data_encode(130, *b"asyn", *b"cmnd", 1, 0, m));
    loop {
        let n = match link.read(&mut tmp) { Ok(n) => n, Err(e) => { println!("host left: {e}; heartbeats {beats}"); return } };
        r.push(&tmp[..n]);
        while let Some((ch, flags, n)) = r.next(&mut out) {
            let b = out[..n].to_vec();
            match ch {
                p::CH_CTRL => {
                    if flags & p::F_SOM != 0 { ctl.clear() }
                    ctl.extend(b);
                    if flags & p::F_EOM == 0 { continue }
                    match ctl[0] {
                        p::CT_HELLO => { link.send(p::CH_CTRL, &[p::CT_HELLO_ACK, p::VERSION, 0x7f, 0, 0, 0, 0]); }
                        p::CT_HEARTBEAT => beats += 1,
                        p::CT_STOP => println!("STOP"),
                        p::CT_SUBSCRIBE => {
                            println!("configuration, {} bytes, theme {}", ctl.len(), String::from_utf8_lossy(&ctl).contains("theme_asset"));
                            for e in [p::SEV_HOST_PRESENT, p::SEV_PHONE_PRESENT] { link.send(p::CH_CTRL, &[p::CT_SESSION_EVENT, e]); }
                            for (id, uuid) in [(130u32, config::HIGH), (131, config::NORMAL)] {
                                vehicle(&[&[p::DS_OPEN][..], &id.to_be_bytes(), &1u32.to_be_bytes(), uuid.as_bytes()].concat());
                            }
                            phone(&ask("configRequest", Value::Null));
                            phone(&ask("registerRequest", Value::Array(NAMES.iter().map(|n| Value::Int(n.0)).collect())));
                            pictures = clip_messages(&clip, &key, &mut seq);
                            started = Some(Instant::now());
                        }
                        _ => {}
                    }
                }
                p::CH_INPUT => println!("input {b:?}"),
                p::CH_DATASTREAM => {
                    ds.push(&b);
                    while let Some(m) = ds.next() {
                        let d = p::ds_data_decode(&m).expect("DS_DATA");
                        assert_eq!((&d.kind, &d.msg_type, d.stream), (b"asyn", b"cmnd", 130));
                        let v = opened(d.payload).expect("OPACK");
                        let name = v.get("command").and_then(Value::as_str).unwrap();
                        let list = v.get("values").and_then(Value::as_dict).map(|d| d.iter().filter_map(|(k, v)| {
                            let k = k.as_int()?;
                            Some(format!("{}={}", NAMES.iter().find(|n| n.0 == k).map_or(k.to_string(), |n| n.1.into()), text(v)))
                        }).collect::<Vec<_>>().join(" ")).unwrap_or_default();
                        println!("iPhone hears {name}: {} B {list}", d.payload.len());
                    }
                }
                _ => {}
            }
        }
        // after two seconds the "phone" turns the temperature up: the car must answer with its own value
        if !wrote && started.is_some_and(|s| s.elapsed() > Duration::from_secs(2)) {
            wrote = true;
            phone(&ask("writeRequest", Value::Dict(vec![(Value::Int(520), Value::Real(27.0))])));
        }
        while !pictures.is_empty() && Instant::now() >= next {
            next = Instant::now() + Duration::from_millis(33);
            let m: &Vec<u8> = &pictures[at];
            link.send(p::CH_VIDEO, &[&(m.len() as u32).to_be_bytes()[..], m].concat());
            at += 1;
            if at == pictures.len() { println!("clip sent, {at} messages"); pictures.clear() }
        }
    }
}

/// a plain H.264 file → key, decoder description and encrypted pictures, as the dongle forwards them
fn clip_messages(clip: &[u8], c: &ChaCha20Poly1305, seq: &mut u64) -> Vec<Vec<u8>> {
    let mut starts: Vec<usize> = (0..clip.len().saturating_sub(3)).filter(|&i| clip[i..i + 3] == [0, 0, 1]).map(|i| i + 3).collect();
    starts.push(clip.len() + 3);
    let nals: Vec<&[u8]> = starts.windows(2).map(|w| { let mut n = &clip[w[0]..w[1] - 3]; while n.last() == Some(&0) { n = &n[..n.len() - 1] } n }).filter(|n| !n.is_empty()).collect();
    let (Some(sps), Some(pps)) = (nals.iter().find(|n| n[0] & 31 == 7), nals.iter().find(|n| n[0] & 31 == 8)) else { return Vec::new() };
    let mut avcc = vec![1, sps[1], sps[2], sps[3], 0xff, 0xe1];
    avcc.extend((sps.len() as u16).to_be_bytes()); avcc.extend(*sps); avcc.push(1); avcc.extend((pps.len() as u16).to_be_bytes()); avcc.extend(*pps);
    let frame = |op: u8, seq: u64, body: &[u8]| { let mut h = [0u8; 128]; h[4] = op; [&b"SEAV\x01"[..], &seq.to_le_bytes(), &h, body].concat() };
    let mut out = vec![[&b"SEAV\x00"[..], &[7; 32], &[0; 8]].concat(), frame(1, 0, &avcc)];
    let mut unit = Vec::new();
    for n in nals.iter().filter(|n| matches!(n[0] & 31, 1 | 5)) {
        // the first slice of a picture starts with a set bit (first_mb_in_slice = 0)
        if n[1] & 0x80 != 0 && !unit.is_empty() { out.push(sealed(&unit, c, seq, &frame)); unit = Vec::new() }
        unit.extend((n.len() as u32).to_be_bytes()); unit.extend(*n);
    }
    if !unit.is_empty() { out.push(sealed(&unit, c, seq, &frame)) }
    out
}
fn sealed(unit: &[u8], c: &ChaCha20Poly1305, seq: &mut u64, frame: &dyn Fn(u8, u64, &[u8]) -> Vec<u8>) -> Vec<u8> {
    let mut nonce = [0; 12];
    nonce[4..].copy_from_slice(&seq.to_le_bytes());
    let body = c.encrypt(&nonce.into(), Payload { msg: unit, aad: &[0; 128] }).unwrap();
    let m = frame(0, *seq, &body);
    *seq += 1;
    m
}
