/* PC test: y2r.c against third_party's yuv565.c, every y with every pair of chroma values; rects.h against random changes. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define y2r_init old_init
#define y2r_block old_block
#define cl old_cl
#define r5 old_r5
#define g6 old_g6
#define b5 old_b5
#include "yuv565.c"
#undef y2r_init
#undef y2r_block
#undef cl
#undef r5
#undef g6
#undef b5
#define u8 u8_
#define u16 u16_
#define u32 u32_
#include "y2r.c"
#include "rects.h"
int main(void)
{
    static unsigned char Y[256] __attribute__((aligned(4))), U[64], V[64]; static unsigned a[128], b[128]; H264Pic p; int u, v, i, k, bad = 0, over = 0, most = 0;
    memset(&p, 0, sizeof(p)); p.y = Y; p.u = U; p.v = V; p.stride = 16; p.cstride = 8; p.w = p.h = 16;
    for (i = 0; i < 256; i++) Y[i] = (unsigned char)i;
    old_init(); y2r_init();
    for (u = 0; u < 256; u++) for (v = 0; v < 256; v++) {
        for (k = 0; k < 2; k++) {                               /* flat chroma, then mixed */
            for (i = 0; i < 64; i++) { U[i] = (unsigned char)(k ? rand() : u); V[i] = (unsigned char)(k ? rand() : v); }
            old_block(&p, 0, 0, a, 32); y2r_block(&p, 0, 0, b, 32); bad += memcmp(a, b, 512) != 0;
        }
    }
    printf("colours: %s\n", bad ? "DIFFERENT" : "identical");
    for (k = 0; k < 20000; k++) {
        static unsigned char m[30][50], c[30][50]; int r[4 * RMAX + 1], n = 0, x, y, per = 1 + rand() % 100, holes = 0, blobs = rand() % 6;
        memset(m, 0, sizeof(m)); memset(c, 0, sizeof(c));
        if (blobs) while (blobs--) { int X = rand() % 50, Yy = rand() % 30, W = 1 + rand() % 20, H = 1 + rand() % 12; for (y = Yy; y < Yy + H && y < 30; y++) for (x = X; x < X + W && x < 50; x++) m[y][x] = 1; }
        else for (y = 0; y < 30; y++) for (x = 0; x < 50; x++) m[y][x] = rand() % 100 < per;
        for (y = 0; y < 30; y++) { int f = -1, t = 0; for (x = 0; x < 50; x++) if (m[y][x]) { if (f >= 0 && x - t > RWASTE) { n = rects_add(r, n, f, t, y); f = -1; } if (f < 0) f = x; t = x + 1; } if (f >= 0) n = rects_add(r, n, f, t, y); }
        if (n > RMAX) over++; if (n > most) most = n;
        for (i = 0; i < n; i++) { int *q = r + 4 * i; if (q[0] < 0 || q[1] < 0 || q[2] > 50 || q[3] > 30 || q[0] >= q[2] || q[1] >= q[3]) over++; else for (y = q[1]; y < q[3]; y++) for (x = q[0]; x < q[2]; x++) c[y][x] = 1; }
        for (y = 0; y < 30; y++) for (x = 0; x < 50; x++) holes += m[y][x] && !c[y][x];
        bad += holes != 0;
    }
    printf("rectangles: %s, at most %d\n", bad || over ? "WRONG" : "cover every change", most);
    return bad || over;
}
