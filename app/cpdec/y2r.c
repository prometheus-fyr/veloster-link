/* y2r.c - one 16x16 block of the decoded picture to RGB565. Takes the place of third_party's yuv565.c (same functions, same
 * result): two pixels at a time, 16 bits each, and the clip tables only where a colour leaves 0..255. On the unit the loop is
 * y2r_mips.S, on a PC the C below.
 * Full range YCbCr with the BT.601 matrix, that is what a CarPlay dongle sends. */
#include "yuv565.h"
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32;

static struct y2r_tab {                         /* y2r_mips.S knows this layout */
    struct { int r, g; } cv[256];               /* what chroma adds to red and green / blue and green, times 0x10001 */
    struct { int b, g; } cu[256];
    u16 r5[768], g6[768], b5[768];              /* value + 256 -> clipped and moved to its place in RGB 5:6:5 */
} t;
struct y2r_job { const u8 *y, *u, *v; u8 *d; int st, cst, ds; const struct y2r_tab *tab; };

static int cl(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

void y2r_init(void)
{
    int i;
    for (i = 0; i < 768; i++) {
        int v = cl(i - 256);
        t.r5[i] = (u16)((v >> 3) << 11); t.g6[i] = (u16)((v >> 2) << 5); t.b5[i] = (u16)(v >> 3);
    }
    for (i = 0; i < 256; i++) {
        int c = i - 128;
        t.cv[i].r = ((91881 * c + 32768) >> 16) * 0x10001; t.cv[i].g = ((-46802 * c + 32768) >> 16) * 0x10001;
        t.cu[i].b = ((116130 * c + 32768) >> 16) * 0x10001; t.cu[i].g = ((-22554 * c) >> 16) * 0x10001;
    }
}

#ifdef __mips__
void y2r_mips(const struct y2r_job *);
#define RUN y2r_mips
#else
/* a sum below 0 or above 255 shows in the upper byte of its half (a borrow does as well) */
static u32 pair(u32 y, int r, int g, int b)
{
    u32 R, G, B, a, c;
    y = (y | y << 8) & 0x00ff00ff; R = y + r; G = y + g; B = y + b;
    if (!((R | G | B) & 0xff00ff00)) return (R & 0x00f800f8) << 8 | (G & 0x00fc00fc) << 3 | (B >> 3 & 0x001f001f);
    a = (y & 255) + 256; c = (y >> 16) + 256; r = (short)r; g = (short)g; b = (short)b;
    return (u32)(t.r5[a + r] | t.g6[a + g] | t.b5[a + b]) | (u32)(t.r5[c + r] | t.g6[c + g] | t.b5[c + b]) << 16;
}
static void y2r_c(const struct y2r_job *k)
{
    int i, j;
    for (j = 0; j < 8; j++) {
        const u16 *a = (const u16 *)(k->y + 2 * j * k->st), *c = (const u16 *)(k->y + (2 * j + 1) * k->st);
        const u8 *u = k->u + j * k->cst, *v = k->v + j * k->cst;
        u32 *o = (u32 *)(k->d + 2 * j * k->ds), *q = (u32 *)(k->d + (2 * j + 1) * k->ds);
        for (i = 0; i < 8; i++) {
            int r = t.cv[v[i]].r, g = t.cv[v[i]].g + t.cu[u[i]].g, b = t.cu[u[i]].b;
            o[i] = pair(a[i], r, g, b); q[i] = pair(c[i], r, g, b);
        }
    }
}
#define RUN y2r_c
#endif

void y2r_block(const H264Pic *p, int bx, int by, void *dst, int ds)
{
    struct y2r_job k;
    k.st = p->stride; k.cst = p->cstride; k.ds = ds; k.tab = &t;
    k.y = p->y + by * 16 * k.st + bx * 16; k.u = p->u + by * 8 * k.cst + bx * 8; k.v = p->v + by * 8 * k.cst + bx * 8;
    k.d = (u8 *)dst + by * 16 * ds + bx * 32;
    RUN(&k);
}
