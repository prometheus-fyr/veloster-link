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
- a `cpview_off.txt` on the USB → stay inert (behave stock) — the **kill‑switch**;
- a `cpview_slot.txt` on the USB → arm and take the slot;
- neither → stay inert.

So a bad experiment is undone by dropping the kill file on the USB and rebooting — no reflash. Keep a
stock **recovery image** (build with `CPVIEW_RECOVER=1`) on hand regardless.

> Reflashing can brick the unit. It is advisable to verify behaviour with the USB probes first, and
> only flash once the slot app has been exercised and a recovery image is ready. This is not a
> prohibition — building, flashing and running are entirely the runner's own responsibility, and the
> author has not validated any of it beyond the target unit.
