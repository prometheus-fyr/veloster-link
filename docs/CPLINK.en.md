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
        on_audio -> cpaudio : waveOut, one output for each stream (1 music, Siri, calls; 2 directions) and format + phoenix source grab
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
  A real dongle works there (2027-01-01).

## Flow
1. `cplink_open()` starts the heartbeat thread (2 s) and sends 12 greeting messages about 5 ms apart: `/tmp/screen_dpi`,
   `/etc/android_work_mode` (Android phones are only accepted while it is 1; the dongle sets it back when a phone leaves, so it is sent again then),
   `CP_OPEN`, night / hand-drive / charge mode, box name, box settings JSON (with the time), Wi-Fi on, 5 GHz, microphone,
   and the dongle's own audio off.
2. After 0.5 s it asks to connect to the known phone, and keeps asking: 1 s after "not found", every 8 s without an answer, every 15 s after three minutes. Never
   while a phone is busy connecting. Pairing (1012) opens by itself only if the dongle knows no phone (`0x12`), otherwise by the button. When the phone goes,
   this starts over. On phase 7 the display is made ready, so that the first picture does not have to wait for it (it took 0.4 to 1.4 s). While there is no phone, cpview shows a connection page: the dongle's
   Bluetooth name (`0x0d`), the progress (commands 1003 to 1011), the PIN (`0x0c`), and the buttons "Connect my phone" (1002) and
   "Pair a new phone" (1012). The first wireless connection is made by choosing that name in the phone's Bluetooth settings. From v24 on, key picture
   requests, day/night and the position only go out once phase 8 (the picture has started) has come. A key picture is asked for after
   30 s once the screen has been still for 0.7 s, or after 120 s if it never is.
   While a phone connects over the air there is one button, "Use a cable" (v28). The dongle ignores a cable during that time. The button sends `0x0F` (disconnect);
   if no phone shows on the cable within 4 s, the dongle is started again with `autoConn` off. After a minute without a cable it goes back to wireless.
   This follows published analysis; not yet tried with the real dongle.
3. The link thread repeats `cplink_pump()`. After a damaged header it slides on byte by byte until it is back in step;
   messages that are too big are read and dropped. One-byte audio announcements and volume messages are not played as PCM.
   The third value of the audio header is the stream number. Music and directions often have the same format: without the number they
   share one output, play in turns, and both break up. The dongle sends sound only as fast as it is played, so a queue that has grown
   does not shrink by itself. `cpaudio` leaves 5 to 15 ms out of each chunk while it is long, and adds as much when it runs low.
4. Day/night: the key hook decides and tells cpview; `cplink_set_night()` sends 16 (night) / 17 (day) during a session and
   otherwise remembers it for the greeting and the next phone connection.
5. Microphone: the dongle's audio announcements switch it (8/9 Siri, 4/5 call). 16 kHz mono (format 5) goes out in pieces of
   40 ms; when announcement 3 names format 3, as for Android Auto calls, 8 kHz. A call started by Siri begins before Siri ends,
   so the two are counted apart.
6. Commands 3 (car icon) and 14 (put away) ask for the car's own screen. Only while cpview is on screen, the launcher gets the
   message of its own MAP key.
7. Phase (`0x03`) 0 ends the session: keys, sound and microphone are let go as if the cable had been pulled. 13 = the connection
   failed. Over Wi-Fi it came without a 7 before it, some 20 to 30 s after PLUGGED (see STATUS).
8. The car's position: `cpgps` sends it every second during a CarPlay session. The format is in [VEHICLE-DATA](VEHICLE-DATA.en.md).
9. Touches go out as down / move / up, scaled to 0–10000. A broken pipe ends the session, and the link is retried every 3 s.

