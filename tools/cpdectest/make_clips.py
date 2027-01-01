#!/usr/bin/env python3
"""make_clips.py [OUTDIR] - makes the test clips for cpdectest and checks what is in them. Needs ffmpeg with libx264.

c1 to c3 show the same 800x480 pictures (60 moving, then 30 times the last one) and differ only in the H.264 tools used:
  c1_main.h264      Main, CABAC, no 8x8 transform   - the plain case
  c2_high8x8.h264   High, CABAC, 8x8 transform      - what a CarPlay dongle sends; the unit's own decoder does not take it
  c3_high4x4.h264   High, CABAC, no 8x8 transform   - the case in between
  c4_intra8x8.h264  a zoom into a fractal, 30 pictures that change everywhere: much 8x8, about the hardest thing to decode
  c5_60fps.h264     as c2, but 60 pictures a second and all of them moving; cpdectest plays it at that speed
  c6_60_720.h264    the same in 720x432 and c7_60_640.h264 in 640x384, for itetest: the chip makes them as large as the screen
  c8_60_640n.h264  drawn in 640x384 instead of scaled to it. Things move by whole pixels as in most menus, which is easier to decode
  c9_60_650.h264   as c7 in 650x384, a width for which the chip can keep left and right (app/cplink/cpite.c)
  b1 to b6         Baseline with CAVLC, what Android Auto phones send: b1 plain at 4 Mbit, b2 five references and all partitions, b3 four slices,
                   b4 noise at a very low quantiser (long codes, PCM), b5 the fractal, b6 deblocking with offsets and another chroma quantiser
A real capture can be added by hand as carplay.h264 (raw Annex-B). Copy the files next to cpdectest.exe."""
import collections
import os
import re
import subprocess
import sys

OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "out")
SRC = "testsrc2=s=800x480:r=30:d=2,tpad=stop_mode=clone:stop=30"
COMMON = "bframes=0:slices=1:threads=1:repeat-headers=1:weightp=0:ref=1:keyint=30:min-keyint=30:scenecut=0"
ZOOM = "mandelbrot=s=800x480:r=30:maxiter=300"
FAST = "testsrc2=s=800x480:r=60:d=2"
CLIPS = [  # name, profile, x264 options, profile_idc, entropy_coding_mode_flag, transform_8x8_mode_flag
    ("c1_main", "main", "cabac=1", 77, 1, None),
    ("c2_high8x8", "high", "cabac=1:8x8dct=1", 100, 1, 1),
    ("c3_high4x4", "main", "cabac=1", 100, 1, None),
    ("c5_60fps", "high", "cabac=1:8x8dct=1", 100, 1, 1),
    ("c6_60_720", "high", "cabac=1:8x8dct=1", 100, 1, 1),
    ("c7_60_640", "high", "cabac=1:8x8dct=1", 100, 1, 1),
    ("c8_60_640n", "high", "cabac=1:8x8dct=1", 100, 1, 1),
    ("c9_60_650", "high", "cabac=1:8x8dct=1", 100, 1, 1),
    ("c4_intra8x8", "high", "cabac=1:8x8dct=1:analyse=i8x8,p8x8", 100, 1, 1),
    ("b1_aa", "baseline", "cabac=0:keyint=1000", 66, 0, None),
    ("b2_refs", "baseline", "cabac=0:ref=5:me=umh:subme=9:partitions=all", 66, 0, None),
    ("b3_slices", "baseline", "cabac=0:ref=2:slices=4", 66, 0, None),
    ("b4_noise", "baseline", "cabac=0:ref=2:keyint=5:qp=2", 66, 0, None),
    ("b5_zoom", "baseline", "cabac=0:ref=3:keyint=20:partitions=all:subme=9", 66, 0, None),
    ("b6_deblock", "baseline", "cabac=0:slices=3:deblock=3,-2:chroma-qp-offset=4", 66, 0, None),
]
NOISE = "testsrc2=s=320x192:r=30:d=1,noise=alls=70:allf=t"


