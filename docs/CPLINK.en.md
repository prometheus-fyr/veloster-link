# cplink — dongle link architecture (CarPlay & Android Auto)

*(한국어: [CPLINK.md](CPLINK.md))*

The layer that talks to the CarlinKit CPC200-CCPA dongle. It is compiled into cpview.

```
  CPD1:    (USB class driver)                 app/cpusbd/  ★verified on the unit up to joining the stack, see below
    │
  cpusb    (byte pipe)                        app/cplink/cpusb.{c,h}
    │   ReadFile = bulk IN, WriteFile = bulk OUT. The contract with the driver is in cpusb.h
  cplink   (CarlinKit framed protocol)        app/cplink/cplink.{c,h}
    │   16-byte header (magic 0x55AA55AA | len | type | ~type) + payload, same for CarPlay and AA
  cpview   (in the slot app)
        on_video -> cpvideo : queue -> decode thread -> cpdec.dll (software decoder) -> RGB565 -> BitBlt
        on_audio -> cpaudio : waveOut, one output per format (music and directions together) + phoenix source grab
        on_plugged          : standby <-> projection, key interception signal (cp_vlink)
        hard keys (ISV hook) -> cplink_send_command,  touch -> cplink_send_touch
```

## Transport: the driver `cpusbd.dll`
The old design meant to do bulk transfers from user mode through requests to the `UWD1:` device. Reading the request
handlers showed that they are not a general USB interface but **iPod-only**: they start a session thread and build iPod
command packets. The result was also read from the wrong place, so it always looked like success. That path is gone.

This unit has no standard CE USB client (`usbd.dll`), and its USB stack (USBware) has no loader for other people's
drivers. So a small kernel driver registers itself with the running stack, the same way the stack's own mass-storage
driver does. It claims only the dongle (1314:1520, 1314:1521) and offers its two bulk pipes as `CPD1:`. It writes neither
to the registry nor to flash.

- **Safety.** Loading the driver does nothing. Before it registers, it checks a checksum over the stack's whole code and
  the list of registered drivers, and refuses anything but the version it knows. A power cycle undoes everything.
- **On and off.** The app loads the driver at every start, unless `cpview_off.txt` is on the USB stick. Once registered it
  stays until power-off. If the unit stops while joining, the next boot goes without the driver once.
- **Read size.** The driver asks for no more than the caller wants, in whole packets. A message whose length is a multiple
  of the packet size ends without a short packet, so a bigger request would hold its last part back until the next message.
- **Checked, and not checked.** The real stack code from the ROM was run in an emulator on the PC with a fake dongle:
  enumeration, late registration, big transfers, stall recovery, timeouts, unplugging in the middle of transfers, leaving
  other devices alone. On the unit, the app loads the driver by itself and it joins the stack.
  **A real dongle is still untested there.** How to try it is in [BUILD](BUILD.en.md).

## Flow
1. `cplink_open()` starts the heartbeat thread (2 s) and sends 11 greeting messages about 20 ms apart: `/tmp/screen_dpi`,
   `CP_OPEN`, night / hand-drive / charge mode, box name, box settings JSON (with the time), Wi-Fi on, 5 GHz, microphone,
   and the dongle's own audio off.
2. After 1 s it asks to connect to the last phone; after 15 s without a phone it opens for pairing. During a session it
   asks for a key picture every 5 s.
3. The link thread repeats `cplink_pump()`. After a damaged header it slides on byte by byte until it is back in step;
   messages that are too big are read and dropped. One-byte audio announcements and volume messages are not played as PCM.
4. Day/night: the key hook decides and tells cpview; `cplink_set_night()` sends 16 (night) / 17 (day) during a session and
   otherwise remembers it for the greeting and the next phone connection.
5. Microphone: the dongle's audio announcements switch it (8/9 Siri, 4/5 call). 16 kHz mono (format 5) goes out in pieces of
   40 ms; when announcement 3 names format 3, as for Android Auto calls, 8 kHz. A call started by Siri begins before Siri ends,
   so the two are counted apart.
6. Commands 3 (car icon) and 14 (put away) ask for the car's own screen. Only while cpview is on screen, the launcher gets the
   message of its own MAP key.
7. Phase (`0x03`) 0 ends the session: keys, sound and microphone are let go as if the cable had been pulled.
8. The car's position: `cpgps` sends it every second during a CarPlay session. The format is in [VEHICLE-DATA](VEHICLE-DATA.en.md).
9. Touches go out as down / move / up, scaled to 0–10000. A broken pipe ends the session, and the link is retried every 3 s.

## Video
The unit's hardware decoder does not decode High profile with the 8×8 transform, which is what a CarPlay dongle sends
(checked on the unit). Its driver takes Baseline (66) and Main (77) only and reports anything else as "not supported by
MAE2". The dongle has no setting for the profile (only size, fps and bit rate). So `cpdec.dll` does the decoding. [BUILD](BUILD.en.md) says how to make it and get it onto the unit.
- Only 16×16 blocks that changed get their colours converted, and only up to 24 rectangles around the changes are copied to
  the screen. The conversion is `y2r_mips.S` (MIPS assembly).
- With nothing on top of the window the picture goes right into the screen memory (`cpscreen`). As soon as any other window
  overlaps, GDI does the drawing, so that window is not painted over. While the app is hidden it only decodes. A file
  `cpview_gdi.txt` on the USB stick switches direct drawing off.
- When decoding falls behind, it goes on decoding but skips drawing; when the queue is full it starts over at the next
  key picture.
- For reverse gear or another source the window is hidden first. Drawing goes to an ordinary window, so there is no
  overlay problem.
- With a file `cpview_hw.txt` on the USB stick at power-on the hardware path (`cppush`) is used instead, for
  experiments with streams without the 8×8 transform.

## Logs
`\MD\cplink_log.txt` when a USB stick is in, otherwise `\Storage Card\cplink_log.txt` on the persistent flash (dongle
session). On the next boot with a stick, cpview moves it to `\MD\saved_cplink_log.txt`. (`\Temp` is volatile and not used.)
For video it writes, every 300 pictures, the time they took and how long the decoder was busy.
