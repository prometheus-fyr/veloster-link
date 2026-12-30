#!/usr/bin/env python3
"""mock blocks -> the unit's decoder -> the message: does each step say what it should?   test.py path/to/datcdump"""
import struct, subprocess, sys
import mockdatc as mock

BITS = dict(power=1, auto=2, ac=4, dual=8, defrost=16, air=32, fan=64, driver=128, passenger=256, outside=512)


def unpack(m):
    v, _, valid, power, auto, ac, dual, defrost, air, fan, _, dr, pa, out, lo, _ = struct.unpack("<BBH8Bhhh2B", m)
    assert v == 1
    d = dict(power=power, auto=auto, ac=ac, dual=dual, defrost=defrost, air=air, fan=fan, driver=dr / 10, passenger=pa / 10, outside=out / 10)
    d = {k: x for k, x in d.items() if valid & BITS[k]}
    return dict(d, limit=lo)


if __name__ == "__main__":
    out = subprocess.run([sys.argv[1]], input=b"".join(b for _, b, _ in mock.STEPS), capture_output=True, check=True).stdout.split()
    assert len(out) == len(mock.STEPS)
    bad = 0
    for (name, _, want), line in zip(mock.STEPS, out):
        got = unpack(bytes.fromhex(line.decode()))
        wrong = {k: got.get(k, "absent") for k, w in want.items() if (k in got if w is mock.NONE else got.get(k) != w)}
        bad += bool(wrong)
        print("FAIL" if wrong else "ok  ", name, wrong or "")
    # every Celsius step there is, both ways
    for h in range(2, 33):
        t = 16 + h / 2
        m = subprocess.run([sys.argv[1]], input=mock.block(driver=t), capture_output=True, check=True).stdout.strip()
        if unpack(bytes.fromhex(m.decode()))["driver"] != t:
            bad += 1; print("FAIL temperature", t)
    # garbage must never crash or leave the ranges
    import random
    r = random.Random(1); junk = bytes(r.randrange(256) for _ in range(96 * 20000))
    for line in subprocess.run([sys.argv[1]], input=junk, capture_output=True, check=True).stdout.split():
        g = unpack(bytes.fromhex(line.decode()))
        if not (g.get("fan", 0) <= 8 and 15 <= g.get("driver", 20) <= 33 and -40 <= g.get("outside", 0) <= 60 and g.get("air", 0) <= 7):
            bad += 1; print("FAIL junk", g); break
    print("all ok" if not bad else f"{bad} wrong")
    sys.exit(bool(bad))
