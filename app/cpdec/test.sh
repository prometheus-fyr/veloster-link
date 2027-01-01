#!/bin/bash
# Decoder against ffmpeg, bit for bit, on the clips of tools/cpdectest/make_clips.py (run that first).
# FFMPEG=ffmpeg.exe uses the Windows one from WSL.
set -euo pipefail
cd "$(dirname "$0")"; D=../../third_party/wince-carplay-starter/decoder; F=${FFMPEG:-ffmpeg}; C=../../tools/cpdectest/out; bad=0
mkdir -p out; ./fast.sh; cc -O2 -w -fno-strict-aliasing -I$D -I. -o out/host $D/host.c out/h264fast.c
cc -O2 -w -fno-strict-aliasing -I$D -o out/unit unit_test.c && out/unit || bad=1
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT                    # the pictures are big: not on a slow (Windows) drive
one() {
  t=$(out/host $C/$1.h264 "$W/$1.yuv")
  if "$F" -v error -i $C/$1.h264 -fps_mode passthrough -f rawvideo -pix_fmt yuv420p - </dev/null | cmp -s - "$W/$1.yuv"; then w="identical to ffmpeg"; else w=DIFFERENT; touch "$W/bad"; fi
  echo "$1: $w ($t)"; echo "${t##*0x}" > $C/$1.sum          # cpdectest compares the unit's result with this
}
for f in c1_main c2_high8x8 c3_high4x4 c4_intra8x8 c5_60fps c6_60_720 c7_60_640 b1_aa b2_refs b3_slices b4_noise b5_zoom b6_deblock $([ -f $C/carplay.h264 ] && echo carplay); do one $f & done; wait
[ ! -e "$W/bad" ] || bad=1
exit $bad
