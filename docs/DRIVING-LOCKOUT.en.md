# How the "no video while driving" lockout (DMB lockout) works

> Reverse-engineering of the stock DMB app and the MICOM bridge to show **where** the "for your safety you cannot view video while driving" lockout is enforced and **what it keys off**. Korean: [DRIVING-LOCKOUT.md](DRIVING-LOCKOUT.md)

## Summary

- **The lockout is enforced in the app, not the system.** The system only *notifies* the DMB app of a driving/parking state; the stock DMB app (`typhon.exe`) is what blanks its own video and shows the warning screen. The system does not force-kill the video plane.
- **Gear position (P/R/N/D) is not used.** The head unit has no gear-selector wiring at all. The driving/stopped decision keys off two inputs — a **vehicle-speed pulse** and a **parking-brake signal** — both received by the MICOM and relayed through phoenix. Only reverse (R) arrives separately, as a dedicated rear-camera signal.
- **Replacing the DMB app with cpview is expected to remove this lockout along with it.** Bypassing the lockout is not a goal of this project, and cpview does not tamper with the speed or parking signals; it is a side effect of the app that did the blanking no longer being there. (Unconfirmed on the unit, [STATUS](STATUS.en.md) test #6.)

## Prerequisite — does the symbol map match the binary?

We have previously misread a binary whose symbol map was stale, so before trusting any address we confirmed each `.map` is the build of its `.exe` (see [METHODOLOGY](METHODOLOGY.en.md)).

| Binary | TimeDateStamp (PE ↔ map) | ImageBase | Symbol prologue hits | Verdict |
|---|---|---|---|---|
| `typhon.exe` (DMB) | `0x5930cba3` match | `0x10000` match | 7/7 (`addiu sp,sp,-N`) | trusted |
| `phoenix.exe` (MICOM bridge) | `0x50f8f6d9` match | `0x10000` match | hit | trusted |

MIPS32 LE PE. Function file offset = `.text rawptr + (map offset)`; we checked that the first word at each symbol is a MIPS prologue.

## 1. Where it is enforced — app level (`typhon.exe`)

The system **notifies** the DMB app of the driving/parking state as a message; the app reacts in its own handler.

```
MSG_Driving (RVA 0x2d5b4) ──▶ CDmbManager::Drive() (0x20500)
MSG_Parking (RVA 0x2d608) ──▶ CDmbManager::Park()  (0x206b8)
```

What `Drive()` does (confirmed by disassembly):

- Sets a driving flag.
- Depending on the DMB UI state, calls **`ShowRadio()`** (hide video / show the restriction screen) or `ShowTv()`.
- **Turns off its own DShow video**: `NxDisableVideo` (0x201f4) → `CDmbNxControl::NXAPI_DshowDisableVideo` (0x23e70) → `libnx_dshow_disable_video`.
- The warning string "for your safety you cannot view video while driving" and the dialog `CDriveDlg` are all owned by the DMB app.

Key point: **the system does not force the video plane off.** It only sends the notification; the decision and the blanking are the app's. (That is why the rear camera still shows video while moving — evidence that the plane itself is not globally gated.)

## 2. What the driving/stopped state keys off — speed + parking brake (`phoenix.exe`)

phoenix bridges the MICOM (vehicle microcontroller) and the WinCE apps. It has **no gear/shift/PRND symbols at all.** Its vehicle-state inputs are only:

| Input | Symbol | Meaning |
|---|---|---|
| Parking brake | `CAudioMicom::ResponseParkingsignal` (0x12e58) | Parses the parking-signal byte of the MICOM frame |
| Vehicle speed | `CAudioMicom::EventSpeedRegulation` (0x14f78), global `ulSpeedCountSum` (0x2ea2c) | Speed-pulse accumulation (vehicle speed) |
| Reverse (R) | dedicated rear-camera signal (kronos RGEAR 0x1f/0x20) | Not a gear position — a single reverse-lamp line |

Therefore:

- **"Stopped" = speed == 0.** Independent of gear.
- **"Parked / video allowed" = parking brake engaged.** The head unit does not know the P position itself.
- In D but stationary (speed 0) reads as "stopped" to the head unit; in P but creeping reads as "driving".
- **The exact speed threshold (zero vs a few km/h) lives in the MICOM firmware,** not in these WinCE binaries → on-unit measurement territory.

## 3. Implications for cpview (the slot-takeover app)

- cpview replaced `typhon` and has **no** `MSG_Driving` handler → the driving notification is only logged → the blanking done by the stock app is not expected to happen.
- CarPlay/AA are UIs intended for use while driving (navigation, calls). Even so, do not use this to watch video while driving.
- **This has not been confirmed on the unit.** If the result differs from the analysis, this document will be corrected. ([STATUS](STATUS.en.md) test #6)

## Note — difference from the common hardware defeat

A known mod grounds the parking-brake wire to spoof the unit into "parked". That spoofs the **parking-brake signal**, not the gear.

This project was not made to bypass the driving-video lockout and does not tamper with the speed or parking signals. However, because it replaces the stock DMB app that performed the blanking, that function is expected to go away with it (unconfirmed on the unit). **Do not watch video while driving.**
