# Status

Validated on the unit in [HARDWARE.en.md](HARDWARE.en.md). "Proven" = observed on the real unit.

## Proven on-unit
- **Slot takeover / screen** — take / yield (other sources + reverse camera) / retake, 800x480, no reboot/reset. Stable boot; USB kill-switch (`\MD\cpview_off.txt`).
- **#2 The hardware decoder is no use for CarPlay video** — a DShow push source does *connect* to the
  **Alchemy Video Decoder + Renderer** (`cpushtest`, hr=0), but the decoder does **not decode High profile
  with the 8×8 transform**, which is what a CarPlay dongle sends. This item used to say GREEN; that was
  wrong, it had only looked at the connection. → Switched to a software decoder (`cpdec.dll`).
- **Audio routing** — phoenix source-switch to the SoC/USB-media path (source 3) makes our waveOut
  audible; must be re-asserted each foreground entry.
- **Key map (captured via the ISV hook):** SWC track prev/next = **301 / 302** (remocon 0x6e,
  blockable); voice = **307**; call = **309**, call-end = **308**; MODE = **303** (source switch);
  panel (below-screen) track = **805a notification codes 0x14 / 0x13** (NOT blockable). Volume (SWC +
  knob) is MICOM-handled and never reaches us.

## Built (compiles+links; on-unit validation pending)
One app, `cpview`, links the whole path: `app/cplink/` (cpusb byte pipe, cplink CarlinKit
protocol CP+AA, cpvideo video queue + software decoder, cppush experimental hardware path, cpaudio waveOut,
cplog) and `app/cpdec/` (software decoder DLL). The dongle link starts by itself once armed (earlier builds
never called the start function). `tools/cphook` = `MatMessage.dll` kronos ISV hook; `tools/
isvdeploy` one-tap install; `tools/cpushtest` hardware decoder connection check;
`tools/cpdectest` software decoder correctness and speed.

### Checked on a PC (not on the unit)
- Software decoder: 90 pictures each of Main, High and High 8×8 are bit-identical to ffmpeg. `cpdec.dll` itself
  gives the PC's checksum for the first 6 pictures in a MIPS emulator. Emulator timing says nothing about speed.
- `cpvideo`: waiting for an IDR, session reset and recovery from a full queue, in the emulator.
- `cplink`: against a fake dongle: greeting order, split headers, resync after garbage, oversize messages, audio
  announcements, a cable pulled out.

### Key-interception policy (implemented)
Gated on a live projection **session** (cpview signals the named event `cp_vlink`), independent of
whether cpview is on screen:
- **phone / voice keys** → always forwarded to CarPlay/AA and swallowed (LG blocked).
- **SWC track keys** → forwarded + swallowed, **unless the car Bluetooth is actively playing**
  (hyperion 0x50-0x53), in which case they pass through so BT keeps its track control.
- **panel track** (0x14/0x13) → left native (notification path, not blockable — by design).
- **MODE** → not intercepted (stays the source switch).

## Remaining — flash-only (no dongle)
Flash the final build (next version **5.2.21**, recovery image 5.2.22), then verify: 1) stable boot / auto-arm / kill-switch;
2) slot take/yield/retake on the new build; 3) reverse-gear restore fix (only re-show if it was
foreground before reverse); 4) background audio (sound on DMB-select, persists across nav/settings,
yields to radio/USB); 5) moving the logs (`\Storage Card` → `\MD\saved_*.txt`; the old version looked only once, right at boot, and in
the wrong folder; rewritten, not yet verified on the unit);
6) **driving-video lockout** — **[resolved by RE, details: [DRIVING-LOCKOUT](DRIVING-LOCKOUT.en.md)]**
RE shows it is enforced **at the app level**: the system only *notifies* driving/parking
(`MSG_Driving`/`MSG_Parking`); the blanking is the stock DMB app (`typhon`) turning off its own DShow
video (`NxDisableVideo`). The criterion is not gear but **vehicle-speed pulse + parking-brake signal**
(phoenix has no gear input; only reverse is a dedicated line). cpview replaces that app, so
the lockout is expected to go away with it (not a goal of this project; unconfirmed on the unit).
→ **Only an on-unit check remains**: see whether the lockout is in fact absent and document the result.
A passenger, not the driver, should do the check.

## Remaining — dongle (CarlinKit, not yet arrived)
**0) First: try the USB driver `CPD1:` (`app/cpusbd/`) on the unit.** Both steps
of `cpusbtest` passed on the unit: the driver loads into the kernel, the stack has the expected checksum, and it stayed
fine for 10 s after joining it. Talking to the dongle was only checked in an emulator on the PC (★unverified on the unit,
[BUILD](BUILD.en.md)). The app loads it by itself; `cpview_off.txt` stops it ([CPLINK](CPLINK.en.md));
6) without the dongle, first: the software decoder is bit-exact on the unit for all three clips. At 13 ms decode + 16.5 ms
colour conversion per picture it was tight for 30 fps (33 ms), so now only changed blocks are converted and copied; the
new speed still has to be measured with `cpdectest`;
7) session end-to-end (plug → `cp_vlink` set, real H.264 on screen, waveOut audio, touch projection);
8) **swallow verification** — with a live session, LG does NOT also act on voice/call/SWC-track (★not
yet verified); 9) key-code VERIFY (309→call / 308→end / 301,302→track / 307→Siri actually act in
CarPlay); 10) BT-defer (SWC track goes to BT, not CarPlay, while BT is playing).
