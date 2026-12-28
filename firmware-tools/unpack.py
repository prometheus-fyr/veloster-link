# -*- coding: utf-8 -*-
"""Unpack a Veloster LG `upgrade.lgu` firmware package into a folder.

The .lgu is an outer XOR-1024 keystream over a standard ZIP whose entries use inner
ZipCrypto. This script decrypts both layers and writes every entry to <outdir>.

Usage:
    set LGU_ABRAHAM=<path to Abraham.exe>      (Windows)
    export LGU_ABRAHAM=<path to Abraham.exe>   (POSIX)
    python unpack.py <upgrade.lgu> <outdir>

NEITHER the firmware image (`upgrade.lgu`) NOR the LG updater binary (`Abraham.exe`,
the source of the keystream) is included in this repository. Supply your own copies
from your own unit. See ../firmware-tools/README.md.
"""
import sys, os
import lgu_repack as R


def main(lgu, outdir):
    z = R.open_zip(lgu)
    names = z.namelist()
    print("%d entries in %s" % (len(names), lgu))
    for n in names:
        if n.endswith("/"):
            continue
        dst = os.path.join(outdir, n.replace("/", os.sep))
        d = os.path.dirname(dst)
        if d:
            os.makedirs(d, exist_ok=True)
        with z.open(n) as f, open(dst, "wb") as o:
            o.write(f.read())
        print("  %s" % n)
    print("done ->", outdir)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("usage: python unpack.py <upgrade.lgu> <outdir>   (set LGU_ABRAHAM first)")
    main(sys.argv[1], sys.argv[2])
