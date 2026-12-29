# Methodology — how this was done, and how to continue

*(한국어: [METHODOLOGY.md](METHODOLOGY.md))*

This project is interoperability reverse engineering of a closed Windows CE head unit. The notes below
describe the *approach* so that a reader — on their own, or working with an AI assistant — can
understand the decisions and extend the work safely. It intentionally contains no firmware binaries,
addresses, keys, or unlock codes.

## 1. The core problem
Run a native app on the unit that projects CarPlay/Android Auto from a USB dongle. Two hard parts:
making the unit's launcher accept and manage our app as a first‑class "source", and using the unit's
own video/audio paths. Everything was learned by **observing the unit's behaviour**, not by trusting
documentation that does not exist for this device.

## 2. Safety first: a loop that can't brick
A bad source app can crash‑loop the unit *before any recovery path loads*. So the whole method is
built to stay recoverable:

- **Probe from USB, don't reflash.** Most questions (does H.264 decode? which audio source reaches the
  amp? do hard keys reach a foreground app?) are answered by small standalone `.exe` probes run from
  the engineering file explorer (`tools/`). No firmware change, no brick risk.
- **Fail‑safe slot citizen.** When a firmware change *is* needed, the slot app
  ([`app/cpview`](../app/cpview)) boots **inert** (a hidden keep‑alive window, sending nothing), then
  reads the USB and decides **kill‑switch first**: a kill file → stay stock; an arm file → take the
  slot; neither → stay inert. A bad arm is undone by dropping the kill file and rebooting.
- **Always keep a stock recovery image** (`CPVIEW_RECOVER=1`).
- **Never flash an "announce on boot" default.** One reserved launcher message is a factory‑reset
  acknowledgement; sending it unsolicited resets the unit. Announce only the minimal READY, only after
  the USB arm check.

## 3. How each subsystem was figured out
- **Launcher contract (kronos).** Flash a slot app that only logs, observe the IPC it receives, and
  find the minimal handshake: keep‑alive = running process + a window whose class is the slot name;
  announce READY once; then obey SHOW/HIDE/DISPLAY/REVERSE and reply with acks. See
  [ARCHITECTURE](ARCHITECTURE.en.md) §1.
- **Audio.** A standalone finder (`tools/audiotest`) cycles the active audio source (a "release‑sound"
  message to the MICOM bridge) and plays a test tone; the source index at which you *hear* the tone is
  the one that routes our PCM to the amp. Key realisation: screen and audio source are **decoupled**,
  and the source must be **re‑asserted on every foreground entry**.
- **Video.** A DirectShow probe (`tools/cpvid`) calls `RenderFile` on sample clips and logs which
  filters the graph picked — revealing the HW decoder/renderer and which containers work. Decode
  succeeds; display needs the foreground slot's overlay plane (a plain app's window stays black).
- **Input.** Press each hard key and see what logs. Result: hard keys (volume, track, phone, voice,
  MODE) are handled centrally and routed to the active source, **not** to the foreground app — the app
  gets touch. This *simplified* the design (no hard‑key handling in the app).

## 4. What's left (good first tasks)
- **In‑slot video.** Fold a `RenderFile` of a USB H.264 clip into `cpview` on SHOW and confirm the
  overlay plane shows while foreground.
- **Dongle transport.** The driver that joins the unit's USB stack (`app/cpusbd/`) is written; trying it on the unit
  with `tools/cpusbtest` is what is left ([CPLINK](CPLINK.en.md)).
- **Software decoder speed.** Measure the version that converts only changed blocks on the unit with `tools/cpdectest`.
- **End‑to‑end.** Decoded video on screen + PCM via the audio source‑switch + touch sent back to the
  phone.

- **Check twice.** That a device name or request exists does not make it general-purpose. Reading `UWD1:` as a general
  USB interface was wrong, and so was reading a connected decoder graph as working decode. Judge by results: a picture,
  bytes.

## 5. Working on this with an AI assistant
- Point it at [`../AGENTS.md`](../AGENTS.md) and this `docs/` folder first.
- Keep every change **fail‑safe**: inert default, USB kill‑switch, recovery image ready.
- Prefer a **USB probe** to answer a question before any firmware change.
- Treat firmware images, keys and unlock codes as **out of scope for the repo** — they stay local,
  supplied by the owner (see [`../firmware-tools/README.en.md`](../firmware-tools/README.en.md)).

> What is recorded here was confirmed on the **single** unit in [HARDWARE.en.md](HARDWARE.en.md)
> only. It has not been tested on any other unit or region, and building, modifying, flashing and
> running it is entirely the runner's own responsibility.
