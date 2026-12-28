# cplink — dongle link structure (CarPlay & Android Auto)

Pre-built so that when the CarlinKit CPC200-CCPA arrives it can be wired up and tested immediately.
Three layers:

```
  cpusb   (UWD user-mode USB transport)   cpusb.h / cpusb.c
    │   open "UWD1:", OPEN the dongle, raw bulk IN/OUT (no kernel driver, no USBware patch)
  cplink  (CarlinKit framed protocol)     cplink.h / cplink.c
    │   16-byte header (magic 0x55AA55AA | len | type | ~type) + payload; one protocol for BOTH
    │   CarPlay and Android Auto (mode chosen in CP_OPEN). Pump reads+dispatches; send touch/command.
  cpview  (integration — the slot app)
        on_video -> DShow push source -> Alchemy H.264 decoder -> renderer (our window)
        on_audio -> waveOut (+ phoenix source grab, AUDIO_SRC)
        on_plugged -> standby screen <-> active projection
        hard keys (from the ISV hook, WM_CP_HARDKEY) -> cplink_send_command(...)
        touch (WM_LBUTTONDOWN/MOVE/UP) -> cplink_send_touch(...)
```

## Message flow
1. `cplink_open()` opens `UWD1:`, OPENs the dongle, sends `CP_OPEN` (width/height/fps/dpi/format/mode)
   and a first heartbeat.
2. A link thread calls `cplink_pump()` in a loop: it reads a 16-byte header, validates
   `magic`/`~type`, reads `length` payload bytes into the reassembly buffer, and dispatches:
   - `CP_VIDEO` → H.264 ES (after the video sub-header) → `on_video`
   - `CP_AUDIO` → PCM (after the audio sub-header) → `on_audio`
   - `CP_PLUGGED` / `CP_UNPLUGGED` → `on_plugged`
   - heartbeat/settings/phase → (noted)
   It also emits a heartbeat every ~2 s.
3. Host → box: `cplink_send_touch(action,x,y)`, `cplink_send_command(value)` (Siri, mic, media keys,
   call/end — the ISV-hook keycodes map to `CPCMD_*`).

## CarPlay vs Android Auto
Same transport and framing; the dongle switches behind `CP_OPEN.phoneWorkMode` / box settings. The
head-unit side (decode, render, audio, input) is identical, so cpview needs no per-mode branches
except any UI hints from `on_plugged`.

## What is scaffold vs confirmed-with-the-live-dongle (TODO)
- **cpusb request-block field offsets** (`OFF_BUF/OFF_EP/OFF_LEN/OFF_RET`, transferred-count readback)
  — from static RE; confirm on the first live bulk OPEN/IN/OUT.
- **Video/audio sub-header sizes and fields** (`CP_VIDEO_SUBHDR`, `CP_AUDIO_SUBHDR`, audio rate/ch) —
  parse from the first real frames.
- **`CPCMD_*` key/command codes** and **touch coordinate scale** — verify against the dongle.
- **Byte-stream resync** in `cplink_pump` (currently drops a frame on a bad header) — add if the pipe
  ever returns mid-message.

## First live test (when the dongle arrives)
1. `cpusb_open()` alone: confirm `UWD1:` opens and OPEN (type 0x04) reaches the configured state
   (GET_VERSION already worked on-unit).
2. One bulk IN: confirm a `CP_PLUGGED` / box-settings message arrives with a valid header.
3. Feed `on_video` H.264 into the DShow push source (see cpview video render) → picture on screen.
4. `on_audio` → waveOut; `send_touch` → cursor moves on the phone; `send_command` → media keys.
