# AGENTS.md — orientation for AI assistants (and humans)

*(한국어: [AGENTS.md](AGENTS.md))*

This repository is **interoperability reverse engineering** to run a native **CarPlay / Android Auto**
app on one specific factory LG head unit (see [`docs/HARDWARE.en.md`](docs/HARDWARE.en.md)). Read this
before proposing changes.

## Read first
1. [`docs/HARDWARE.en.md`](docs/HARDWARE.en.md) — the exact, single target unit. Nothing here is portable.
2. [`docs/ARCHITECTURE.en.md`](docs/ARCHITECTURE.en.md) — how the app coexists with the launcher, audio
   and video stack.
3. [`docs/METHODOLOGY.en.md`](docs/METHODOLOGY.en.md) — how it was done and how to extend it.
4. [`docs/STATUS.en.md`](docs/STATUS.en.md) — what is proven vs open.

## Docs convention
- **Korean is the default.** Each document's canonical file (`README.md`, `docs/*.md`, …) is Korean,
  and the English edition lives alongside it as `*.en.md`. New docs follow the same pattern.

## Layout
- `app/cpview/` — production app (the slot citizen). `tools/` — standalone test probes.
- `firmware-tools/` — `upgrade.lgu` unpack/repack tooling. `docs/` — documentation. `build.bat` — build.

## Cardinal rules
- **Safety:** every on-unit change must stay **fail-safe** — inert by default, armed only via a USB
  file, with a USB **kill-switch**, and a stock **recovery image** kept ready. Never flash a build that
  announces to the launcher on boot without the USB arm/kill check. Reflashing can **brick** the unit;
  prefer a **USB probe** over a firmware change whenever a question can be answered that way.
- **Copyright / privacy:** commit original code, documentation, and interoperability tooling — but
  **never LG's own binaries**: no firmware image (`*.lgu`), extracted firmware entries, `NK.bin`, or
  `Abraham.exe`. Never hard-code absolute local paths (use environment variables). The repack scripts,
  package format and key are included for interoperability with the owner's own device.
- **Scope:** this targets one unit; don't generalise findings (source indices, message numbers,
  decoder names) to other hardware — re-derive them. The author has not tested this beyond the target
  unit, and building, flashing and running it is entirely the runner's own responsibility.

## Build / deploy
`set EVC4=<eVC4 root>` then `build.bat` (see [`docs/BUILD.en.md`](docs/BUILD.en.md)). Probes run from a
FAT USB stick (mounts as `\MD`) via the unit's engineering file explorer and write logs to `\MD\*.txt`.
The production app installs by repacking the firmware (`firmware-tools/`), which the owner flashes.
