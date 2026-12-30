#!/usr/bin/env python3
"""Made-up climate data in the unit's own format, for tests without the car.

  mockdatc.py out.datc        a drive: one 96-byte DatcRcvSharedMemory block per step
  mockdatc.py --show          the same as text

The encoder is written from the field table in docs/CLIMATE-BRIDGE.md, separately from the decoder in cpdatc.c, so that
the two check each other. It only shows that our code agrees with our reading of venus, not that the car agrees.
"""
import sys

VENT, BILEVEL, FLOOR, MIX, DEFROST, AUTO_DEFOG = 1, 2, 3, 4, 5, 6
BLOCK, SLOT = 96, 12
NONE = object()


def block(driver=22.0, passenger=None, fan=3, mode=VENT, auto=True, ac=True, dual=False, defrost=False, outside=5.0,
          on=True, ignition=True, state=None, missing=()):
    """temperatures in C; 17 = LOW, 32 = HIGH. missing: frames (1-8) the car has not sent"""
    if passenger is None:
        passenger = driver
    half = lambda t: round((t - 16) * 2)
    fahrenheit = lambda t: 2 if t <= 17 else 0x1E if t >= 32 else min(0x1D, max(3, round(t * 1.8 + 32) - 60))
    d = {n: [0] * 8 for n in range(1, 9)}
    d[2][0], d[2][2], d[2][4], d[2][6] = half(driver), fahrenheit(driver), half(passenger), fahrenheit(passenger)
    p = d[3]
    p[0] = mode                                             # high nibble: unit, 0 = C
    p[1] = int(auto)
    p[2] = int(ac)
    p[3] = ((state if state is not None else 1 if on else 2) << 4) | int(dual)
    p[4] = int(defrost) << 4
    p[7] = fan + 1
    d[5][0] = (3 if ignition else 0) << 4
    d[7][0] = round((outside + 41) * 2)
    d[7][2] = round(outside * 1.8 + 32) + 42
    out = bytearray(BLOCK)
    for n, data in d.items():
        if n in missing:
            continue
        s = (n - 1) * SLOT
        out[s:s + 3] = (0x84A0 + n).to_bytes(2, "little") + b"\x08"
        out[s + 3:s + 11] = bytes(data)
    return bytes(out)


def want(**k):
    """what the decoder must find, in the names CarPlay's side uses; NONE = must not be there"""
    return k


COLD = dict(driver=24.0, outside=-3.5)
STEPS = [
    ("nothing received yet", bytes(BLOCK), want(power=NONE, driver=NONE, outside=NONE, fan=NONE)),
    ("ignition off", block(ignition=False), want(power=NONE, driver=NONE, outside=5.0)),
    ("start, automatic", block(fan=5, mode=FLOOR, **COLD), want(power=1, auto=1, ac=1, fan=5, air=2, driver=24.0, passenger=24.0, outside=-3.5, dual=0)),
    ("warmer by hand", block(driver=24.5, fan=5, mode=FLOOR, outside=-3.5), want(driver=24.5)),
    ("fan by hand ends auto", block(driver=24.5, fan=8, mode=FLOOR, auto=False, outside=-3.5), want(auto=0, fan=8)),
    ("A/C off, face and floor", block(driver=24.5, fan=2, mode=BILEVEL, auto=False, ac=False, outside=-3.0), want(ac=0, air=3, fan=2, outside=-3.0)),
    ("windshield", block(driver=24.5, fan=7, mode=DEFROST, auto=False, defrost=True, outside=-3.0), want(air=4, defrost=1)),
    ("floor and windshield", block(driver=24.5, fan=4, mode=MIX, auto=False, outside=-3.0), want(air=6, defrost=0)),
    ("two zones", block(driver=21.0, passenger=25.5, fan=3, dual=True), want(dual=1, driver=21.0, passenger=25.5)),
    ("coldest", block(driver=17.0, fan=8), want(driver=17.0, limit=1)),
    ("hottest", block(driver=32.0, fan=8), want(driver=32.0, limit=2)),
    ("summer", block(driver=19.5, fan=6, outside=36.5), want(outside=36.5, driver=19.5)),
    ("switched off", block(on=False, mode=VENT), want(power=0, fan=0, ac=0, auto=0, driver=22.0)),
    ("self test", block(state=3), want(power=NONE, driver=NONE, fan=NONE)),
    ("no temperature frame", block(missing=(2,)), want(power=1, driver=NONE, fan=3)),
    ("fan stopped", block(fan=0, auto=False), want(power=1, fan=0)),
]

if __name__ == "__main__":
    if sys.argv[1:] == ["--show"]:
        for name, b, _ in STEPS:
            print(f"{name:26}", " | ".join(b[i:i + 11].hex(" ") for i in range(0, BLOCK, SLOT) if any(b[i:i + 12])))
    elif len(sys.argv) == 2:
        with open(sys.argv[1], "wb") as f:
            f.write(b"".join(b for _, b, _ in STEPS))
        print(f"{len(STEPS)} blocks")
    else:
        sys.exit(__doc__)
