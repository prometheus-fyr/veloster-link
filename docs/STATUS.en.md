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
- **The flashed final build (app v21, checked without a dongle):**
  - The new app runs, and the package replaced the key hook too (the app compared it and found it already identical), so a
    flash can overwrite a file the launcher uses.
  - The USB driver loads by itself from internal storage and joins the USB stack (`joined=1`, 0 errors).
    `CPD1: not available err=55` is normal without a dongle.
  - The software decoder is ready at 800x480.
  - The DMB button shows the app; it hides when another screen is chosen and comes back. Display off/on works.
  - Moving the logs works, including the ones the old version could not move (`saved_old_cpview_log.txt`).
- **The driving-video lockout does not engage** — the analysis said it would go away with the stock DMB app, and the
  car confirmed it. Bypassing it is not a goal; do not watch video while driving. Why:
  [DRIVING-LOCKOUT](DRIVING-LOCKOUT.en.md).

## Built (compiles+links; on-unit validation pending)
One app, `cpview`, links the whole path: `app/cplink/` (cpusb byte pipe, cplink CarlinKit
protocol CP+AA, cpvideo video queue + software decoder, cppush experimental hardware path, cpaudio waveOut,
cplog) and `app/cpdec/` (software decoder DLL). The dongle link starts by itself once armed (earlier builds
never called the start function). `tools/cphook` = `MatMessage.dll` kronos ISV hook; `tools/
isvdeploy` one-tap install; `tools/cpushtest` hardware decoder connection check;
`tools/cpdectest` software decoder correctness and speed.

### Day/night switching (implemented, goes in with the next flash)
The hook decides day or night by the same rule as the stock screens and tells the app, which sends the dongle the night (16)
or day (17) command. With the stock setting on "auto" it is night only when the lights are on and the light sensor is dark
too; a fixed day or night setting is followed. The v21 now on the unit does not have this. Whether CarPlay really goes dark
is ★unverified (needs the dongle).

### Checked on a PC (not on the unit)
- Software decoder: 90 pictures each of Main, High and High 8×8 are bit-identical to ffmpeg. `cpdec.dll` itself
  gives the PC's checksum for the first 6 pictures in a MIPS emulator. Emulator timing says nothing about speed.
- `cpvideo`: waiting for an IDR, session reset and recovery from a full queue, in the emulator.
- `cplink`: against a fake dongle: greeting order, split headers, resync after garbage, oversize messages, audio
  announcements, a cable pulled out. The night state goes out in the greeting and when a phone connects, the last value
  wins when it changes during a session, and it survives a reconnect.
- Key hook: the built `MatMessage.dll`, run in a MIPS emulator, passes 8 day/night cases (state at boot, lights and sensor
  changing, fixed and auto settings and so on).

### Key-interception policy (implemented)
Gated on a live projection **session** (cpview signals the named event `cp_vlink`), independent of
whether cpview is on screen:
- **phone / voice keys** → always forwarded to CarPlay/AA and swallowed (LG blocked).
- **SWC track keys** → forwarded + swallowed, **unless the car Bluetooth is actively playing**
  (hyperion 0x50-0x53), in which case they pass through so BT keeps its track control.
- **panel track** (0x14/0x13) → left native (notification path, not blockable — by design).
- **MODE** → not intercepted (stays the source switch).

## Remaining — without a dongle
1) Reverse-gear restore fix (only re-show if it was foreground before reverse); 2) background audio (sound on DMB-select,
persists across nav/settings, yields to radio/USB); 3) measure the speed of the improved software decoder with `cpdectest`
(it is bit-exact on the unit for all three clips; at 13 ms decode + 16.5 ms colour conversion per picture it was tight for
30 fps (33 ms), so now only changed blocks are converted and copied).

## Remaining — dongle (CarlinKit)
Talking to the dongle was only checked in an emulator on the PC (★unverified on the unit). With the unit on, swap the USB
stick for the dongle and press DMB.
4) The screen moves on from `Connect the dongle - waiting...`; 5) session end-to-end (plug → `cp_vlink` set, phone picture,
sound, touch); 6) **swallow verification** — with a live session, LG does NOT also act on voice/call/SWC-track; 7) the keys
do the right thing in CarPlay (309→call / 308→end / 301,302→track / 307→Siri); 8) BT-defer (SWC track goes to BT, not
CarPlay, while BT is playing); 9) day/night switching (after flashing a build that has it).

Afterwards swap back to the USB stick, wait about 30 s and read `saved_cpview_log.txt` and `saved_cplink_log.txt`. The hook
only logs while a stick is in, so keys pressed while on the dongle are not in its log.

## Looked into only (not implemented, unverified on the unit)
- **GPS** — possible. The unit's positioning process (jupiter) publishes latitude, longitude, speed, heading and
  dead-reckoning values in the shared memory `POSITIONINFO`, so they can be read without touching the GPS port. It updates
  them only after the stock navigation has asked for them. The dongle takes a position in message 0x29 (4-byte length + NMEA
  sentences). In the one published test we found, it reached iOS but the phone still preferred its own GPS. The read-only
  probe `tools/gpsprobe` is written and was checked in an emulator on the PC; running it on the unit is what is left
  ([BUILD](BUILD.en.md)).
- **Climate** — CarPlay on iOS 26 and later can exchange vehicle state (`vehicleStateProtocol`).
  [carplay-ultra-lite](https://github.com/SafariForest/carplay-ultra-lite-gen5w) turns it on by hooking the CarPlay receiver
  built into its head unit. Here the dongle owns the CarPlay session and its protocol has no climate message, so that
  method is not open to us. The climate values do arrive on the unit, in the shared memory `DatcRcvSharedMemory`, so cpview
  drawing them over the CarPlay picture itself looks possible.
