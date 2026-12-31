#!/bin/bash
# out/h264fast.c = third_party's h264sw.c with h264_fast.h in place of two of its functions, and with h264_cavlc.h. third_party is not touched.
set -euo pipefail
cd "$(dirname "$0")"; mkdir -p out; S=../../third_party/wince-carplay-starter/decoder/h264sw.c
tr -d '\r' < $S | sed -e '/^NI void i8(u8 \*d/i #include "h264_fast.h"' -e 's/^NI void i8(u8 \*d/__attribute__((unused)) static void i8_plain(u8 *d/' \
  -e 's/^NI void plane(u8 \*d/__attribute__((unused)) static void plane_plain(u8 *d/' \
  -e 's/^    u32 tick, mended; int single;$/    u32 tick, mended; int single; int vbad; u8 nc[ST \/ 16 + 1][24] __attribute__((aligned(4)));     \/* h264_cavlc.h: something was wrong; number of coefficients of each 4x4 block, latest macroblock of each column *\//' \
  -e 's/^NI int pps(H264 \*d) {$/static void vtables(void);\n&/' -e 's/if (!d->cabac) return -13;/if (!d->cabac) vtables();/' \
  -e 's/if (hb(d)) return -14; d->cqo\[1\] = hse(d); }/if (hb(d)) return -14; d->cqo[1] = hse(d); } if (!d->cabac \&\& d->t8on) return -13;/' \
  -e '/^NI int slice(H264 \*d, int type, int ref) {$/i #include "h264_cavlc.h"' \
  -e 's/if (d->isP) idc = hue(d); if ((u32)idc > 2)/if (d->isP \&\& d->cabac) idc = hue(d); if ((u32)idc > 2)/' \
  -e 's/if ((r = blocks(d, first)) < 0) return r;/if ((r = d->cabac ? blocks(d, first) : vblocks(d, first)) < 0) return r;/' > out/h264fast.c
[ "$(grep -c 'h264_fast.h"\|i8_plain(\|plane_plain(\|u8 nc\[ST\|^static void vtables(void);\|if (!d->cabac) vtables();\|&& d->t8on) return -13;\|^#include "h264_cavlc.h"\|d->isP && d->cabac\|: vblocks(d, first)' out/h264fast.c)" = 10 ] || { echo "fast.sh: h264sw.c looks different than expected"; exit 1; }
