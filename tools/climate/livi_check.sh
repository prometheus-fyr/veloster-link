#!/usr/bin/env bash
# Feeds the mock drive into LIVI's own vehicle-state code and prints what the iPhone would be told.
#   livi_check.sh <LIVI checkout> <work dir>      messages (hex, one per line, from datcdump) on stdin
# LIVI: https://github.com/f-io/LIVI, GPL-3.0-or-later, read at 3fc3df4. Its files are copied into the work dir only.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); livi=$(cd "$1" && pwd); mkdir -p "$2/src"; work=$(cd "$2" && pwd)
src="$livi/native/crates"
cp -r "$src"/livi-cp/src/{vehicle_state,vehicle_state.rs,bplist.rs,opack.rs,image_archive.rs} "$work/src/"
cp "$here/vehicle_msg.rs" "$work/src/"
# LIVI's base crates are Linux only. The vehicle state needs a few pure parts of them, cut out here so that this runs anywhere.
mkdir -p "$work"/{proto/src,base/src}
cp -r "$src"/livi-core-proto/{build.rs,vss} "$work/proto/"; cp "$src"/livi-core-proto/src/{signals.rs,vss.rs} "$work/proto/src/"
cp "$src/livi-base/src/checksum.rs" "$work/base/src/"
cut_out() { awk -v from="$2" 'index($0, from) { on = 1 } on { print } on && /^}/ { exit }' "$1"; }
{ echo 'pub mod checksum;'; echo 'pub mod time {'; cut_out "$src/livi-base/src/time.rs" 'pub fn civil_from_days'
  cut_out "$src/livi-base/src/time.rs" 'pub fn days_from_civil'; echo '}'; } > "$work/base/src/lib.rs"
{ echo 'pub mod signals; pub mod vss;'; echo 'pub mod config {'
  for t in CarType EvConnectorType; do echo '#[derive(Debug, Clone, Copy, PartialEq, Eq)]'; cut_out "$src/livi-core-proto/src/config.rs" "pub enum $t"; done
  echo '}'; } > "$work/proto/src/lib.rs"
crate() { printf '[package]\nname = "%s"\nversion = "0.0.0"\nedition = "2024"\n[dependencies]\n%s\n' "$1" "$2"; }
crate livi-base '' > "$work/base/Cargo.toml"
{ crate livi-core-proto $'serde_json = "1"\nlivi-base = { path = "../base" }'; printf '[build-dependencies]\nserde_json = "1"\n'; } > "$work/proto/Cargo.toml"
{ crate livi-check $'serde_json = "1"\nlivi-base = { path = "base" }\nlivi-core-proto = { path = "proto" }'; echo '[workspace]'; } > "$work/Cargo.toml"
cat > "$work/src/main.rs" <<'R'
#![allow(dead_code, unused)]
mod bplist; mod image_archive; mod opack; mod vehicle_msg; mod vehicle_state;
use opack::{Value, dict};
use vehicle_state::{Lane, VehicleState};
fn ask(name: &str, values: Value) -> Vec<u8> {
    let d = dict([("command", Value::str(name)), ("transactionID", Value::Int(8)), ("values", values)]);
    opack::encode(&dict([("pluginID", Value::Int(0)), ("pluginData", Value::Data(opack::encode(&d)))]))
}
fn opened(m: &[u8]) -> Value {
    let o = opack::decode(m).unwrap();
    opack::decode(o.get("pluginData").and_then(Value::as_data).unwrap()).unwrap()
}
fn main() {
    let mut car = VehicleState::new(false, "mock", "2026-12-30").with_climate(true);
    // CarPlay Ultra wants a layout name on top of the same data
    if std::env::args().nth(1).as_deref() == Some("ultra") { car = car.with_variant("DBX"); }
    let (key, info) = car.info_entry();
    println!("/info {key}: {} B", bplist::encode(&info).len());
    // the climate items plus the outside temperature: what a phone follows
    let names = [(514, "on"), (515, "ac"), (517, "defrost"), (520, "driver"), (534, "passenger"), (525, "fan"), (530, "auto"),
        (538, "synced"), (549, "upper"), (554, "middle"), (559, "lower"), (5634, "outside")];
    let iids = Value::Array(names.iter().map(|(i, _)| Value::Int(*i)).collect());
    let a = car.handle(Lane::High, &ask("registerRequest", iids));
    assert_eq!(opened(&a[0].1).get("command").and_then(Value::as_str), Some("registerResponse"));
    for line in std::io::stdin().lines() {
        let line = line.unwrap();
        let m: Vec<u8> = (0..line.trim().len() / 2).map(|i| u8::from_str_radix(&line[2 * i..2 * i + 2], 16).unwrap()).collect();
        let (climate, gauges) = vehicle_msg::signals(&m).expect("message");
        let mut said = Vec::new();
        for (_, m) in car.set_climate(&climate).into_iter().chain(car.set_gauges(&gauges)) {
            let u = opened(&m);
            assert_eq!(u.get("command").and_then(Value::as_str), Some("updateNotify"));
            for (k, v) in u.get("values").and_then(Value::as_dict).unwrap() {
                let k = k.as_int().unwrap();
                said.push(format!("{}={}", names.iter().find(|n| n.0 == k).unwrap().1, match v {
                    Value::Bool(b) => b.to_string(), Value::Int(n) => n.to_string(), Value::Real(f) => f.to_string(), _ => "?".into() }));
            }
        }
        println!("TOLD {}", said.join(" "));
    }
}
R
cd "$work" && cargo run -q -- "${3:-}" | grep -v '^\[cpVehicle\]'