## Video
The unit's hardware decoder does not decode High profile with the 8×8 transform, which is what a CarPlay dongle sends
(checked on the unit). Its driver takes Baseline (66) and Main (77) only and reports anything else as "not supported by
MAE2". The dongle has no setting for the profile (only size, fps and bit rate). So `cpdec.dll` does the decoding. `app/cpdec/h264_cavlc.h` reads the Baseline (CAVLC) of Android Auto. [BUILD](BUILD.en.md) says how to make it and get it onto the unit.
- **Normally the chip draws** (from v22 on). It converts the picture into a buffer that is not visible, and a layer of the display changes
  over to it as a whole at a refresh. The aim is the refresh 20 ms after the picture came, and pictures at 30 fps are kept evenly at two
  refreshes each. See [Drawing with the chip](#drawing-with-the-chip-ite-and-a-layer-of-the-display) below. Without the chip, or while the
  rear camera needs it, the next two points apply. A file `cpview_nolayer.txt` leaves the chip out altogether.
- Only 16×16 blocks that changed get their colours converted, and only up to 24 rectangles around the changes are copied to
  the screen. The conversion is `y2r_mips.S` (MIPS assembly).
- With nothing on top of the window the picture goes right into the screen memory (`cpscreen`). As soon as any other window
  overlaps, GDI does the drawing, so that window is not painted over. While the app is hidden it only decodes. A file
  `cpview_gdi.txt` on the USB stick switches direct drawing off.
- When decoding falls behind, it goes on decoding but skips drawing. More than 0.25 s behind it asks for a key picture
  (at most every 3 s), and when one comes, the pictures waiting before it are dropped (from v23). When the queue is full it
  starts over at the next key picture.
- For reverse gear or another source the window is hidden first. Without the window there is no key colour, so the layer is not seen either.
- With a file `cpview_hw.txt` on the USB stick at power-on the hardware path (`cppush`) is used instead, for
  experiments with streams without the 8×8 transform.

### Drawing with the chip: ITE and a layer of the display
Apart from the decoder the chip has a colour converter and scaler, driver `ITE1:` (`mae_ite.dll`). The stock film player and the rear
camera use it. `app/cplink/cpite.c` calls it. On the unit colours and size were right, at about 5 ms a
picture. **A 640x384 clip ran at 60 a second with none of 240 pictures late** and 21% of the processor free. The app uses it
from v22 on, at 800x480 and 30 fps. The results for each size and rate are in [STATUS](STATUS.en.md); `tools/itetest` measures them.
- `DeviceIoControl(0x232008, request of 0x3a0 bytes)`. It returns when the job is done, so a thread of its own calls it while the
  processor decodes the next picture.
- The request holds physical addresses. The decoder's memory comes from `MEM1:` (allocate `0x220404`, free `0x220408`, region 1 = video,
  2 = screen, 4 = rear camera).

| Offset | Meaning |
|---|---|
| `0x00`, `0x04` | `0x050903a0`, 1 = write the cache back first |
| `0x08`, `0x0c`, `0x10` | horizontal and vertical ratio (source/screen, 16.16), 1 = no scaling |
| `0x14` | 6 filters of 32 steps, four weights each (sum 64) |
| `0x314` to `0x340` | colour matrix, 9 factors (times 1024, bit 12 = minus) and 3 offsets (times 16) |
| `0x348`, `0x34c` | `0x400` = 4:2:0 in three planes, height<<16 \| width |
| `0x350` to `0x364` | Y, Cb, Cr: address and bytes per line |
| `0x368` to `0x374`, `0x37c` | 8 = RGB565, height, output address, bytes per line, 1 |

- As the chip does the scaling, the phone can be asked for a smaller picture, which shortens decoding. At most, on the unit: 70 a second at
  640x384, 52 at 720x432, 58 at 800x480.
- How it scales (checked against pictures the unit made, within one step): screen pixel `i` is mixed from source pixel `i*ratio >> 16` and
  the next one, with filter step `(i*ratio >> 11) & 31`. The colour planes use half the ratio.
- **The ITE writes RGB565 with the two pixels of each pair swapped** (the left one in the upper half of the 32-bit word). Each bit of the
  output setting (`0x368`) was tried and none changes the order (`0x4` = RGB555, `0x10` = red and blue exchanged, `0x100` and up = no
  effect). The normal screen has the other order, so the picture goes to a layer of its own, see below.
- Tried and dropped: at a width of 600 or 650 the scaling filter could undo the swap (checked on the unit), but the enlarged picture was
  soft. **800x480 in strips of 32 pixels at a ratio of 33/32 stopped the hardware until the unit was restarted.** Keep to what has been
  tried: 64x16 and more, ratio 1 or less.
- **It is shown in a layer of its own** (`app/cplink/cplayer.c`), as the stock film player and the rear camera do it. The picture is
  finished in a buffer that is not visible, then its address is handed over and the whole picture changes at the next refresh. Drawing
  straight into the screen while it is being read out makes scrolling wobble. The commands go through `ExtEscape`.

| Command | Meaning |
|---|---|
| `0x229c4c`, `0x229c50` | make a layer (number, `winctrl0` to `2`, `winbufctrl`, 0, 0, 0), remove it |
| `0x229c44`, `0x229c48` | switch the layer with this number on, off |
| `0x229c78` | {number, 0, physical address}: gives the buffer that is not shown this address and makes it the next one. Not to be used with DBM on (below) |
| `0x229c54` | {number, 0, physical address}: the same address for both buffers. This is how the stock player and we change the picture |
| `0x229c74` | sixth value 1 = read the registers. Bit 0 of `winbufctrl` = next buffer, bit 1 = the one shown |
| `0x229c5c` | read the colour key |

- The number of the layer is `Index` in the registry under `Drivers\Display\AU13XXLCD\Windows\MAE`. `winctrl1` = `6<<25` (RGB565, order 00) \|
  width-1 `<<11` \| height-1, `winctrl2` = `3<<24` (colour key) \| bytes per line `<<8`.
- It is seen only where the window is painted in the key colour. So the volume display and the like stay on top of the film, and hiding
  the window hides the layer.
