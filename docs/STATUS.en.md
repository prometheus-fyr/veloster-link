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
  - panel (below-screen) track = **805a notification codes 0x14 / 0x13** (NOT blockable)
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
- **Microphone recording** — `mictest` recorded a voice at 16 kHz, from the device the stock voice recognition uses. Sending it to
  the dongle is not verified yet.
- **Software decoder speed** — all three clips bit-exact, about 23 ms per picture on average (decode 13 + colour 5 + copy 5.5), down
  from 28 ms. That is within 30 fps (33 ms), but the slowest pictures take 52 to 69 ms, and 60 fps is out of reach. A clip that
  keeps changing everywhere takes 68 ms.
- **Drawing right into the screen memory** — DirectDraw opens it (800x480, RGB565). A whole picture takes 14 ms instead of 25 ms
  by way of a bitmap; only what changed takes 4.6 ms, so about 17.5 ms a picture with decoding. At 30 fps 1 to 2 of 90 pictures
  are more than 33 ms late now, it was 51 to 63. A clip that keeps changing everywhere still falls behind.
- **60 fps is out of reach** — the 60 fps clip (`c5_60fps`) takes about 23 ms a picture (decode 15.7 + drawing directly 7.6): all 120
  pictures miss the 16.7 ms. At 30 fps only 3 to 5 of 90 pictures take longer than 33 ms. The app asks for 30. 45 fps (22.2 ms)
  is out of reach too, and would not fit a 60 Hz screen evenly.
- **The car's GPS position** — arrives without map and navigation once `gpsprobe` asks for it: 12 satellites about 2 seconds after
  the request, about 5 updates a second, heading within 1 degree of a phone. The datum is taken to be WGS84: against a phone the GPS
  value is about 60 m off and the dead-reckoning (DR) one about 25 m (the phone shows whole seconds, and the times differ); Bessel
  would be hundreds of metres off. While the car stands still the values do not change.
- **The driving-video lockout does not engage** — the analysis said it would go away with the stock DMB app, and the
  car confirmed it. Bypassing it is not a goal; do not watch video while driving. Why:
  [DRIVING-LOCKOUT](DRIVING-LOCKOUT.en.md).

### The 60 fps test (on the unit)
Measured with `itetest` on 30 and 31 December 2026. The clip is 6 s of a scrolling list and 4 s of a map, without dongle and sound.

| 800x480 | Decoding (list / map) | Pictures drawn | Latest picture | Processor left |
|---|---|---|---|---|
| Old way, 30 fps | 11.5 / 25.4 ms, plus about 11 ms of drawing | list 180/180, map 86/120 | 79 ms | 20% |
| **New way, 30 fps** | 12.4 / 26.1 ms | **300/300** | 34 ms | **45%** |
| New way, 60 fps | 16.8 / 26.1 ms | 600/600, but falling behind | list 0.2 s, map 2.5 s | 0% |

- **The app uses the new way at 30.** Scrolling no longer wobbles, and to the eye it is clearly better than the old way. The wobble came
  from the processor drawing while the screen was being read out.
- **Why not 60.** It could not be told from 30 by eye, and with no processor time left sound and USB might suffer. The 60 clip did move
  unevenly (2 or 3 pixels a picture), so the comparison was not entirely fair.
- **The screen itself is fast enough.** It refreshes every 16.07 ms (62 times a second).
- **Smaller pictures are blurred.** 640x384 ran at 60 with none of 240 pictures late (21% left), but enlarged to 800 it is soft. So are
  650x384 and 600x360.
- **The converter stopped once**, when 800x480 was cut into strips of 32 pixels at a ratio of 33/32. The unit had to be restarted. That
  method is gone.
- **Reverse gear.** In `reartest` the converter was free at least 327 ms before the camera all five times. The new `reartest` (v5), which
  uses the layer, was `GOOD` as well on 2026-12-31 (free at least 335 ms before, all five times).

### Fixed: stuck on our screen after starting with a USB stick
- **Seen** on v21: now and then our screen came up first and no button changed it until the stick was pulled.
- **Cause:** with `upgrade.lgu` on the stick the launcher asks about the update and locks all keys until it is answered. When the app took
  the screen over at that moment, it covered the question.
- **Fix:** the app stays behind everything while there is a notice. From v22 on; reproduced and fixed in the emulator, ★unverified on the unit.
- **With v21:** do not leave the file on the stick under the name `upgrade.lgu` unless you are about to flash.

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
- `tools/itetest`: colours by the chip (ITE) and pictures that change as a whole; the results are under "The 60 fps test" above
- `tools/reartest`: does it get out of the way of the rear camera, which uses the same hardware, in time? On the unit all five times were good (free at least 327 ms before the camera)
- `tools/mictest`: microphone, without the dongle

### New way of showing pictures (implemented, goes in with the next flash)
From v22 on. Checked on the unit with the test program; ★unverified inside the app.
- **Normally** `cpdec.dll` decodes, the chip converts the picture into a buffer that is not visible, and the display changes over to it at
  a refresh. The phone is asked for 800x480 at 30, as before.
- **Reverse gear:** the app looks for it right before each conversion, and uses the converter again only when the camera has been off for
  half a second. In between it draws the old way.
- **When something fails** (no layer, no converter, no answer) it draws the old way. A converter that did not answer is left alone until
  the next start.
