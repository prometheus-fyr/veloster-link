# Slot takeover (recorded here because it can't live in source)

*(한국어: [SLOT-TAKEOVER.md](SLOT-TAKEOVER.md))*

The app becoming a first‑class citizen of the unit is **not** something the app's own source code can
express on its own — it is a property of **how the firmware package is assembled** and **how the
launcher enumerates its source slots**. This file records the method conceptually.

## The idea
The unit ships a fixed set of **source applications** (radio, media, the mobile‑TV / DMB source, the
phone app, navigation, …). The launcher starts and manages exactly those. Rather than invent a new
source, the app **takes over an existing factory slot that is unused on this car** — the **DMB /
mobile‑TV source**.

### Why the DMB slot (this is region‑dependent)
The author does not use DMB, and Korea is winding its terrestrial DMB service down toward an expected
shutdown, so on this car the DMB source is effectively an **empty slot** — hence the choice. But
**which slot is "unused" depends on region, market and trim.** Where DMB is still in use, do **not**
touch it; take over a different source that market does not use instead (for example a satellite‑radio
slot with no service/hardware in that region). Which slot is empty must be **re‑derived on that
unit** — source indices and slot names differ per firmware.

Taking that slot means the app inherits the slot's entire wiring for free: the launcher already knows
how to start it, fold it into the audio/GUI ordering, show/hide it, and yield it to the reverse
camera. The app simply behaves as that slot's application (see [ARCHITECTURE](ARCHITECTURE.en.md) §1):
register the right window class, announce READY, obey SHOW/HIDE, etc. The former "DMB" entry in the
source list becomes the CarPlay/AA viewer.

## Why it isn't in this repo as a build step
Installing the app as that slot requires repackaging the unit's firmware image so the slot's
application binary is the app. The **image format, its encryption, integrity fields, and the
engineering‑menu entry used to deploy/validate test builds** are all specific to the unit's
protected firmware.

**Those details are intentionally omitted from this public repository.** This repo redistributes no
LG firmware, no extracted binaries, and nothing required to defeat the unit's protections.
Installation is performed by the device **owner**, on their **own** unit, using tooling kept outside
this repo.

## Recovery‑first design (why this is survivable)
Because a bad slot app can crash‑loop the unit before any recovery path is reachable, the citizen app
is **fail‑safe by construction** (see `app/cpview/cpview.c`):

- It boots **inert**: only a hidden keep‑alive window, sending nothing — it cannot crash the boot.
- It then reads the USB stick (`\MD`) and decides, **kill‑switch first**:
  - a **kill file** present → stay inert forever (behave like stock);
  - an **arm file** present (and no kill file) → announce and take the slot;
  - neither within a timeout → stay inert.
- So a bad experiment is stopped by dropping the kill file on the USB and rebooting — no reflash
  needed — and a missing/late USB simply yields "no takeover", never a crash loop.

This keeps slot experiments recoverable without touching the launcher binary. Even so, reflashing can
brick the unit, and building, modifying, flashing and running this is **entirely the runner's own
responsibility**; the author has not validated it beyond the target unit.
