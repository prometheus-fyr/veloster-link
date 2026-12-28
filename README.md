# veloster-CarPlay-aa

Wireless **CarPlay / Android Auto** on the factory LG head unit of a **2014 Hyundai Veloster
(KOR, base trim, non‑navigation)** — implemented as a **native head‑unit application**, driving a
**CarlinKit CPC200‑CCPA** wireless dongle directly, with **no Raspberry Pi or external board**.

The app takes over an unused factory *source slot* (the mobile‑TV / DMB source, unused on this car),
draws a CarPlay/AA surface, and hands projection video/audio/touch to and from the dongle.

> ⚠️ **This project targets one specific piece of hardware.** It was reverse‑engineered against, and
> only validated on, the exact unit described in [`docs/HARDWARE.md`](docs/HARDWARE.md). Firmware
> layout, IPC behaviour, audio routing and decode support differ between head units, trims, regions
> and firmware versions. **Nothing here is portable, and installing a modified firmware package can
> permanently brick a unit.** See the safety note below.

## What's in this repo

| Path | What it is |
|------|------------|
| [`src/cpview/`](src/cpview) | The CarPlay/AA app: standby screen + factory source‑slot citizen (take / yield / retake with the launcher). |
| [`src/cpvid/`](src/cpvid) | DirectShow probe that proves on‑unit H.264 decode/render and reports which decoder/renderer the unit uses. |
| [`src/audiotest/`](src/audiotest) | Audio‑source finder: switches the active audio source and plays a test tone to find which source routes our PCM to the amp. |
| [`src/usbprobe/`](src/usbprobe) | Read‑only probe of the unit's USB stack / DirectShow capabilities / running processes. |
| [`docs/`](docs) | Hardware profile, the app↔launcher/audio/decoder architecture, the slot‑takeover method, and current status. |
| `build.bat` | Builds every app with the eVC4 (MIPSII) command‑line toolchain. |

### What is intentionally **not** here
To keep this repository publishable and lawful, it contains **only original code and documentation**:

- **No LG firmware, firmware images (`*.lgu`), extracted binaries, or `NK.bin`.**
- **No firmware‑packaging / encryption details and no engineering‑menu unlock codes.** The
  slot‑takeover method is described conceptually in [`docs/SLOT-TAKEOVER.md`](docs/SLOT-TAKEOVER.md),
  without anything needed to circumvent the unit's protections.
- **No dongle‑protocol or projection stack from the author's earlier prototype** — that lineage lives
  in a separate repository. This repo was written fresh for the native‑app approach; the earlier work
  only provided the idea.

## Building
Install the Microsoft **eMbedded Visual C++ 4.0 (SP2)** MIPSII command‑line toolchain, set `EVC4` to
its root, and run `build.bat`. Output binaries land in each `src/*/out/`. CE 4.2 MIPSII user binaries
run on the unit's CE 6.0 by backward compatibility.

## Status
Slot take/yield/retake, stable boot, on‑unit H.264 decode, and audio routing are validated; in‑slot
video display and the live dongle transport are the remaining work. See
[`docs/STATUS.md`](docs/STATUS.md).

## Legal & safety
This is personal **right‑to‑repair** research on the author's **own** vehicle and head unit. It
redistributes **no** LG software. Reverse engineering here is for **interoperability** with the
author's own device. Modifying and reflashing head‑unit firmware is done by the owner, at their own
risk, on their own hardware — it can **brick the unit**. No warranty; use at your own risk.
