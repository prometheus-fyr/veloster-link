# Status

*(한국어: [STATUS.md](STATUS.md))*

Validated on the unit in [HARDWARE.en.md](HARDWARE.en.md). "Proven" = observed working on that real
unit. It has **not** been tested on any other unit, trim, region or firmware, and no behaviour or
portability is guaranteed. Building, modifying, flashing and running this is the runner's own
responsibility.

## Proven (on the target unit)
- **Slot takeover / screen.** The app boots inert, arms from USB, announces READY, and the launcher
  folds it into the source ordering. Selecting the (former) DMB source shows our screen; **take,
  yield (to other sources and the reverse camera) and retake all work**, across many cycles, with no
  reboot and no reset. Screen is 800 × 480.
- **Stable boot.** READY‑only announce is correct; the unit boots normally with the app inert, and the
  USB kill‑switch makes slot experiments recoverable.
- **On‑unit H.264 decode.** A DirectShow graph renders MP4/H.264 through the **Alchemy** HW
  decoder + renderer (MPEG‑TS / MPEG‑1 containers are unsupported → feed raw H.264 instead).
- **Audio routing.** Commanding the MICOM bridge to switch the active audio source to the SoC/
  USB‑media path makes our waveOut PCM audible at the amplifier. The source must be re‑asserted on
  every foreground entry (it does not auto‑select or persist).
- **Input model.** Hard keys are global (handled by the system / active source), not delivered to the
  foreground app; the app is driven by touch.

## In progress / open
- **In‑slot video display.** Decode succeeds but a plain app's window stays black (the HW overlay
  plane is shown only for the foreground slot). Next: render inside the foreground slot (cpview) to
  confirm the plane appears.
- **Dongle transport.** Driving the CarlinKit CPC200‑CCPA's bulk pipes from user space and carrying
  the projection protocol over it — not yet wired up (hardware pending).
- **End‑to‑end projection.** Push the dongle's H.264 into the Alchemy decoder, route PCM via the audio
  source‑switch, send touch back to the phone.

## Known limitations
- The `cpvid` / `audiotest` probe windows don't exit on double‑tap (their window class is missing the
  double‑click style); power‑cycle to exit. Cosmetic, fix pending.
