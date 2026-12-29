#!/bin/bash
# Decoder against ffmpeg, bit for bit, on the clips of tools/cpdectest/make_clips.py (run that first).
# FFMPEG=ffmpeg.exe uses the Windows one from WSL.
set -euo pipefail
cd "$(dirname "$0")"; D=../../third_party/wince-carplay-starter/decoder; F=${FFMPEG:-ffmpeg}; C=../../tools/cpdectest/out; bad=0
mkdir -p out; cc -O2 -w -fno-strict-aliasing -I$D -o out/host $D/host.c $D/h264sw.c
for f in c1_main c2_high8x8 c3_high4x4 $([ -f $C/carplay.h264 ] && echo carplay); do
  t=$(out/host $C/$f.h264 out/t.yuv)
  if "$F" -v error -i $C/$f.h264 -fps_mode passthrough -f rawvideo -pix_fmt yuv420p - </dev/null | cmp -s - out/t.yuv; then w="identical to ffmpeg"; else w=DIFFERENT; bad=1; fi
  echo "$f: $w ($t)"; echo "${t##*0x}" > $C/$f.sum          # cpdectest compares the unit's result with this
done
rm -f out/t.yuv; exit $bad
