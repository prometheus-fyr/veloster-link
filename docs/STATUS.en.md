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
- **Key map** (captured via the ISV hook)
  - SWC track prev / next = **301 / 302** (remocon 0x6e, blockable)
  - voice = **307**
  - call = **309**, call-end = **308**
  - MODE = **303** (source switch)
  - panel (below-screen) track = **805a notification codes 0x14 / 0x13** (the notification is not blockable; command `0x33` looks blockable, [BUTTONS](BUTTONS.en.md))
  - volume (SWC + knob) is handled by the MICOM and never reaches us
- **The flashed final build (app v21, checked without a dongle):**
  - The new app runs, and the package replaced the key hook too (the app compared it and found it already identical), so a
    flash can overwrite a file the launcher uses.
  - The USB driver loads by itself from internal storage and joins the USB stack (`joined=1`, 0 errors).
    `CPD1: not available err=55` is normal without a dongle.
  - The software decoder is ready at 800x480.
  - The DMB button shows the app; it hides when another screen is chosen and comes back. Display off/on works.
  - Moving the logs works, including the ones the old version could not move (`saved_old_cpview_log.txt`).
- **Reverse-gear restore** — after reverse the app comes back only if it was on screen before.
- **Background audio** — sound starts when DMB is selected, goes on under the navigation and settings screens, and yields to
  radio/USB.
- **The driving-video lockout does not engage** — the analysis said it would go away with the stock DMB app, and the
  car confirmed it. Bypassing it is not a goal; do not watch video while driving. Why:
  [DRIVING-LOCKOUT](DRIVING-LOCKOUT.en.md).

## Built (compiles+links; on-unit validation pending)
One app, `cpview`, holds the whole path. The dongle link starts by itself with the app.
- `app/cplink/`
  - `cpusb`: byte pipe
  - `cplink`: CarlinKit protocol (CarPlay + Android Auto)
  - `cpvideo`: video queue, feeds the software decoder
  - `cppush`: experimental hardware decoder path
  - `cpaudio`: waveOut audio
  - `cpmic`: the unit's microphone
  - `cplog`: log
- `app/cpdec/`: software decoder DLL
- `tools/cphook`: key hook for the launcher (kronos), `MatMessage.dll`
- `tools/isvdeploy`: one-tap install of the hook
- `tools/cpushtest`: hardware decoder connection check
- `tools/cpdectest`: software decoder correctness and speed
- `tools/mictest`: microphone, without the dongle

### Day/night switching (implemented, goes in with the next flash)
The hook decides day or night by the same rule as the stock screens and tells the app, which sends the dongle the night (16)
or day (17) command. With the stock setting on "auto" it is night only when the lights are on and the light sensor is dark
too; a fixed day or night setting is followed. The v21 now on the unit does not have this. Whether CarPlay really goes dark
is ★unverified (needs the dongle).

### Microphone, the car's screen, end of session (implemented, goes in with the next flash)
Not in the v21 now on the unit; from v22 on. All of it is ★unverified on the unit.
- **Microphone** — opened when Siri or a call begins, sent to the dongle, closed at the end. It uses the same device (1) as the
  stock voice recognition.
- **The car's screen** — tapping the car icon in CarPlay, or putting CarPlay away, opens the map (as the MAP key does). The sound
  goes on and DMB brings CarPlay back.
- **End of session** — phase 0 from the dongle now ends the session (it used to be ignored).

### Checked on a PC (not on the unit)
- Software decoder: 90 pictures each of Main, High and High 8×8 are bit-identical to ffmpeg. `cpdec.dll` itself
  gives the PC's checksum for the first 6 pictures in a MIPS emulator. Emulator timing says nothing about speed.
- `cpvideo`: waiting for an IDR, session reset and recovery from a full queue, in the emulator.
- `cplink`: against a fake dongle: greeting order, split headers, resync after garbage, oversize messages, audio
  announcements, a cable pulled out. The night state goes out in the greeting and when a phone connects, the last value
  wins when it changes during a session, and it survives a reconnect.
- New in `cplink`: microphone on and off (including a call started by Siri and Android Auto at 8 kHz), the car's screen,
  phase 0.
- `cpmic`: with a made-up recorder: no sound lost or mixed up, and it tries again when the device is taken.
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
- [ ] Check recording with `mictest` ([BUILD](BUILD.en.md))
- [ ] Measure the speed of the improved software decoder with `cpdectest`
  - It is bit-exact on the unit for all three clips.
  - Before the change a picture took 13 ms to decode + 16.5 ms to convert, tight for 30 fps (33 ms). Now only changed blocks
    are converted and copied.

## Remaining — dongle (CarlinKit)
Talking to the dongle was only checked in an emulator on the PC (★unverified on the unit). With the unit on, swap the USB
stick for the dongle and press DMB.
- [ ] **Screen change** — it moves on from `Connect the dongle - waiting...`
- [ ] **Whole session** — connecting sets `cp_vlink`, and the phone's picture, sound and touch work
- [ ] **Key blocking (swallow)** — during a session LG does not also act on voice, call or SWC track
- [ ] **Key actions** — they do the right thing in CarPlay
  - 309 → call
  - 308 → end call
  - 301 / 302 → previous / next track
  - 307 → Siri
- [ ] **Microphone** — Siri understands, the other side of a call hears you and no echo
- [ ] **The car's screen** — the car icon in CarPlay opens the map and the sound goes on
- [ ] **BT-defer** — while BT is playing, SWC track goes to BT, not CarPlay
- [ ] **Day/night switching** — CarPlay changes its look, after flashing a build that has it

Afterwards swap back to the USB stick, wait about 30 s and read `saved_cpview_log.txt` and `saved_cplink_log.txt`. The hook
only logs while a stick is in, so keys pressed while on the dongle are not in its log.

## Looked into only (unverified on the unit, details: [VEHICLE-DATA](VEHICLE-DATA.en.md))
- **GPS** — it looks possible to read the position on the unit and send it to the dongle. First step: run `tools/gpsprobe` on the
  unit and check the values. The phone may still prefer its own GPS.
- **Climate** — CarPlay supports it, but the stock dongle has no place for it. What is left is cpview drawing it over the
  CarPlay picture itself.
