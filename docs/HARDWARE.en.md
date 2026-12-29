# Target hardware

*(한국어: [HARDWARE.md](HARDWARE.md))*

Everything in this project was reverse‑engineered against, and only validated on, the unit below.
**It is not intended for, and has not been tested on, any other hardware.**

## Vehicle & head unit
- **Vehicle:** 2014 Hyundai **Veloster**, Korean market — **1.6 GDI gasoline, PYL trim, automatic
  (A/T), 2014 model year (14MY)**, **navigation‑equipped**.
- **Head unit:** the factory LG **navigation** head unit for this trim.
- **Display:** 800 × 480, resistive touch.

## Platform
- **OS:** Windows CE 6.0, **MIPS32 little‑endian**. User apps are built for CE 4.2 (MIPSII) and run
  by backward compatibility.
- **SoC:** Alchemy **Au1300‑class** (Au13xx) with an on‑chip media engine (MAE family) and a MALI GPU
  — i.e. **hardware‑assisted video decode** is present.
- **Audio:** a single external amplifier fed by **one active audio source at a time**, selected by the
  unit's MICOM bridge process (see [ARCHITECTURE](ARCHITECTURE.en.md)). Volume is handled in the
  MICOM / amp, independent of which app is on screen.
- **USB:** third‑party "USBware" (Jungo) host stack. A plain FAT USB stick mounts as `\MD`, which the
  file explorer and apps read/write — this is the file in/out path used for logs and test assets.

## On‑unit software landscape (observed)
Top‑level processes / window classes seen running (names are the unit's own):
`kronos` (app launcher / source arbiter / watchdog), `phoenix` (MICOM bridge, audio routing),
`layer_control` (video‑plane compositor), the navigation app (`LGENavi`), plus the per‑source GUI
apps (`gaia`, `jupiter`, the DMB source app, the phone app, settings, etc.).

### Media stack
A full DirectShow stack is present (`quartz`), and the SoC's decoder/renderer appear as
**"Alchemy Video Decoder"** and **"Alchemy Video Renderer"** with an **"Alchemy MPEG‑4 Demux"** for
MP4. On this unit:
- **MP4 (H.264) renders** through the Alchemy HW decoder/renderer, but High profile with the 8×8
  transform (what a CarPlay dongle sends) is not decoded.
- **MPEG‑TS and MPEG‑1 program streams do not** (no matching demux/parser is installed).

These specifics (process names, source indices, decoder names, message numbers) are properties of
**this firmware** and must be re‑derived on any other unit. Building, modifying, flashing and running
this is entirely the runner's own responsibility.
