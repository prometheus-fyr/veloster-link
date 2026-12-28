# Status

Validated on the unit in [HARDWARE.en.md](HARDWARE.en.md). "Proven" = observed on the real unit.

## Proven on-unit
- **Slot takeover / screen.** cpview boots inert, auto-arms, announces READY; the launcher folds it
  into the source order. Selecting the (former) DMB source shows our screen; **take / yield (to other
  sources and the reverse camera) / retake all work**, no reboot, no reset. Screen 800x480.
- **Stable boot.** READY-only announce is correct; USB kill-switch (`\MD\cpview_off.txt`) makes it
  recoverable.
- **On-unit H.264 decode.** A DShow graph renders MP4/H.264 through the **Alchemy** HW decoder +
  renderer (MPEG-TS / MPEG-1 containers are unsupported → feed raw H.264).
- **Audio routing.** Commanding phoenix to switch the active source to the SoC/USB-media path makes
  our waveOut PCM audible (found audible at sources 3/8/10; source 3 used). Must be re-asserted on
  every foreground entry.
- **Input model.** Hard keys (volume, track, phone, voice, MODE) are handled centrally and are NOT
  delivered to the foreground app as key messages — they reach a foreground app only via the
  launcher's **ISV hook** (phoenix REMOCON), which also lets us take them. The app takes touch.

## Integrated build (compiles + links; on-unit validation pending)
`cpview` now links the whole dongle path, all in one app:
- `app/cplink/` — `cpusb` (UWD user-mode USB), `cplink` (CarlinKit protocol, CarPlay+AA),
  `cppush` (DShow push source → Alchemy decoder via `IGraphBuilder::Render`), `cpaudio` (waveOut),
  `cplog` (USB-gated log, falls back to persistent `\Storage Card`, offloaded to USB on next boot).
- The link thread auto-starts and connects when a CarlinKit dongle is plugged (no USB file).
- Hard keys: `tools/cphook` builds `MatMessage.dll`, the kronos ISV hook; `tools/isvdeploy` installs
  it one-tap. `tools/cpushtest` checks the decoder media type with no dongle.

## Open / pending
- **Dongle end-to-end** (needs the dongle). Two first-contact unknowns, each isolated to one spot:
  (1) cpusb request-block offsets (`cpusb.c`); (2) decoder H.264 media type (`cppush.c
  fillMediaType`, mostly auto-negotiated by Render). The log (`cplink_log.txt`) pinpoints either.
- **Hard-key → CarPlay wiring.** The keycode map must be captured first (ISV hook log); then the
  `WM_APP+0x20` handler + mapping is added to cpview and reflashed. Media/call key codes in cplink.h
  are placeholders marked VERIFY.