def main_to_high(path):
    """x264 writes "Main" as soon as the 8x8 transform is off. The same stream is valid High when its SPS says so: other profile number, five more fields"""
    def sps(m):
        raw = m.group(2).replace(b"\0\0\3", b"\0\0")
        body = raw[4:].rstrip(b"\0")
        bits = "".join(format(c, "08b") for c in body).rstrip("0")[:-1]             # without the stop bit
        if bits[0] != "1":
            sys.exit("SPS number is not 0")
        bits = "1" + "010" + "1" + "1" + "0" + "0" + bits[1:] + "1"           # 4:2:0, 8 bit, 8 bit, no bypass, no scaling lists
        bits += "0" * (-len(bits) % 8)
        new = raw[:1] + bytes([100, 0]) + raw[3:4] + bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8))
        return m.group(1) + re.sub(rb"\x00\x00(?=[\x00-\x03])", b"\0\0\3", new)
    d = open(path, "rb").read()
    d = re.sub(rb"(\x00\x00\x01)(\x67.*?)(?=\x00\x00\x00\x01|\x00\x00\x01)", sps, d, flags=re.S)
    open(path, "wb").write(d)


def headers(path):
    t = subprocess.run(["ffmpeg", "-hide_banner", "-i", path, "-c", "copy", "-bsf:v", "trace_headers", "-f", "null", "-"],
                       capture_output=True, text=True, errors="replace").stderr
    r = collections.defaultdict(set)
    for name, v in re.findall(r"\b(profile_idc|entropy_coding_mode_flag|transform_8x8_mode_flag|slice_type)\b.*= (\d+)", t):
        r[name].add(int(v))
    return r


def main():
    os.makedirs(OUT, exist_ok=True)
    for name, prof, opt, idc, cabac, t8 in CLIPS:
        p = os.path.join(OUT, name + ".h264")
        src, count = {"c4_intra8x8": (ZOOM, "30"), "c5_60fps": (FAST, "120"),
                      "c6_60_720": (FAST + ",scale=720:432:flags=lanczos", "120"), "c7_60_640": (FAST + ",scale=640:384:flags=lanczos", "120"),
                      "c8_60_640n": (FAST.replace("800x480", "640x384"), "120"),
                      "c9_60_650": (FAST + ",scale=650:384:flags=lanczos", "120"),
                      "b4_noise": (NOISE, "20"), "b5_zoom": (ZOOM, "30")}.get(name, (SRC, "90"))
        kbit = {"c6_60_720": 2430, "c7_60_640": 1920, "c8_60_640n": 1920, "c9_60_650": 1950, "b1_aa": 4000}.get(name, 3000)                      # as many bits per pixel everywhere
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", src, "-frames:v", count, "-pix_fmt", "yuv420p", "-c:v", "libx264", "-profile:v", prof,
                        "-level", "3.1", "-b:v", "%dk" % kbit, "-maxrate", "%dk" % (kbit * 4 // 3), "-bufsize", "%dk" % (kbit * 2 // 3), "-x264-params", COMMON + ":" + opt, "-f", "h264", p], check=True)
        if name == "c3_high4x4":
            main_to_high(p)
        h = headers(p)
        want = {"profile_idc": {idc}, "entropy_coding_mode_flag": {cabac}, "transform_8x8_mode_flag": set() if t8 is None else {t8}}
        for k, v in want.items():
            got = h[k]
            if got != v:
                sys.exit("%s: %s is %s, wanted %s" % (name, k, sorted(got), sorted(v)))
        if h["slice_type"] & {1, 6}:
            sys.exit(name + ": has B pictures")
        n = subprocess.run(["ffprobe", "-v", "error", "-count_packets", "-show_entries", "stream=nb_read_packets", "-of", "csv=p=0", p], capture_output=True, text=True).stdout.strip()
        if n != count:
            sys.exit("%s: %s pictures instead of %s" % (name, n, count))
        print("%-12s profile %d  cabac %d  8x8 %s  %s pictures  %d bytes" % (name, idc, cabac, "yes" if t8 else "no", n, os.path.getsize(p)))


if __name__ == "__main__":
    main()
