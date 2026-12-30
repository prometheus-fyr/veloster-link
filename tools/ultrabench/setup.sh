#!/usr/bin/env bash
# Fetches the two projects ultrabench builds on and cuts out what it needs into deps/ (not kept in this repo).
#   OCBM  https://github.com/lvalen91/ocbm   Unlicense          the wire format of the dongle
#   LIVI  https://github.com/f-io/LIVI       GPL-3.0-or-later   what the iPhone is told about the car
# Based on LIVI by Lasse Heitgres (https://github.com/f-io/LIVI)
# Already have checkouts? Give them: setup.sh <OCBM folder> <LIVI folder>
set -euo pipefail
OCBM_REV=1173ebb120cb43f18ea95da441861da005d323aa
LIVI_REV=3fc3df441745535061249e5487ababaa4c39f4b5
cd "$(dirname "$0")"; mkdir -p deps/src
get() { # url rev dir
    [ -d "$3/.git" ] || git init -q "$3"
    git -C "$3" fetch -q --depth 1 "$1" "$2" && git -C "$3" checkout -q FETCH_HEAD
}
if [ $# -eq 2 ]; then ocbm=$1; livi=$2
else ocbm=deps/src/ocbm; livi=deps/src/livi
    get https://github.com/lvalen91/ocbm "$OCBM_REV" "$ocbm"; get https://github.com/f-io/LIVI "$LIVI_REV" "$livi"; fi

rm -rf deps/ocbm-proto deps/livi-vehicle
cp -r "$ocbm/crates/ocbm-proto" deps/ocbm-proto; cp "$ocbm/LICENSE" deps/ocbm-proto/
sed -i '/\[workspace\]/d' deps/ocbm-proto/Cargo.toml

# LIVI's base crates are Linux only; the vehicle state needs a few pure parts of them
src="$livi/native/crates"; v=deps/livi-vehicle
mkdir -p $v/src $v/proto/src $v/base/src
cp "$livi/LICENSE" "$livi/NOTICE" $v/
cp -r "$src"/livi-cp/src/{vehicle_state,vehicle_state.rs,bplist.rs,opack.rs,image_archive.rs} $v/src/
cp -r "$src"/livi-core-proto/{build.rs,vss} $v/proto/; cp "$src"/livi-core-proto/src/{signals.rs,vss.rs} $v/proto/src/
cp "$src/livi-base/src/checksum.rs" $v/base/src/
cut_out() { awk -v from="$2" 'index($0, from) { on = 1 } on { print } on && /^}/ { exit }' "$1"; }
{ echo 'pub mod checksum;'; echo 'pub mod time {'; cut_out "$src/livi-base/src/time.rs" 'pub fn civil_from_days'
  cut_out "$src/livi-base/src/time.rs" 'pub fn days_from_civil'; echo '}'; } > $v/base/src/lib.rs
{ echo 'pub mod signals; pub mod vss;'; echo 'pub mod config {'
  for t in CarType EvConnectorType; do echo '#[derive(Debug, Clone, Copy, PartialEq, Eq)]'; cut_out "$src/livi-core-proto/src/config.rs" "pub enum $t"; done
  echo '}'; } > $v/proto/src/lib.rs
echo '#![allow(dead_code)] pub mod bplist; pub mod image_archive; pub mod opack; pub mod vehicle_state;' > $v/src/lib.rs
crate() { printf '[package]\nname = "%s"\nversion = "0.0.0"\nedition = "2024"\nlicense = "GPL-3.0-or-later"\n[dependencies]\n%s\n' "$1" "$2"; }
crate livi-base '' > $v/base/Cargo.toml
{ crate livi-core-proto $'serde_json = "1"\nlivi-base = { path = "../base" }'; printf '[build-dependencies]\nserde_json = "1"\n'; } > $v/proto/Cargo.toml
crate livi-vehicle $'serde_json = "1"\nlivi-base = { path = "base" }\nlivi-core-proto = { path = "proto" }' > $v/Cargo.toml
echo "deps ready"
