#!/bin/bash
# out/h264fast.c = third_party's h264sw.c with h264_fast.h in place of two of its functions. third_party is not touched.
set -euo pipefail
cd "$(dirname "$0")"; mkdir -p out; S=../../third_party/wince-carplay-starter/decoder/h264sw.c
tr -d '\r' < $S | sed -e '/^NI void i8(u8 \*d/i #include "h264_fast.h"' -e 's/^NI void i8(u8 \*d/__attribute__((unused)) static void i8_plain(u8 *d/' \
  -e 's/^NI void plane(u8 \*d/__attribute__((unused)) static void plane_plain(u8 *d/' > out/h264fast.c
[ "$(grep -c 'h264_fast.h\|i8_plain(\|plane_plain(' out/h264fast.c)" = 3 ] || { echo "fast.sh: h264sw.c looks different than expected"; exit 1; }
