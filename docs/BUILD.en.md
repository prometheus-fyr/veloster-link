# Development environment & build

*(한국어: [BUILD.md](BUILD.md))*

## Toolchain
The apps are Windows CE **MIPS32** binaries built with the legacy Microsoft **eMbedded Visual C++ 4.0
(SP2)** command‑line compiler for **MIPSII** (`clmips.exe` + `link.exe` + the CE 4.2 MIPSII "Standard
SDK"). CE 4.2 user binaries run on the unit's CE 6.0 by backward compatibility.

The toolchain is **not** shipped here. Install eVC4 SP2 (or extract its command‑line pieces) so that:
- `clmips.exe`, `link.exe` are under `%EVC4%\bin`
- the MIPSII SDK headers/libs are under `%EVC4%\sdk\Include\MIPSII` and `%EVC4%\sdk\Lib\MIPSII`

Then point the build at it:
```bat
set EVC4=C:\path\to\evc4
build.bat
```
Outputs: the production app at `app\cpview\out\` (`cpview_typhon.exe` = slot citizen,
`cpview.exe` = passive/diagnostic), probes at `tools\*\out\`.

### Trying the dongle driver (`cpusbd.dll`)
This is a kernel driver: if it goes wrong the unit can freeze. Power it off and on then. Nothing is written to flash or to
the registry. Do not do this while driving.
1. Put `app/cpusbd/out/cpusbd.dll` and `tools/cpusbtest/out/cpusbtest.exe` into one folder on the USB stick and start
   `cpusbtest.exe` from the file explorer. It looks at the USB stack (step 1), then joins it (step 2). No dongle needed.
2. `BOTH STEPS OK` means success. Switch the unit off and on afterwards. The log is `cpusbtest_log.txt` on the stick.

Talking to the dongle is the app's job.

### Checking the microphone (`mictest.exe`)
Finds out whether the unit's microphone records (for Siri and calls), without the dongle and without flashing.
1. Put `tools/mictest/out/mictest.exe` on the USB stick and start it from the file explorer.
2. Speak normally for the 5 seconds of `SPEAK NOW`.
3. It shows the result and ends 10 seconds later, or at once on a tap.
4. Listen to `mictest.wav` on the stick and look at `mictest_log.txt`. The recording has your voice in it, so pass on only the
   log.

### Reading the car's position (`gpsprobe.exe`)
Reads the position the unit hands to its navigation. It touches neither the GPS port nor any setting. The unit only updates the
position once the navigation has asked for it, so if none comes for 3 seconds (without a map the navigation never asks) the probe asks in its
place and takes the request back when it ends. Park with a clear view of the sky.
1. Put `tools/gpsprobe/out/gpsprobe.exe` on the USB stick and start it from the file explorer. It ends after 5 minutes, or at
   once when you tap the screen.
2. At `POSITION FOUND`, compare the latitude and longitude on the screen with a phone. The log is `gpsprobe_log.txt` on the
   stick. The screen also gives degrees, minutes and seconds, as a phone's compass does. The log holds the exact position, so do
   not pass it on.

### Software decoder (`cpdec.dll`)
The decoder is GNU C plus MIPS32 assembly, which eVC4 cannot build, so it is a DLL of its own. It needs a clang with the
`mipsel` target and python3 (WSL or Debian/Ubuntu: `apt install clang`).
```bash
bash app/cpdec/build.sh                    # -> app/cpdec/out/cpdec.dll
python3 tools/cpdectest/make_clips.py      # test clips (ffmpeg + libx264)
bash app/cpdec/test.sh                     # bit for bit against ffmpeg, on the PC
```
Measuring on the unit: put `cpdectest.exe`, `cpdec_t.dll` (`cpdec.dll` under another name: with the same name CE hands out the one the app has open) and the `.h264` and `.sum` files of `tools/cpdectest/out/` into
one folder on the USB stick and start `cpdectest.exe` from the file explorer. The result is on the screen and in
`\MD\cplink_log.txt`. `sum ok` means it is correct; `ms/picture` (decode + colour + copy) must be well below 33 for 30 pictures
a second.

60 fps test: put `tools/itetest/out/itetest.exe`, `cpdec_t.dll` and the `.h264` of `e1_30_800` and `e2_60_800` (made by `make_demo.py`) into one folder and start it.
It takes about a minute.
The rear camera uses the same hardware: **do not shift into reverse while it runs.** The pictures it made are kept as `\MD\ite_*.bmp`.

Reverse gear test: only when the test above went well, start `tools/reartest/out/reartest.exe` from the same folder. **Stand still with the foot
on the brake**, and as the yellow line at the bottom says, shift to R for about 5 seconds and back to P. Step 1 (once) does not use the
converter and only measures how long the camera takes to come on; step 2 (five times) is the same while a 60 fps clip plays. With less than
100 ms to spare in step 1, step 2 is left out. The result is on the screen and in `\MD\cplink_log.txt`.

For the app: `build.bat` puts `cpdec.dll`, `cpusbd.dll` and the key hook `MatMessage.dll` inside `cpview_typhon.exe`, which unpacks them to
`\Storage Card` when it starts, so nothing has to be carried over by USB. After changing the decoder run `build.sh`, then
`build.bat` again.

### Compiler flags (why)
`/D UNDER_CE=0x420 /D _WIN32_WCE=0x420 ... /D MIPSII /D UNICODE`, link
`/SUBSYSTEM:WINDOWSCE,4.20 /MACHINE:MIPS /ENTRY:WinMainCRTStartup`, libs `coredll.lib corelibc.lib`
(DirectShow in `cpvid` also needs `ole32.lib oleaut32.lib uuid.lib`). Notes learned on this SDK:
- Use `CoInitializeEx(COINIT_MULTITHREADED)` — CE's minimal COM rejects STA; there is no plain
  `CoInitialize` import.
- Avoid `<dshow.h>` in C; include `<objbase.h> <strmif.h> <control.h>` with `#define COBJMACROS` and
  declare the GUIDs locally.
- Use `CreateFontIndirect` (no `CreateFont`); `WM_NC*` mouse/paint messages are absent; a window needs
  `CS_DBLCLKS` to receive `WM_LBUTTONDBLCLK`.

## Deploying to the unit
A plain FAT USB stick mounts as `\MD`. The unit exposes a file explorer through its engineering menu.

**Probes (`tools/`)** — no firmware change:
1. Copy e.g. `cpvid.exe` (and any test assets) to the USB root.
2. Launch it from the unit's engineering file explorer.
3. It writes a log to `\MD\*.txt`; power off, pull the stick, read the log.

**Production app (`app/cpview`)** — firmware install (see [SLOT-TAKEOVER](SLOT-TAKEOVER.en.md) and
[`../firmware-tools/`](../firmware-tools)): build `cpview_typhon.exe`, repack the firmware so the
unused DMB source app is `cpview`, and flash. The app is fail‑safe:
- a `cpview_off.txt` in the root of the USB stick → all stop: no slot, no USB driver, no dongle. Plugged in later, it only
  stops the dongle link; the rest needs a reboot;
- no kill file → after checking the USB (or after 5 s without one) it starts by itself. There is no file to turn it on;
- a stick that takes longer than 5 s to mount (38 s has been seen) is too late for the kill file: it then only stops the
  dongle link, and the USB driver that is already loaded stays until the next reboot;
- the key hook `\Storage Card\ISV\MatMessage.dll` is also in the package. The launcher loads it at boot whenever it is there,
  whatever `ISV On` says (that only decides whether `ISVAgentKronos.exe` is started), so it cannot be deleted or replaced
  while the unit is running (error 32). During a flash the launcher ends first and the file can be overwritten. This was
  confirmed by a flash on the unit;
- if the unit stops while joining the USB stack, the next boot goes without the driver once.

Logs: while the dongle is in, they collect on `\Storage Card`, and a reboot does not wipe them. Start with a USB stick in,
or swap the dongle for one while running, and after about 10 seconds they are moved to `saved_cpview_log.txt` (app) and
`saved_cplink_log.txt` (dongle) on the stick. The originals are deleted only after the copy has been read back. This also
works with the kill file on the stick.

So a bad experiment is undone by dropping the kill file on the USB and rebooting — no reflash. Keep a
stock **recovery image** (build with `CPVIEW_RECOVER=1`) on hand regardless.

> Reflashing can brick the unit. It is advisable to verify behaviour with the USB probes first, and
> only flash once the slot app has been exercised and a recovery image is ready. This is not a
> prohibition — building, flashing and running are entirely the runner's own responsibility, and the
> author has not validated any of it beyond the target unit.
