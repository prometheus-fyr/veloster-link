# Status

Validated on the unit in [HARDWARE.en.md](HARDWARE.en.md). "Proven" = observed on the real unit.

## Proven on-unit
- **Slot takeover / screen** — take / yield (other sources + reverse camera) / retake, 800x480, no reboot/reset. Stable boot; USB kill-switch (`\MD\cpview_off.txt`).
- **#2 H.264 decode path (GREEN)** — a DShow push source connects to the **Alchemy Video Decoder +
  Renderer** via `IGraphBuilder::Render` (ReceiveConnection/Render hr=0), confirmed dongle-free with
  `cpushtest`. Media type needs no change.
- **Audio routing** — phoenix source-switch to the SoC/USB-media path (source 3) makes our waveOut
  audible; must be re-asserted each foreground entry.
- **Key map (captured via the ISV hook):** SWC track prev/next = **301 / 302** (remocon 0x6e,
  blockable); voice = **307**; call = **309**, call-end = **308**; MODE = **303** (source switch);
  panel (below-screen) track = **805a notification codes 0x14 / 0x13** (NOT blockable). Volume (SWC +
  knob) is MICOM-handled and never reaches us.

## Built (compiles+links; on-unit validation pending)
One app, `cpview`, links the whole path: `app/cplink/` (cpusb UWD transport, cplink CarlinKit
protocol CP+AA, cppush DShow push source, cpaudio waveOut, cplog). Dongle link auto-starts and
connects when a CarlinKit is plugged. `tools/cphook` = `MatMessage.dll` kronos ISV hook; `tools/
isvdeploy` one-tap install; `tools/cpushtest` dongle-free decoder check.

### Key-interception policy (implemented)
Gated on a live projection **session** (cpview signals the named event `cp_vlink`), independent of
whether cpview is on screen:
- **phone / voice keys** → always forwarded to CarPlay/AA and swallowed (LG blocked).
- **SWC track keys** → forwarded + swallowed, **unless the car Bluetooth is actively playing**
  (hyperion 0x50-0x53), in which case they pass through so BT keeps its track control.
- **panel track** (0x14/0x13) → left native (notification path, not blockable — by design).
- **MODE** → not intercepted (stays the source switch).

## Remaining — flash-only (no dongle)
Flash the final build (next version **5.2.19**), then verify: 1) stable boot / auto-arm / kill-switch;
2) slot take/yield/retake on the new build; 3) reverse-gear restore fix (only re-show if it was
foreground before reverse); 4) background audio (sound on DMB-select, persists across nav/settings,
yields to radio/USB); 5) log offload (`\Storage Card` logs → `\MD\saved_*.txt` on next USB boot);
6) **driving-video lockout** — **[resolved by RE, details: [DRIVING-LOCKOUT](DRIVING-LOCKOUT.en.md)]**
RE shows it is enforced **at the app level**: the system only *notifies* driving/parking
(`MSG_Driving`/`MSG_Parking`); the blanking is the stock DMB app (`typhon`) turning off its own DShow
video (`NxDisableVideo`). The criterion is not gear but **vehicle-speed pulse + parking-brake signal**
(phoenix has no gear input; only reverse is a dedicated line). cpview replaces that app, so
the lockout is expected to go away with it (not a goal of this project; unconfirmed on the unit).
→ **Only an on-unit check remains**: see whether the lockout is in fact absent and document the result.
A passenger, not the driver, should do the check.

## Remaining — dongle (CarlinKit, not yet arrived)
6) #1 UWD transport (cpusb GET_VERSION ok → OPEN/BULK rc = request-block offsets, in `cplink_log`);
7) session end-to-end (plug → `cp_vlink` set, real H.264 on screen, waveOut audio, touch projection);
8) **swallow verification** — with a live session, LG does NOT also act on voice/call/SWC-track (★not
yet verified); 9) key-code VERIFY (309→call / 308→end / 301,302→track / 307→Siri actually act in
CarPlay); 10) BT-defer (SWC track goes to BT, not CarPlay, while BT is playing).
