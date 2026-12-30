#!/usr/bin/env python3
"""make_demo.py [OUTDIR] - clips that look like a phone's screen in a car, to judge by eye how smooth and how sharp a size and a
rate are: a list that scrolls, then a map that glides along. For itetest. Needs ffmpeg with libx264, Pillow and a font with Korean
letters (Windows: Malgun Gothic; elsewhere set DEMO_FONT).

  e1_30_800.h264  800x480, 30 a second    e2_60_800.h264  800x480, 60 a second
Both scenes move evenly and slowly enough to be followed: the list 150 pixels a second down and up again (6 s), the map 60 pixels a
second with a slight turn (4 s). The encoder is kept simple, like the one in a phone."""
import math
import os
import random
import subprocess
import sys

from PIL import Image, ImageDraw, ImageFont

OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "out")
FONT = os.environ.get("DEMO_FONT", os.path.join(os.environ.get("WINDIR", ""), "Fonts", "malgun.ttf"))
LIST, MAP = 6, 4                               # seconds of each scene
SECONDS = LIST + MAP
CLIPS = [("e1_30_800", 800, 480, 30, 4000), ("e2_60_800", 800, 480, 60, 4000)]     # name, size, rate, most kbit a second
SONGS = ["봄날의 산책", "밤바다 드라이브", "출근길 라디오", "비 오는 고속도로", "First Light", "주말의 끝에서", "Blue Highway", "느린 오후",
         "창밖의 도시", "Night Signal", "여름의 시작", "작은 휴게소", "Long Way Home", "새벽 네 시", "바람의 온도", "Last Exit"]
ROADS = ["중앙로", "강변북로", "시청 앞", "과학관", "호수공원", "버스터미널", "도서관", "남문사거리", "체육공원", "중앙시장", "기차역", "북부순환로"]


def font(px):
    return ImageFont.truetype(FONT, max(6, round(px)))


def rows(k, w):
    h = round(64 * k)
    im = Image.new("RGB", (w, h * len(SONGS)), (18, 18, 22))
    d = ImageDraw.Draw(im)
    for i, name in enumerate(SONGS):
        y = i * h
        c = [(212, 84, 74), (74, 140, 212), (92, 176, 110), (214, 160, 62)][i % 4]
        d.rounded_rectangle((16 * k, y + 8 * k, 64 * k, y + 56 * k), 8 * k, fill=c)
        d.text((80 * k, y + 9 * k), name, font=font(22 * k), fill=(245, 245, 245))
        d.text((80 * k, y + 37 * k), "노래 %d   3:%02d" % (i + 1, 10 + i * 3), font=font(14 * k), fill=(160, 160, 168))
        d.line((80 * k, y + h - 1, w - 16 * k, y + h - 1), fill=(52, 52, 58))
    return im


def ground(k):
    n = round(1500 * k)
    im = Image.new("RGB", (n, n), (232, 228, 218))
    d = ImageDraw.Draw(im)
    rnd = random.Random(7)
    for _ in range(90):
        x, y, a, b = rnd.random() * n, rnd.random() * n, rnd.uniform(40, 130) * k, rnd.uniform(40, 130) * k
        d.rectangle((x, y, x + a, y + b), fill=rnd.choice([(214, 226, 200), (222, 218, 208), (224, 216, 204), (190, 214, 232)]))
    for i in range(9):
        p = (i + .5) * n / 9
        q = p + rnd.uniform(-60, 60) * k
        for wd, col in ((18, (196, 188, 172)), (14, (255, 255, 255))):
            d.line((p, 0, q, n), fill=col, width=round(wd * k))
            d.line((0, q, n, p), fill=col, width=round(wd * k))
    route = [(n * .5, n), (n * .5, n * .62), (n * .61, n * .5), (n * .61, n * .28), (n * .4, n * .1)]
    d.line(route, fill=(38, 118, 236), width=round(16 * k), joint="curve")
    for i in range(60):
        d.text((rnd.random() * n, rnd.random() * n), ROADS[i % len(ROADS)], font=font(17 * k), fill=(70, 70, 78), stroke_width=max(1, round(2 * k)), stroke_fill=(250, 250, 246))
    return im


