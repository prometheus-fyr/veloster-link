# veloster-link

*(한국어: [README.md](README.md))*

Wireless **CarPlay / Android Auto** on the factory LG **navigation** head unit of a
**2014 Hyundai Veloster (1.6 GDI gasoline, PYL trim, automatic, navigation-equipped)** —
implemented as a **native head-unit application** that drives a **CarlinKit CPC200-CCPA** wireless
dongle directly, with **no Raspberry Pi or external board**.

The app takes over an unused factory *source slot*, draws a CarPlay/AA surface, and relays
projection video/audio/touch to and from the dongle.

<img src="docs/images/carplay.jpg" alt="CarPlay home screen on the Veloster's factory head unit" width="640">

*CarPlay on the factory head unit, in the real car.*

### What works now
Checked in the real car with an iPhone on 2027-01-01.

| | State |
|---|---|
| CarPlay over the cable | works |
| Wireless CarPlay | works |
| Playing music | works |
| Switching to other apps of the unit and back | works |
| Android Auto | **not tested with a phone.** The video decoder and the dongle setting it needs are in, but only tested on the PC. |

What is new in v28 (faster connection, the cable button, sending the car's position again) has only been tested on the PC, not in the car yet. Calls, Siri and
other open checks are listed in [`docs/STATUS.en.md`](docs/STATUS.en.md).

### Will it work in other cars?
Most likely not as it is. I have only tested it on my own unit, and even the same car model can have different hardware and firmware
depending on region and trim. The USB driver, for example, only agrees to run on exactly the same firmware build as mine. You would
probably have to start by analysing the firmware of your own unit, so please see this as reference material rather than a finished
product to install. **Do not flash a build of mine onto another unit. It can brick it.**

### Why the DMB slot
Of the factory sources, the **DMB (terrestrial mobile-TV) source** was chosen to take over: the
author does not use DMB, and Korea is winding its terrestrial DMB service down toward an expected
shutdown, so on this car it is effectively an **unused slot**. Which slot counts as "unused"
**depends on region, market and trim** — where DMB is still in use, take over a different source
that market does not use (a satellite-radio slot, say) instead, and re-derive it on that unit.

> ⚠️ **This project targets one specific unit** — the exact vehicle and head unit in
> [`docs/HARDWARE.en.md`](docs/HARDWARE.en.md), and it was developed and validated on that unit
> only. Firmware layout, IPC behaviour, audio routing and decode support differ across head units,
> trims, regions and firmware versions, and **it has not been tested on any other unit.** Nothing
> here is guaranteed portable, and flashing a bad firmware package can permanently brick a unit.
> See *Legal & safety*.

## Layout
| Path | What it is |
|------|------------|
| [`app/cpview/`](app/cpview) | **Production app.** The CarPlay/AA standby screen + factory source-slot citizen (take / yield / retake, fail-safe with a USB kill-switch). |
| [`app/cplink/`](app/cplink) | Dongle link: CarlinKit protocol, video queue, waveOut audio. Linked into cpview. |
| [`app/cpdec/`](app/cpdec) | Software H.264 decoder DLL (`cpdec.dll`). The decoder itself comes from `third_party/`. |
| [`app/cpusbd/`](app/cpusbd) | USB kernel driver for the dongle (`cpusbd.dll`, `CPD1:`). Works on the unit with a real dongle. |
| [`third_party/`](third_party) | Code taken from other projects, under its original licence. |
| [`tools/cpdectest/`](tools/cpdectest) | Test probe: is the software decoder right and fast enough on the unit? No dongle needed. |
| [`tools/itetest/`](tools/itetest) | Test probe: do colour conversion and scaling by the chip make 60 fps possible? No dongle needed. |
| [`tools/reartest/`](tools/reartest) | Test probe: does that hardware get free in time for the rear camera, which uses it too? Tried with the reverse gear. |
| [`tools/cpusbtest/`](tools/cpusbtest) | Test probe: tries the dongle driver step by step, without flashing. |
| [`tools/cpvid/`](tools/cpvid) | Test probe: proves on-unit H.264 decode/render and reports the decoder/renderer the unit uses. |
| [`tools/audiotest/`](tools/audiotest) | Test probe: audio-source finder (switch the active source + play a tone to find which source routes our PCM to the amp). |
| [`tools/donglepc/`](tools/donglepc) | For the PC: tests the dongle on Windows with the app's own link code. |
| [`tools/cpcap/`](tools/cpcap) | For the PC: reads the raw capture the app leaves, line by line, and takes out the pictures, the sound and the dongle's log. |
| [`tools/pcmtest/`](tools/pcmtest) | Test probe: beeps in each format through the app's own sound output (`cpaudio`), without the dongle; also two sounds at once. |
| [`tools/mictest/`](tools/mictest) | Test probe: records from the unit's microphone, without the dongle. |
| [`tools/usbprobe/`](tools/usbprobe) | Test probe: read-only dump of the USB stack / DirectShow caps / running processes. |
| [`tools/gpsprobe/`](tools/gpsprobe) | Test probe: shows the car position the unit hands to its navigation, read-only. |
| [`firmware-tools/`](firmware-tools) | `upgrade.lgu` unpack/repack tooling — how the app is installed (package format + key included, for interoperability). |
| [`docs/`](docs) | Hardware profile, architecture, slot-takeover method, dev environment, methodology, status. |
| `build.bat` | Builds every app with the eVC4 (MIPSII) toolchain. |

Production code (`app/`) and test/diagnostic code (`tools/`) are kept apart on purpose.

## Build & deploy
See [`docs/BUILD.en.md`](docs/BUILD.en.md): set up the eVC4 MIPSII toolchain, run `build.bat`, copy
the probe `.exe` to a FAT USB stick, and run it from the unit's engineering file explorer; the
production app is installed by repacking the firmware (`firmware-tools/`).

## How it works / how to continue
[`docs/ARCHITECTURE.en.md`](docs/ARCHITECTURE.en.md) (launcher contract, audio routing, decode,
input) and [`docs/METHODOLOGY.en.md`](docs/METHODOLOGY.en.md) (how this was reverse-engineered and
how to extend it, written so it can be followed with an AI assistant). Current state:
[`docs/STATUS.en.md`](docs/STATUS.en.md).

## What is **not** in this repo
To stay lawful (no copyright infringement) this repo ships **only original code, documentation, and
interoperability tooling** — **never LG's own binaries**:

- **No LG firmware image (`*.lgu`), no extracted firmware entries, no `NK.bin`, no `Abraham.exe`.**
  The repack tooling needs you to supply those from **your own** unit (paths via environment
  variables; see [`firmware-tools/README.en.md`](firmware-tools/README.en.md)).
- The `upgrade.lgu` **package format and key** and the repack scripts **are** included — they are
  interoperability information for the owner of the same unit, not LG software.
- The dongle-protocol / projection stack from the author's earlier prototype lives in a **separate
  repository**; that work only provided the idea.

## Legal & safety
Personal **right-to-repair** research on the author's **own** vehicle and head unit. It redistributes
**no** LG software; reverse engineering here is for **interoperability** with the author's own device.

It was developed and validated on the single unit in [`docs/HARDWARE.en.md`](docs/HARDWARE.en.md)
**only**, and has **not** been tested on any other unit, trim, region or firmware version. No
guarantee of behaviour or portability is made. Modifying, reflashing and running head-unit firmware
is **not prohibited here — it is entirely the runner's own responsibility**; the author has not
validated it beyond the target unit, and a mistake can **permanently brick the unit**. No warranty.

## Why the publisher is "Prometheus"
A light note. Every piece of this head unit's stock software is named after a Greek god — the launcher
and source-arbiter `kronos`, the audio bridge `phoenix`, the DMB app `typhon`, plus `hyperion`,
`pleiades`, `gaia` and `hermes`. In myth, Kronos is the Titan king and a gatekeeper who swallows
whatever his children hold; on this unit `kronos` likewise clamps down on the source slots and decides
what is allowed to appear.

Prometheus is the Titan who stole fire from those gods and handed it to humankind. That is exactly what
this project does — it reclaims one slot the gatekeeper (`kronos`) had locked away and puts a capability
that was otherwise out of reach (wireless CarPlay/AA) back in the owner's hands. Hence the publisher
name, **Prometheus**. The fire is handed over; what you do with it is yours (see the Legal & safety
note above).

## License
Copyright (C) 2026 Prometheus

This project is distributed under the [GNU General Public License v3.0](LICENSE) (GPL-3.0). You are free
to use, modify and redistribute it, but if you distribute a modified version you must also release its
source under the same license. There is no warranty.

## Special thanks
- [aaview-ce](https://github.com/TheSecondPath/aaview-ce) — this project was inspired by aaview-ce.
  Seeing it is what got development started here, and many of the concepts draw on it. Thank you.
- [window-ce-mips-carplay-starter](https://github.com/cluth17/window-ce-mips-carplay-starter) (cluth17 and contributors, MIT) — this unit's
  hardware decoder does not take CarPlay video (High profile, 8×8 transform). That project found the problem first
  and solved it. Thank you.
  - Code taken (commit `6f0e70c`, unchanged and with its MIT licence in
    [`third_party/wince-carplay-starter/`](third_party/wince-carplay-starter)): the software H.264 decoder (`h264sw`,
    with its MIPS assembly), the RGB565 conversion (`yuv565`), the checksum and PC comparison tool, `celd.py`, the
    linker that turns clang output into a CE DLL, the PC emulator `cerun.py`, and the coredll ordinal list.
  - Used as reference (our code is newly written): the CPC200-CCPA greeting order and timing, heartbeat, audio
    announcements and format numbers, key-picture requests, the x264 settings of the test clips, and the insight
    that a driver has to join the USB stack and can be loaded at run time without the registry (the driver
    itself is ours).
- [mib1-high-carplay-androidauto](https://github.com/Gadzhovski/mib1-high-carplay-androidauto) (GPL-3.0),
  [FastCarPlay](https://github.com/niellun/FastCarPlay) (GPL-3.0), [carlink](https://github.com/lvalen91/carlink) — the setting that makes the
  dongle accept Android phones (`android_work_mode`) and when to send it (our code is newly written). Thank you.
