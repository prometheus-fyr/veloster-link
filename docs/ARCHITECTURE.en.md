# Architecture: how the app lives on the unit

*(한국어: [ARCHITECTURE.md](ARCHITECTURE.md))*

This describes, at the interoperability level, how a native app coexists with the unit's launcher,
audio routing and video stack. It is the result of observing the unit's own behaviour; it contains
no LG binaries and no internal firmware addresses.

## 1. The launcher ("kronos") citizen contract
The launcher starts each source application and arbitrates which one owns the screen.

- **Keep‑alive:** no heartbeat. The launcher considers an app alive as long as its process is running
  **and** it owns a top‑level window whose **window class equals the slot name**. Our app registers a
  window of that class and keeps it (hidden when not foreground).
- **Boot announce:** after launch, an app announces **READY** to the launcher (one IPC message). Only
  then is it folded into the audio/GUI ordering; before that it receives nothing. Our app sends READY
  **once** after it is armed, and never sends the one reserved acknowledgement message unsolicited
  (that message is a factory‑reset acknowledgement — sending it out of turn resets the unit).
- **Foreground control:** the launcher then drives visibility with **SHOW / HIDE / DISPLAY‑ON /
  DISPLAY‑OFF** messages, and **reverse‑gear on/off** (the backup camera takes the screen). Our app
  shows/hides its window and replies with the matching acknowledgements, and yields on HIDE /
  DISPLAY‑OFF / reverse. A **sleep** request is answered with its confirm.

All of this travels over a single windows‑message IPC channel the unit's apps already use; the app is
a well‑behaved citizen of it rather than impersonating anything.

## 2. Screen and audio are decoupled
Which app owns the **screen** (decided by the launcher) is **independent** of which **audio source**
the amplifier is playing (decided by the MICOM bridge, "phoenix"). Taking the screen does **not**
route our audio.

- Full screen notices. `0x12` from the launcher means that one comes up, `0x13` that it is gone. When it finds `upgrade.lgu` on a USB stick,
  the update program (`Abraham.exe`) is started this way too, and until it has been answered the launcher locks all keys. So our window goes
  behind everything while there is a notice.
- Our app writes PCM to the SoC's **waveOut** device.
- To make that audible we ask phoenix to set the **active audio source** to the SoC/USB‑media path
  (a "release‑sound" source‑switch message carrying `{source, type}`).
- The source **does not auto‑select and does not persist**: it must be re‑asserted **every time** the
  app comes to the foreground, and periodically while foreground. On this unit the tone was audible at
  a few source indices; the USB‑media index is the one we use.
- The return from reverse gear is the exception: when the sound was ours before, it is not asked for again. phoenix passes a request on to the
  MICOM even for the same source, and that seems to break the music.

## 3. Video
- The unit's DirectShow graph with the **Alchemy** HW decoder + renderer serves stock playback (MP4), but it does not
  decode High profile with the 8×8 transform, which is what a CarPlay dongle sends. Projection video therefore goes
  through a software decoder (`cpdec.dll`) and is drawn in an ordinary window; see [CPLINK](CPLINK.en.md).
- The dongle delivers a raw **H.264 elementary stream**. The unit has no TS/MPEG‑1 parser, only MP4.
- (On the hardware path) the decoder draws to a **hardware overlay plane** that the compositor (`layer_control`) shows for
  the **foreground source slot**. A plain app launched from the file explorer does not get the plane
  (its window stays black even when decode succeeds); rendering inside the foreground slot is expected
  to get it.

## 4. Input model
Hard keys — **volume, track previous/next, phone, voice, source/MODE** — are handled **centrally** by
the launcher / MICOM and routed to the active **source / media controller**, **not** to the foreground
GUI app. (Track keys, for instance, control the active media source regardless of what is on screen.)
The foreground app receives **touch**. Projection control therefore runs over touch (and the dongle's
own channel); remapping a specific hard key to the projection would require patching the launcher's
key routing, which this project does not do.
