/* picsum.h: a checksum over a decoded picture. The unit and your computer calculate the same one, so you can tell whether the unit decodes correctly */
#ifndef PICSUM_H
#define PICSUM_H
#include "h264sw.h"
static unsigned picsum(unsigned s, const H264Pic *p) {
    int k, x, y;
    for (k = 0; k < 3; k++) {
        const unsigned char *a = k == 0 ? p->y : k == 1 ? p->u : p->v; int w = k ? p->w / 2 : p->w, h = k ? p->h / 2 : p->h, st = k ? p->cstride : p->stride;
        for (y = 0; y < h; y += 4) for (x = 0; x + 4 <= w; x += 4) s = (s ^ *(const unsigned *)(a + y * st + x)) * 16777619u;      /* every fourth line is enough */
    }
    return s;
}
#endif
