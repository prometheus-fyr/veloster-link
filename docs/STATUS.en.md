# Status

*(한국어: [STATUS.md](STATUS.md))*

For the one unit in [HARDWARE.en.md](HARDWARE.en.md). "Checked" only means seen on the real unit.

## What works (checked in the car)
On 2027-01-01, with an iPhone and a CarlinKit CPC200-CCPA.

- **CarPlay over the cable and wireless** — picture, sound and touch.
- **Playing music.**
- **Switching to other apps and back** — the app makes way for navigation, settings, radio and so on; the DMB button brings it back.
- **Steering wheel keys** — next/previous track and call go to CarPlay, and the stock software does not react as well. While the car's own Bluetooth is playing,
  the track keys go there.
- **The car icon** — in CarPlay it opens the map, and the sound goes on.
- **Status bar** — time and Bluetooth sign at the bottom of the app's page.
- **Taking the slot** — take, yield, retake, with no reboot or reset. In reverse gear the camera gets the screen, and the app comes back only if it was there before.
- **Sound in the background** — goes on under the navigation and settings screens, yields to radio and USB.
- **USB driver** — loads by itself from internal storage at start, joins the USB stack and talks to the dongle.
- **Kill switch** — `cpview_off.txt` on the USB stick switches the whole app off.

## What is left
Implemented, but not checked in the car yet.

- [ ] **Calls and Siri** — recording with the unit's microphone is checked. Whether the other side hears you without echo, and whether the voice key on the steering wheel starts Siri and Siri understands, is not.
- [ ] **The car's position** — the unit's dead-reckoning (DR) position goes to the phone every second. Does the map follow where the phone has poor GPS (underground, tunnels)?
- [ ] **The "Use a cable" button** — changes to the cable while a wireless connection is being made. How the real dongle takes it is not known.
- [ ] **Quick reconnect** — keeps looking for a phone that was not found, and gets the display ready before the first picture.
- [ ] **Day/night** — CarPlay changes its look by the same rule as the stock screens.
- [ ] **Things on top of the picture** — the volume display shows properly, and the picture is back after reversing during CarPlay.
- [ ] **USB hub** — dongle and USB stick together. The stock USB stack has a hub driver.

## What does not work
- **Android Auto** — not tested, and not expected to work yet. Its video is Baseline (CAVLC), which `cpdec.dll` cannot read, and the dongle is not told to accept Android
  phones. The unit's hardware decoder does Baseline, so it may work that way (`cppush`).
- **60 fps** — the processor is too slow, see the measurements. The app asks for 30.
- **CarPlay through the hardware decoder** — it does not support High profile with the 8×8 transform, hence the software decoder.
- **Climate** — CarPlay supports it, but the dongle has no place for it ([VEHICLE-DATA](VEHICLE-DATA.en.md)).

## Measurements (on the unit)
### Video
The clip is 6 s of a scrolling list and 4 s of a map, without dongle and sound (`tools/itetest`).

| 800x480 | Decoding (list / map) | Pictures drawn | Latest picture | Processor left |
|---|---|---|---|---|
| Drawn by the processor, 30 fps | 11.5 / 25.4 ms, plus about 11 ms of drawing | list 180/180, map 86/120 | 79 ms | 20% |
| **Drawn by the chip, 30 fps (what the app does)** | 12.4 / 26.1 ms | **300/300** | 34 ms | **45%** |
| Drawn by the chip, 60 fps | 16.8 / 26.1 ms | 600/600, but falling behind | list 0.2 s, map 2.5 s | 0% |

- The decoder is bit-identical to ffmpeg on Main, High and High 8×8 test clips.
- 640x384 ran at 60 with none of 240 pictures late, but it is too soft when enlarged to the screen.
- The screen refreshes every 16.07 ms (62 times a second), so it is not what limits the rate to 30.
- The colour converter is shared with the rear camera. In the reverse gear test (`tools/reartest`) it was free more than 300 ms before the camera every time.

### The car's position
12 satellites after about 2 s, about 5 updates a second, heading within 1 degree of a phone. Against the phone the GPS value was about 60 m off and the DR one about 25 m (the phone
shows whole seconds, so the times differ a little).

## Keys
Intercepted only during a live session (cpview signals the event `cp_vlink`), whether or not the app is on screen.

| Key | Code | What happens |
|---|---|---|
| Steering wheel next / previous | 301 / 302 | to CarPlay, or to the car's Bluetooth while that is playing |
| Voice | 307 | to Siri |
| Call / end call | 309 / 308 | to CarPlay |
| MODE | 303 | left alone (source switch) |
| Panel next / previous | 805a notification 0x14 / 0x13 | cannot be blocked, stays stock |
| Volume | — | handled by the MICOM, never reaches the app |

## Good to know
- **If wireless keeps failing after about 30 s**, old pairing data on the iPhone may be the reason. The cure is in [CPLINK](CPLINK.en.md#sound-and-wireless).
- **After flashing**, delete or rename `upgrade.lgu` on the stick. Otherwise the launcher asks about the update at every start, and the keys are locked until it is answered.
- **For trouble**, files on the stick: `cpview_nolayer.txt` (do not draw with the chip), `cpview_gdi.txt` (do not draw right into the screen memory), `cpview_capture.txt` (record
  what goes to and from the dongle).
- **The driving-video lockout** goes away along with the stock DMB app. Bypassing it is not a goal; do not watch video while driving ([DRIVING-LOCKOUT](DRIVING-LOCKOUT.en.md)).
