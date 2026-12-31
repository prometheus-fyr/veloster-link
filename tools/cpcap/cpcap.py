#!/usr/bin/env python3
"""Read a raw capture of the app (cpcap_NN.bin, see app/cplink/cpcap.h).

  python cpcap.py cpcap_01.bin            what happened, line by line
  python cpcap.py cpcap_01.bin OUTDIR     also: the dongle's own log, the pictures (.h264) and the sound (.wav) of each session

The capture holds the phone's name and addresses. Do not hand it on.
"""
import os, struct, sys, wave

MAGIC, HEAD = b"CPR1", 24
KIND = ["<-", "->", "pic", "LOST", "-> FAILED"]
TYPE = {0x01: "OPEN", 0x02: "PLUGGED", 0x03: "PHASE", 0x04: "UNPLUGGED", 0x05: "TOUCH", 0x06: "VIDEO", 0x07: "AUDIO", 0x08: "COMMAND",
        0x0c: "BT PIN", 0x0d: "BT NAME", 0x0e: "WIFI NAME", 0x12: "PAIRED LIST", 0x18: "PAIRED", 0x19: "SETTINGS", 0x23: "BT CONNECTING",
        0x24: "BT CONNECTED", 0x25: "HIDE PEER", 0x26: "TO FRONT", 0x29: "POSITION", 0x2a: "MEDIA", 0x88: "LOG REQUEST", 0x99: "FILE",
        0xa3: "TOKEN", 0xaa: "HEARTBEAT", 0xcc: "VERSION", 0xff: "ACK"}
CMD = {3: "car screen", 4: "bluetooth off", 5: "siri", 7: "car mic", 12: "key picture", 16: "night", 17: "day", 18: "position on", 19: "position off",
       22: "audio by radio", 23: "audio over USB", 24: "2.4 GHz", 25: "5 GHz", 500: "video focus", 1000: "wifi on", 1001: "autoconnect on",
       1002: "connect", 1003: "scanning", 1004: "found", 1005: "not found", 1006: "failed", 1007: "bluetooth connected", 1008: "bluetooth gone",
       1009: "phone on wifi", 1010: "phone not on wifi", 1011: "pairing", 1012: "pair"}
FORMAT = {1: (44100, 2), 2: (44100, 2), 3: (8000, 1), 4: (48000, 2), 5: (16000, 1), 6: (24000, 1), 7: (16000, 2)}


def records(d):
    """(time, kind, type, length, stored bytes). After damage (power cut while writing) goes on at the next record."""
    p = d.find(MAGIC)
    while 0 <= p <= len(d) - HEAD:
        ms, kind, typ, length, kept = struct.unpack_from("<5I", d, p + 4)
        end = p + HEAD + kept
        if kind < len(KIND) and kept <= length and end <= len(d) and (end == len(d) or d[end:end + 4] == MAGIC):
            yield ms, kind, typ, length, d[p + HEAD:end]
            p = end
        else:
            n = d.find(MAGIC, p + 4)
            print("--- damaged at byte %d, %s" % (p, "going on at %d" % n if n >= 0 else "nothing after it"))
            p = n


def describe(typ, length, b):
    u = struct.unpack_from("<%dI" % (len(b) // 4), b)
    if typ == 8 and u: return "%d %s" % (u[0], CMD.get(u[0], ""))
    if typ in (2, 3, 5, 0x88): return " ".join(map(str, u))
    if typ == 7: return "format %d stream %d %s" % (u[0], u[2], "announcement %d" % b[12] if len(b) == 13 else "") if len(u) > 2 else "not stored"
    text = "".join(chr(c) if 32 <= c < 127 else "." for c in b[:600])
    return "%s | %s" % (b[:24].hex(" "), text) if b else ""


def main():
    d = open(sys.argv[1], "rb").read()
    out = sys.argv[2] if len(sys.argv) > 2 else None
    if d[:8] != b"CPCAP1\r\n": sys.exit("not a capture")
    if out: os.makedirs(out, exist_ok=True)
    session, last, video, quiet = 0, 0, None, {}
    files, sound = {}, {}
    def add(name, b):
        if out:
            if name not in files: files[name] = open(os.path.join(out, name), "wb")
            files[name].write(b)
    for ms, kind, typ, length, b in records(d):
        if ms + 5000 < last: print("======== the unit was started again")
        last = ms
        if kind == 2:
            v = struct.unpack("<5I", b)
            print("%9d pic   waited and drawn in %4d ms, decoding %3d ms, %6d bytes%s" % (ms, v[1] - v[0], v[2], v[3], " KEY" if v[4] else ""))
            continue
        if kind == 3: print("%9d LOST  %d records" % (ms, struct.unpack("<I", b)[0])); continue
        if kind == 0 and typ == 0x99: add("dongle_log_%d.bin" % ms if b[:4] == b"\x15\0\0\0" else "dongle_log_%d_more.bin" % ms, b)
        if kind == 0 and typ == 2: session += 1
        if kind == 0 and typ == 6 and len(b) == length: add("session%02d.h264" % session, b[20:])
        if kind == 0 and typ == 7 and len(b) == length and length > 16:
            f = struct.unpack_from("<I", b)[0]
            if f in FORMAT: sound.setdefault((session, f), []).append(b[12:])
        print("%9d %-5s %-13s %7d  %s" % (ms, KIND[kind], TYPE.get(typ, "0x%02X" % typ), length, "" if typ == 6 else describe(typ, length, b)))
    for f in files.values(): f.close()
    for (s, f), parts in sound.items():
        if out:
            with wave.open(os.path.join(out, "session%02d_format%d.wav" % (s, f)), "wb") as w:
                w.setnchannels(FORMAT[f][1]); w.setsampwidth(2); w.setframerate(FORMAT[f][0]); w.writeframes(b"".join(parts))


if __name__ == "__main__":
    main()
