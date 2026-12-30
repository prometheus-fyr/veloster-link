# ultrabench — trying CarPlay Ultra on the bench

> **Abandoned (2026-12-30).** This branch will not be merged into `main`. The stock unit has no way to control the climate (found by
> decoding the vehicle controller's firmware), and for display alone the car's own climate screen is enough. Kept only as a record of
> the research. Never tried with a dongle, an iPhone or the car.

*(Korean: [README.md](README.md))*

Plug a dongle running [OCBM](https://github.com/lvalen91/ocbm) into a Windows PC and see the iPhone's CarPlay picture and its climate
display in a window. No car needed: the climate values are made up in this car's own format ([design](../../docs/CLIMATE-BRIDGE.en.md)).

**State: only tried against a fake dongle.** Not yet run with a real dongle or iPhone.

## Setting up
1. Rust, git, [ffmpeg](https://ffmpeg.org)
2. `bash setup.sh` — fetches just the files needed from OCBM and LIVI (they are not in this repo)
3. `cargo build --release`
4. The dongle must have OCBM on it. On Windows, give the device `1314:2d00` the WinUSB driver once, with [Zadig](https://zadig.akeo.ie).

## Running
```
cargo run --release                 ordinary CarPlay with climate in the dock
cargo run --release -- --ultra      ask for CarPlay Ultra
cargo run --release -- --ultra --size 1280x720
```
Before trying Ultra for the first time, forget this car in the phone's Settings > General > CarPlay and pair again. Needs iOS 26 or
later and an internet connection.

| Key | Does | | Key | Does |
|---|---|---|---|---|
| up/down | temperature | | A | AUTO |
| left/right | fan | | C | A/C |
| M | airflow | | O | on/off |
| mouse | touch | | K | ask for a new picture |

What to look for: a picture in the window; `climate connected` in the title; the number in CarPlay following the temperature; with
`--ultra`, the Climate and Radio apps and a theme. Results also go to `ultrabench.log`. There is no sound and no microphone. A
temperature changed on the phone is set back to the car's value.

## Without a dongle
```
cargo run --release --bin fakebox -- clip.h264
cargo run --release -- --ultra --tcp 127.0.0.1:9900
```

Based on LIVI by Lasse Heitgres (https://github.com/f-io/LIVI)