def frames(w, h, fps):
    k = w / 800
    bar = round(74 * k)                         # apps at the side
    side = Image.new("RGB", (bar, h), (8, 8, 10))
    d = ImageDraw.Draw(side)
    d.text((14 * k, 8 * k), "9:41", font=font(20 * k), fill="white")
    for i, c in enumerate([(66, 184, 92), (52, 120, 246), (236, 76, 92), (240, 160, 48)]):
        d.rounded_rectangle((13 * k, (60 + i * 78) * k, 61 * k, (108 + i * 78) * k), 11 * k, fill=c)
    lst, gnd = rows(k, w - bar), ground(k)
    head = Image.new("RGB", (w - bar, round(46 * k)), (30, 30, 36))
    ImageDraw.Draw(head).text((16 * k, 8 * k), "재생 목록", font=font(22 * k), fill="white")
    card = Image.new("RGB", (round(250 * k), round(92 * k)), (28, 92, 60))
    d = ImageDraw.Draw(card)
    d.text((14 * k, 6 * k), "350 m", font=font(32 * k), fill="white")
    d.text((14 * k, 52 * k), "남문사거리에서 우회전", font=font(18 * k), fill="white")
    n = SECONDS * fps
    for i in range(n):
        t = i / fps
        im = Image.new("RGB", (w, h))
        im.paste(side, (0, 0))
        if t < LIST:
            y = round(150 * k * (t if t < LIST / 2 else LIST - t))
            im.paste(lst.crop((0, y, w - bar, y + h - head.height)), (bar, head.height))
            im.paste(head, (bar, 0))
        else:
            t -= LIST
            a = math.radians(1.5 * t)
            cx, cy = gnd.width * .5, gnd.height * .8 - 60 * k * t
            ca, sa = math.cos(a), math.sin(a)
            vw = w - bar
            m = (ca, -sa, cx - ca * vw / 2 + sa * h * .7, sa, ca, cy - sa * vw / 2 - ca * h * .7)
            im.paste(gnd.transform((vw, h), Image.AFFINE, m, Image.BICUBIC), (bar, 0))
            d = ImageDraw.Draw(im)
            x, y = bar + vw / 2, h * .7
            d.polygon([(x, y - 18 * k), (x + 13 * k, y + 14 * k), (x, y + 6 * k), (x - 13 * k, y + 14 * k)], fill=(20, 90, 230), outline="white")
            im.paste(card, (round(bar + 12 * k), round(12 * k)))
        yield im


def main():
    os.makedirs(OUT, exist_ok=True)
    for name, w, h, fps, kbit in CLIPS:
        p = os.path.join(OUT, name + ".h264")
        x = subprocess.Popen(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", "%dx%d" % (w, h), "-r", str(fps), "-i", "-",
                              "-vf", "scale=out_color_matrix=bt601:out_range=pc", "-pix_fmt", "yuv420p", "-c:v", "libx264", "-profile:v", "high", "-level", "3.1", "-crf", "23",
                              "-maxrate", "%dk" % kbit, "-bufsize", "%dk" % (kbit // 2), "-x264-params",
                              "cabac=1:8x8dct=1:bframes=0:slices=1:threads=1:repeat-headers=1:weightp=0:ref=1:keyint=%d:min-keyint=%d:scenecut=0"
                              ":partitions=i8x8,i4x4:subme=2:trellis=0:me=dia" % (fps * SECONDS, fps * SECONDS), "-f", "h264", p], stdin=subprocess.PIPE)
        for i, im in enumerate(frames(w, h, fps)):
            x.stdin.write(im.tobytes())
            if i == fps * (LIST + MAP // 2):
                im.save(os.path.join(OUT, name + "_map.png"))
            if i == fps * LIST // 3:
                im.save(os.path.join(OUT, name + "_list.png"))
        x.stdin.close()
        if x.wait():
            sys.exit(name + ": ffmpeg failed")
        print("%-10s %dx%d at %d, %d bytes" % (name, w, h, fps, os.path.getsize(p)))


if __name__ == "__main__":
    main()