- **With bit 23 (DBM) of `winctrl2` set, the display goes from one buffer to the other by itself at every refresh** (seen on the unit: bit 1
  of `winbufctrl` changes about every 16 ms). With different pictures in them, the film jumps to and fro. So both buffers always get the
  same address, and bit 1 only serves as a clock that tells when there is a refresh. Without DBM it never changes. If there is no clock,
  the time of a refresh is waited for.
- **Can a small picture be asked for?** Of the dongle, yes: `ProceessCmdOpen` in its firmware stores width, height and rate of OPEN in
  `HU_SCREEN_INFO` without checking them, and restarts its phone service once when they change. The rate is an upper limit; in a published
  capture at 60, 76% of the pictures came 16 to 17 ms apart. The iPhone is the open question: the smallest screen Apple tells developers
  to test with is 748x456, so 650x384 may be refused or come out cut off. Android Auto only sends fixed sizes such as 800x480.
- **The driver takes no lock.** Called at the same time as by the rear camera (`layer_control.exe`), one side can wait for ever. So
  `app/cplink/cprear.c` is asked for reverse gear right before each job. Checked on the unit with
  `tools/reartest`: five times in reverse while a clip played, the converter was free 327 to 347 ms before the camera each time, and the
  camera never stood still.
  - `PNX_RearGearOn` in the launcher sets a variable (`kronos` `0xa9bf0`) and switches the camera on only after a timer of 200 ms (1000 ms
    in some states, such as during voice recognition). A job is done long before that.
  - While the camera uses the converter, `0x155c4` (its threads exist) in `layer_control` is 1 and `0x155d4` (they rest) is 0. Both programs
    are only read, with `ReadProcessMemory`.
  - If the checksums of their code differ from this unit's firmware, the converter is not used.
  - Should the camera still miss an answer and stand still, `cpite_rescue` sends one more job whose answer the camera gets. Running the
    decoder below normal priority (251) cost 2.6 ms a picture, as other programs went first.

## The app's pages
`app/cpview/ui.c` draws them with the stock apps' pictures (`\Storage Card\skin`) and font (`HDBa1`), read from the unit at run time. They are not in this repo.
The skin (A/B/C) follows `\Storage Card2\DATA\info\skin_type_db.dat` (1 byte), the language `\Storage Card2\DATA\KRONOS\LanguageID.cfg` (DWORD, 0 = Korean,
1 = English); anything but Korean gives English. The status bar at the bottom (time, Bluetooth, mute) is drawn by the unit's `statusbar.dll` (`STATUSBAR_Draw(HDC)`, y=440, 40 high). A change in the settings arrives at once as 0x15 (language) or 0x16 (skin) from the launcher.
The texts are in `ui_text.txt`; run `mkstr.py` after a change.

## Raw capture
Off unless wanted (from v28): a file `cpview_capture.txt` on a USB stick switches it on from the next start, a stick without that file off again. Then every message to and from the dongle is kept with its time in `\Storage Card\cpcap.bin` (`app/cplink/cpcap.h`). When a USB stick is plugged in it
is moved to `\MD\cpcap_NN.bin`, and the title line of the app's page says when the stick can be removed. To read: `python tools/cpcap/cpcap.py cpcap_01.bin OUTDIR`.
- At most 32 MB, and 32 MB of the flash stay free. Of each session the first 4 MB of pictures and 2 MB of sound are kept whole, later only length and time.
- The microphone, sound during calls and the car's position are not stored. The phone's name and addresses are, so do not hand captures on.
- The dongle's own log (message `0x88`) comes encrypted by its maker, so it is not used. While sending it the dongle does nothing else for about 6 s.

## Sound and the Wi-Fi channel
- The dongle sends sound exactly as fast as it is played (11520 bytes every 65 ms). Started with the first piece, the queue is empty before each next one and
  the sound breaks up. So an empty queue first gets 150 ms of silence (120 ms up to 24 kHz) (v26). `ran dry` in the log counts it.
- **When wireless fails after 30 s** (phase 13, 29.7 s after PLUGGED, no 1009). The cause was old pairing data on the iPhone (2027-01-01). Channel, heartbeat
  order and the `gps` settings made no difference, and the greeting of a project where wireless works failed in the same way. Cure: forget the car on the iPhone
  under **Settings > General > CarPlay**, forget the dongle in Bluetooth and Wi-Fi as well, restart the phone, pair again. Bluetooth and Wi-Fi alone were not
  enough. Since then it connected by itself about 8 s after each start of the dongle (twice, on the PC).
- `tools/donglepc` runs the app's `cplink.c` on a Windows PC. Look at connection trouble there before going to the car.

## Logs
`\MD\cplink_log.txt` when a USB stick is in, otherwise `\Storage Card\cplink_log.txt` on the persistent flash (dongle
session). On the next boot with a stick, cpview moves it to `\MD\saved_cplink_log.txt`. (`\Temp` is volatile and not used.)
For video it writes, every 300 pictures, the time they took and how long the decoder was busy.