- **Memory:** converter, layer and about 12 MB of video memory are held only while a phone is connected. The stock film player uses the same.
- **Off:** start with a stick that holds `cpview_nolayer.txt`, then swap in the dongle: the old way until the next start.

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
- The new way of showing pictures in `cpvideo`: hiding and showing, reverse gear (while playing, on a still picture, for long), a camera signal
  that fails, a converter that does not answer, no layer, no memory, a second session. No conversion at the same time as the camera's,
  nothing drawn into a visible buffer, all memory given back.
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
- [x] **`reartest` (v5) once before flashing** (`GOOD` on 2026-12-31) — does the camera come up properly in reverse while the layer is in use? Flash v22 only after `GOOD`.
- [ ] Check the app that draws right into the screen memory: nothing broken when the volume bar or another screen comes up on top,
  or after reversing. If there is trouble, start with a stick that has a file
  `cpview_gdi.txt`, then swap in the dongle: until the next start the old way of drawing is used.

## Remaining — dongle (CarlinKit)
CarPlay over the cable and wireless, music, and switching to other apps and back were checked in the car (2027-01-01, iPhone). An empty box below has not
been checked yet.
- [ ] **New way of showing pictures** — scrolling does not wobble, the volume display is seen on top, the picture is back after reverse gear.
  If the screen stays black, switch it off with `cpview_nolayer.txt`.
- [x] **Screen change** — from the connection page to CarPlay, and to other apps of the unit and back.
- [x] **Cable and wireless** — both work. Wireless had failed because of an old CarPlay entry on the iPhone ([CPLINK](CPLINK.en.md)).
- [x] **Sound test `pcmtest`** — all four steps heard (2027-01-01). Sessions have sound too; before, the phone's sound output was set elsewhere.
- [ ] **Refresh clock of the display** (v31) — in the logs up to v27, 3 of 11 starts said `NO CLOCK` although there was one: a single delay during the
  check was enough to give up. Now it checks several times and leaves delayed refreshes out of the measurement. PC test only. The log should
  always say `in step with the refresh`, about 16.1 ms.
- [ ] **Film falls behind on busy screens** — in the v27 drive log pictures of 14 to 28 KB took 30 to 50 ms each to decode, up to 1.16 s behind. Try the
  dongle's bit rate setting with `tools/donglepc` first.
- [ ] **Music and directions break each other up, music lags** — in v27 and v28. Both went into one output in turns, and the queue filled to
  0.9 s and never shrank. Now one output for each stream, and the queue is kept at its length. Checked on the PC with the arrival times
  recorded in the car, not on the unit yet. Before flashing, `pcmtest` (steps 1 and 2) shows whether the unit plays two outputs at once:
  the low tone must go on without breaks.
- [x] **Raw capture** (v24) — stored on the unit and moved to the stick.
- [x] **Sound breaking up** — solved in v26 (heard on the unit, 2027-01-01).
- [ ] **v28** — keeps looking for the phone, first picture sooner, the "Use a cable" button. Only checked with a fake dongle on the PC. How the real one takes the
  button is not known.
- [ ] **Status bar** — time and Bluetooth sign at the bottom of the app's page.
- [ ] **USB hub** — dongle and stick together (the stock USB stack has a hub driver).
- [ ] **Android Auto** — not tested with a real phone. From v29 on `cpdec.dll` reads Baseline (CAVLC), `/etc/android_work_mode` is sent, and with Android key pictures, which make
  the phone set up its screen anew, are asked for only when there is no other way. On the PC: Baseline clips match ffmpeg bit for bit, the MIPS DLL in an emulator gives the same checksums
  (about as many instructions as CarPlay video), and the tests with a made-up dongle pass. Left: `tools/donglepc` on the PC with an Android 11+ phone and the dongle, then the unit.
- [ ] **Skipping a backlog of pictures** — in the first dongle session (v22) 300 pictures took 11.3 to 12.9 s, 5.3 to 11.0 s of it
  processing, and picture and touch were slow. v23 asks for a key picture once it is more than 0.25 s behind and drops what waits
  before it. v23 on the unit: the first 300 pictures took 111 ms on average and 994 at most (67 skipped),
  the next 300 29 ms and 182 at most. It still feels slow. v24 asks for fewer key pictures (it was every 5 s) and logs the time from a touch to the next picture.
- [x] **Whole session** (picture and sound checked) — connecting sets `cp_vlink`, and the phone's picture, sound and touch work
- [ ] **Key blocking (swallow)** — during a session LG does not also act on voice, call or SWC track
- [ ] **Key actions** — they do the right thing in CarPlay
  - 309 → call
  - 308 → end call
  - 301 / 302 → next / previous track (put right in v25)
  - 307 → Siri
- [ ] **Microphone** — Siri understands, the other side of a call hears you and no echo
- [ ] **The car's screen** — the car icon in CarPlay opens the map and the sound goes on
- [ ] **BT-defer** — while BT is playing, SWC track goes to BT, not CarPlay
- [ ] **Car position** — during a CarPlay session the DR position goes out every second. Does the map follow where the phone has
  poor GPS (underground, tunnels)? The dongle reads its setting (`GNSSCapability`) when a phone connects, so it may have to be
  unplugged and plugged in once.
- [ ] **Day/night switching** — CarPlay changes its look, after flashing a build that has it

Afterwards swap back to the USB stick, wait about 30 s and read `saved_cpview_log.txt` and `saved_cplink_log.txt`. The hook
only logs while a stick is in, so keys pressed while on the dongle are not in its log.

## Looked into only (unverified on the unit, details: [VEHICLE-DATA](VEHICLE-DATA.en.md))
- **Climate** — CarPlay supports it, but the stock dongle has no place for it. What is left is cpview drawing it over the
  CarPlay picture itself.
