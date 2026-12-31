# firmware-tools — LG `upgrade.lgu` unpack / repack

*(한국어: [README.md](README.md))*

Tooling to unpack the head unit's firmware package, replace the (unused) factory source-slot
application with the `cpview` binary, and repack it. This is how the app is installed; see
[`../docs/SLOT-TAKEOVER.en.md`](../docs/SLOT-TAKEOVER.en.md).

## ⚠️ Read first
- **No LG binaries are included.** The firmware image (`upgrade.lgu`) and the LG updater binary
  (`Abraham.exe`, which supplies the keystream) are **not** in this repo — supply your own, taken from
  your own unit. Only the **format, the key, and these scripts** are here, as interoperability
  information for an owner of the same unit.
- **Flashing a bad package can permanently brick the unit.** Build `cpview` in its fail-safe (USB
  kill-switch) configuration and keep a stock recovery image. This is not a prohibition — building,
  flashing and running are entirely the runner's **own responsibility**, and the author has not
  validated any of it beyond the target unit.

## Package format
- Outer layer: a 1024-byte **XOR keystream** (recovered from `Abraham.exe`) over the file body
  starting at offset `0x400`.
- Inner layer: a standard **ZIP**, entries encrypted with **ZipCrypto**.
- Integrity: **CRC32** of the body (`0x400..EOF`) stored at header `0x18`. No MD5, no RSA signature —
  so a correctly recomputed CRC32 is accepted.
- Version string (UTF-16LE) at header `0x260`.

## Files
| File | What it does |
|------|--------------|
| `lgu_repack.py` | Core library: keystream load, XOR, ZipCrypto, ZIP access, central-directory mapping, `repack()`. |
| `unpack.py` | Extract every entry of an `.lgu` to a folder. |
| `build_nomap.py` | Project repack driver: rebuilds the package with the DMB-slot app replaced by `cpview`, drops the bulky map data, bumps the version, recomputes CRC32. |

## Paths are configured by environment variables (no hard-coded local paths)
| Variable | Meaning | Default |
|----------|---------|---------|
| `LGU_ABRAHAM` | path to `Abraham.exe` (keystream source) | `Abraham.exe` |
| `LGU_IN` | input `upgrade.lgu` | `upgrade.lgu` |
| `LGU_OUT` | output package | `upgrade_cpview.lgu` |
| `LGU_KEEP_MAP` | `1` keeps the map data in (about 3.7 GB) | dropped |
| `LGU_OUT_RECOVER` | output when `CPVIEW_RECOVER=1` (stock-DMB recovery image) | `upgrade_recover.lgu` |
| `LGU_VERSION` | package version; must be higher than the installed one | `5.2.21`, recovery `5.2.22` |
| `LGU_EXTRACTED` | folder of extracted firmware assets the driver reuses | `../firmware-extracted` |
| `CPVIEW_TYPHON` | the built `cpview_typhon.exe` to install | `../app/cpview/out/cpview_typhon.exe` |

## Usage
```sh
# 1) unpack (inspect the stock package)
LGU_ABRAHAM=/path/Abraham.exe python unpack.py /path/upgrade.lgu ./firmware-extracted

# 2) build cpview first (see ../build.bat), then repack
LGU_ABRAHAM=/path/Abraham.exe LGU_IN=/path/upgrade.lgu python build_nomap.py          # dry run (verify)
LGU_ABRAHAM=/path/Abraham.exe LGU_IN=/path/upgrade.lgu python build_nomap.py --write  # produce LGU_OUT

# recovery image (keeps the stock DMB app, just bumps version)
CPVIEW_RECOVER=1 LGU_ABRAHAM=/path/Abraham.exe LGU_IN=/path/upgrade.lgu python build_nomap.py --write
```
Run the Python with `-I` when pointing it at untrusted extracted firmware, to avoid importing stray
modules from that tree.
