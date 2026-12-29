/* Small H.264 decoder, see h264sw.h. Plain C, no library calls except memcpy and memset.
 * Tuned for an Alchemy Au1300 (Au1 core at 792 MHz): 16 KB caches with 32 byte lines, about 85 clocks for every line that has to come
 * from memory, writes that miss go straight to memory. So: touch as few lines as possible, never read back what was just written, never
 * copy what is already there. */
#include "h264sw.h"
#include "h264_tables.h"
typedef unsigned char u8; typedef signed char s8; typedef unsigned short u16; typedef short s16; typedef unsigned int u32; typedef int s32;
#ifndef H264_COPY
void *memcpy(void *, const void *, __SIZE_TYPE__); void *memset(void *, int, __SIZE_TYPE__);
#endif
#define IL static inline __attribute__((always_inline))
#define NI static __attribute__((noinline))
#ifdef __clang__
#define UNROLL _Pragma("clang loop unroll(full)")            /* write this loop out: worth the space, measured one by one */
#else
#define UNROLL
#endif
#define ST 800                                              /* bytes from line to line, fixed: that lets the processor reach the lines above and below without extra arithmetic */
#define CST 416
#define NBUF 8                                              /* 4 references, the new picture, the last one, two on their way to the screen */
enum { T_SKIP, T_P16, T_P168, T_P816, T_P88, T_I4, T_I8, T_I16, T_PCM };
#define INTRA(t) ((t) >= T_I4)
/* what later blocks and the edge filter need to know about a macroblock: one cache line */
typedef struct {
    u8 type, slice, one, t8;                                /* one = all sixteen vectors are mv0 (never for intra) */
    u16 nz; u8 nzc, dc;                                     /* blocks with coefficients: luma (raster), chroma AC (cb low, cr high), DC (1 luma, 2 cb, 4 cr) */
    u8 cbp, cpm, qp, fmode;                                 /* fmode: edge filter 0 = everywhere, 1 = off, 2 = not across slices */
    u8 mvd, sub : 1, im : 7; u16 nco;                                    /* mvd: the vector differences in MBX are not all zero; sub: has vectors for pieces smaller than 8x8; im: intra type from the bit stream; nco: number of coefficients */
    s8 refi[4], refb[4];                                    /* per 8x8 block: reference index (-1 intra), and which buffer that is */
    u32 mv0; u32 dcz;                                       /* dcz: blocks (coding order) that have nothing but their first coefficient */
} MB;
/* the rest, only touched when needed */
typedef struct {
    u32 mv[16];                                             /* per 4x4 block, low half = x, high half = y, quarter pixels; only valid when !one */
    u8 mvdr[4][2], mvdb[4][2];                              /* vector differences: right column, bottom row */
    s8 md[16];                                              /* intra 4x4 modes, raster */
} MBX;
typedef struct { u8 a, b, on; const u8 *tc; } THR;           /* edge filter for a quantiser: thresholds - 1; on = 0: nothing to do */
typedef struct { u32 bv[4], bh[4]; u16 k; u8 x, row, qp, ql, qt, r; } FIL;     /* a macroblock with work for the edge filter: strengths of its vertical and horizontal edges, number, column, row, quantiser of itself, the left and the upper one */
/* id: four numbers per macroblock (y, cb, cr, unused). Same number = same pixels, in whichever buffer */
typedef struct { u8 *mem; u32 *id; H264Pic p; int fnum, picnum, lidx; u32 used; u8 ref, lng, busy, err; } Buf;     /* ref: 1 = used for reference */
/* the arithmetic decoder, and what is the same for all coefficient blocks of a kind. h264_mips.S knows both layouts */
typedef struct { u32 range, val; int bits; const u8 *p, *end; u32 *out; const void *ct; } CB;                     /* out: list of coefficients: place in the macroblock (0 to 383) | value << 16 */
typedef struct { u16 *sg; __PTRDIFF_TYPE__ la; u16 *ab; const u32 *tab; __PTRDIFF_TYPE__ end; int max2; } RC;     /* tab: factor << 16 | place, in coding order */
#define EBS 32
struct H264 {
    CB c; u16 ctx[460];
    s16 coef[16 * 16 + 2 * 64] __attribute__((aligned(32))); s16 ldc[16];
    u8 w[24 * 16] __attribute__((aligned(32)));             /* prediction waiting for its residual: 16 lines luma, 8 lines cb and cr side by side */
    MB *m; const MB *A, *B; int mx, my, k; u8 *dy, *du, *dv;
    int isP, qp, lastdqp, slice, done, nref, dbf, dba, dbb; u32 idc, rb0; int nf; FIL *f; u8 *rd[3]; int rn[3]; __PTRDIFF_TYPE__ ro;        /* rd, rn: neighbouring pieces waiting to be copied in one go, per plane: where, how many times 8 bytes. ro: distance to the original */
    u32 *co0; RC rc[6];                                     /* where the list of coefficients begins */
    int W, H, total, maxw, maxh; MB *mb; MBX *mbx; u8 *rbsp; int rbspcap;
    Buf b[NBUF]; Buf *cur, *out, *list[33];
    int have_sps, have_pps, lfn, poct, lpoc, nrefs, dpoz;
    int cabac, bfpo, nactive, t8on, dbc, rpc, qp0, cqo[2];
    int fnum, idr; THR thr[52]; int thra, thrb;             /* for the offsets thra, thrb */
    u16 dqdc[52]; u32 dq4[52][16], dq8[52][64]; u8 qpc[2][52 + 1];
    u32 mvc[5 * 8]; s8 rfc[5 * 8]; u8 mdc[5 * 8][2]; u8 tmp[32 * 24];
    u8 tyb[8 + 24], tub[8 + 8], tvb[8 + 8];                 /* the unfiltered line above an intra macroblock, with its corner */
    u8 eb[EBS * 21];                                        /* a reference piece that sticks out of the picture */
    const u8 *h; int hbit, hlen;                            /* header bit reader */
    u32 tick, mended; int single;
};
static const MB mbnone = { .refi = { -2, -2, -2, -2 }, .type = 255, .one = 1 };

/* ---------------------------------------------------------------- tables */
static const u8 LPS[256] = {128,176,208,240,128,167,197,227,128,158,187,216,123,150,178,205,116,142,169,195,111,135,160,185,105,128,152,175,100,122,144,166,95,116,137,158,90,110,130,150,85,104,123,142,81,99,117,135,77,94,111,128,73,89,105,122,69,85,100,116,66,80,95,110,62,76,90,104,59,72,86,99,56,69,81,94,53,65,77,89,51,62,73,85,48,59,69,80,46,56,66,76,43,53,63,72,41,50,59,69,39,48,56,65,37,45,54,62,35,43,51,59,33,41,48,56,32,39,46,53,30,37,43,50,29,35,41,48,27,33,39,45,26,31,37,43,24,30,35,41,23,28,33,39,22,27,32,37,21,26,30,35,20,24,29,33,19,23,27,31,18,22,26,30,17,21,25,28,16,20,23,27,15,19,22,25,14,18,21,24,14,17,20,23,13,16,19,22,12,15,18,21,12,14,17,20,11,14,16,19,11,13,15,18,10,12,15,17,10,12,14,16,9,11,13,15,9,11,12,14,8,10,12,14,8,9,11,13,7,9,11,12,7,9,10,12,7,8,10,11,6,8,9,11,6,7,9,10,6,7,8,9,2,2,2,2};
static const u8 TL[64] = {0,0,1,2,2,4,4,5,6,7,8,9,9,11,11,12,13,13,15,15,16,16,18,18,19,19,21,21,22,22,23,24,24,25,26,26,27,27,28,29,29,30,30,30,31,32,32,33,33,33,34,34,35,35,35,36,36,36,37,37,37,38,38,63};
typedef struct { u8 lps[4]; u16 nm, nl; } Row;               /* everything about one probability state: range of the unlikely value, next state either way */
static Row CT[128] __attribute__((aligned(32)));          /* index = state * 2 + likely value; contexts store index * 8 */
static const u8 zz4[16] = {0,1,4,8,5,2,3,6,9,12,13,10,7,11,14,15};
static const u8 zz8[64] = {0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63};
static const u8 sig8[63] = {0,1,2,3,4,5,5,4,4,3,3,4,4,4,5,5,4,4,4,4,3,3,6,7,7,7,8,9,10,9,8,7,7,6,11,12,13,11,6,7,8,9,14,10,9,8,6,11,12,13,11,6,9,14,10,9,11,12,13,11,14,10,12};
static const u8 last8[63] = {0,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,3,3,3,3,3,3,3,3,4,4,4,4,4,4,4,4,5,5,5,5,6,6,6,6,7,7,7,7,8,8,8};
static const u8 bx[16] = {0,1,0,1,2,3,2,3,0,1,0,1,2,3,2,3}, by[16] = {0,0,1,1,0,0,1,1,2,2,3,3,2,2,3,3};
static const u8 qpctab[52] = {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,29,30,31,32,32,33,34,34,35,35,36,36,37,37,37,38,38,38,39,39,39,39};
static const u8 alphat[52] = {0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,4,4,5,6,7,8,9,10,12,13,15,17,20,22,25,28,32,36,40,45,50,56,63,71,80,90,101,113,127,144,162,182,203,226,255,255};
static const u8 betat[52] = {0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,2,2,2,3,3,3,3,4,4,4,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13,14,14,15,15,16,16,17,17,18,18};
static const u8 tc0t[52][4] = {{0},{0},{0},{0},{0},{0},{0},{0},{0},{0},{0},{0},{0},{0},{0},{0},{0},{0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,1,1},{0,0,1,1},{0,1,1,1},{0,1,1,1},{0,1,1,1},{0,1,1,1},{0,1,1,2},{0,1,1,2},{0,1,1,2},{0,1,1,2},{0,1,2,3},{0,1,2,3},{0,2,2,3},{0,2,2,4},{0,2,3,4},{0,2,3,4},{0,3,3,5},{0,3,4,6},{0,3,4,6},{0,4,5,7},{0,4,5,8},{0,4,6,9},{0,5,7,10},{0,6,8,11},{0,6,8,13},{0,7,10,14},{0,8,11,16},{0,9,12,18},{0,10,13,20},{0,11,15,23},{0,13,17,25}};
#define CR 4352                                             /* damaged coefficients can reach +-4032 in an 8x8 block */
static u8 cliptab[CR + 256 + CR];
static u32 plain4[16], plain2[4]; static u8 off8[128];
#define CLIP (cliptab + CR)
IL int clp(int v) { return (u32)v > 255 ? (v < 0 ? 0 : 255) : v; }

/* ---------------------------------------------------------------- CABAC */
#define REFILL(v, b, p) do { if ((b) < 0) { (v) = (v) << 16 | (u32)(p)[0] << 8 | (p)[1]; (p) += 2; (b) += 16; } } while (0)
IL int cdec(CB *c, u16 *st) {                               /* returns 0 or not 0 */
    u32 s = *st, r = c->range, l, sc; const Row *t = (const Row *)((const u8 *)CT + s);
    l = t->lps[r >> 6 & 3]; r -= l; sc = r << c->bits;
    if (__builtin_expect(c->val < sc, 1)) {
        *st = t->nm;
        if (r >= 256) { c->range = r; return s & 8; }
        c->range = r << 1; c->bits--;
    } else {
        int n = __builtin_clz(l) - 23;
        c->val -= sc; c->range = l << n; c->bits -= n; *st = t->nl; s ^= 8;
    }
    REFILL(c->val, c->bits, c->p);
    return s & 8;
}
int h264_bin(CB *c, u16 *st);                             /* one decision, 0 or 1 */
int h264_resid(CB *c, const RC *k, u32 base, u16 *flag);  /* one block of coefficients: 0 = not there, 1 = only the first one, 2 = more. flag: context of its coded flag, 0 = none, it is there */
int h264_resid8(CB *c, const RC *k, u32 base);
#define cdecf h264_bin
IL int cbyp(CB *c) {
    u32 sc; c->bits--; REFILL(c->val, c->bits, c->p);
    sc = c->range << c->bits;
    if (c->val >= sc) { c->val -= sc; return 1; }
    return 0;
}
static int cterm(CB *c) {
    u32 r = c->range - 2, sc = r << c->bits;
    if (c->val >= sc) return 1;
    if (r < 256) { r <<= 1; c->bits--; REFILL(c->val, c->bits, c->p); }
    c->range = r; return 0;
}
static void cstart(CB *c, const u8 *p, const u8 *end) { c->ct = CT; c->p = p + 2; c->end = end; c->val = (u32)p[0] << 8 | p[1]; c->bits = 7; c->range = 510; }

#ifndef __mips__                                            /* MIPS has these by hand: h264_mips.S */
int h264_bin(CB *c, u16 *st) { return cdec(c, st) >> 3; }
static int levels(CB *cc, CB c, const RC *k, u32 base, const u8 *pos, int n, int eight) {
    const u8 *q = pos + n; u16 *c1 = k->ab + 1, *c2 = k->ab + 5, *lim = k->ab + 4, *max2 = (u16 *)((u8 *)k->ab + k->max2); u32 *o = c.out;
    do {
        int a = 1; u32 t = k->tab[*--q - 1];
        if (!cdec(&c, c1)) { if (c1 != lim) c1++; }
        else {
            a = 2; while (a < 15 && cdec(&c, c2)) a++;
            if (a == 15) { int j = 0, v = 1; while (cbyp(&c) && j < 20) j++; while (j--) v += v + cbyp(&c); a = v + 14; }
            c1 = lim = k->ab; if (c2 != max2) c2++;
        }
        if (cbyp(&c)) a = -a;
        a *= (int)(t >> 16); if (eight) a = (a + 2) >> 2;
        *o++ = ((t & 0xffff) + base) | (u32)a << 16;
    } while (q != pos);
    c.out = o; *cc = c; return n == 1 && pos[0] == 1 ? 1 : 2;
}
int h264_resid(CB *cc, const RC *k, u32 base, u16 *flag) {
    CB c = *cc; u8 pos[64]; int n = 0, i, m1 = (int)k->end / 2; u16 *la = (u16 *)((u8 *)k->sg + k->la);
    if (flag && !cdec(&c, flag)) { *cc = c; return 0; }
    for (i = 0; i < m1; i++) if (cdec(&c, k->sg + i)) { pos[n++] = i + 1; if (cdec(&c, la + i)) goto got; }
    pos[n++] = m1 + 1;
got:
    return levels(cc, c, k, base, pos, n, 0);
}
int h264_resid8(CB *cc, const RC *k, u32 base) {
    CB c = *cc; u8 pos[64]; int n = 0, i; const u8 *o = (const u8 *)k->end;
    for (i = 0; i < 63; i++) if (cdec(&c, (u16 *)((u8 *)k->sg + o[i]))) { pos[n++] = i + 1; if (cdec(&c, (u16 *)((u8 *)k->la + o[64 + i]))) goto got; }
    pos[n++] = 64;
got:
    return levels(cc, c, k, base, pos, n, 1);
}
#endif

/* ---------------------------------------------------------------- residuals: out = prediction + residual, coefficients are cleared */
IL u32 ld32(const u8 *p) { return ((const struct { u32 v; } __attribute__((packed)) *)p)->v; }
/* a 32 bit constant that stays in a register: the compiler would build it anew with two instructions every time it is used */
#define KEEP(name, x) u32 name = (x); __asm__("" : "+r"(name))
#ifndef PREF
#ifdef H264_PREF
#define PREF(p) __builtin_prefetch(p)                       /* ask for a line now that is needed in a moment. Off: it gained nothing on the Au1300 */
#else
#define PREF(p) ((void)0)
#endif
#endif
#define LO(v) ((v) & mff)                                   /* mff: 0x00ff00ff */
#define HI(v) ((v) >> 8 & mff)
/* All of these work in place. 4x4: two columns are done at once, one in each half of a register, with constants added that keep both halves positive */
NI void add4(u8 *d, int ds, s16 *b) {
    s16 t[16] __attribute__((aligned(4))); int i; KEEP(m80, 0x80008000);
    UNROLL for (i = 0; i < 4; i++) {
        s16 *r = b + 4 * i, *q = t + 4 * i; u32 w0 = ((u32 *)r)[0], w1 = ((u32 *)r)[1];
        if (!(w0 | w1)) { ((u32 *)q)[0] = ((u32 *)q)[1] = m80; continue; }
        int r0 = r[0] + 0x8000, r1 = r[1], r2 = r[2], r3 = r[3], e = r0 + r2, f = r0 - r2, g = (r1 >> 1) - r3, h = r1 + (r3 >> 1);
        ((u32 *)r)[0] = ((u32 *)r)[1] = 0; q[0] = e + h; q[2] = f + g; q[1] = f - g; q[3] = e - h;
    }
    {
        const u32 *q = (const u32 *)t; const u8 *cl = CLIP - 512; KEEP(mff, 0x00ff00ff); KEEP(m7f, 0x7fff7fff); KEEP(m3f, 0x03ff03ff); KEEP(m2, 0x02000200); KEEP(ma, 0x801f8020); KEEP(mb, 0x80208020); KEEP(mc_, 0x3fff4000); KEEP(md, 0x40004000); KEEP(mt, 0xff00ff00); u32 u0, u1, u2, u3, s1, s3, e, f, g, h, a0, a1, a2, a3, b0, b1, b2, b3;
#define HALF(o0, o1, o2, o3, k) u0 = q[k]; u1 = q[2 + k]; u2 = q[4 + k]; u3 = q[6 + k]; s1 = u1 >> 1 & m7f; s3 = u3 >> 1 & m7f; \
        e = u0 + u2 + ma; f = u0 - u2 + mb; h = u1 + s3 + mc_; g = s1 - u3 + md; \
        o0 = (e + h) >> 6 & m3f; o1 = (f + g) >> 6 & m3f; o2 = (f - g) >> 6 & m3f; o3 = (e - h) >> 6 & m3f;
        HALF(a0, a1, a2, a3, 0) HALF(b0, b1, b2, b3, 1)
#define LINE(a, b) do { u32 x = *(const u32 *)d, lo = (LO(x) + a) ^ m2, hi = (HI(x) + b) ^ m2; \
        if (__builtin_expect(!((lo | hi) & mt), 1)) *(u32 *)d = lo | hi << 8; \
        else { lo ^= m2; hi ^= m2; d[0] = cl[lo & 0xffff]; d[1] = cl[hi & 0xffff]; d[2] = cl[lo >> 16]; d[3] = cl[hi >> 16]; } d += ds; } while (0)
        LINE(a0, b0); LINE(a1, b1); LINE(a2, b2); LINE(a3, b3);
    }
}
/* the same value v for a whole block, w = 4 or 8, h lines */
IL void addv(u8 *d, int ds, int v, int w, int h) {
    u32 k; const u8 *cl; KEEP(mff, 0x00ff00ff); KEEP(m1, 0x01000100); KEEP(mt, 0xff00ff00); if (!v) return; if (v > 255) v = 255; if (v < -255) v = -255; k = (u32)(256 + v) * 0x00010001u; cl = CLIP + v;
    for (; h > 0; h--, d += ds) { int x; for (x = 0; x < w; x += 4) {
        u32 p = *(const u32 *)(d + x), lo = (LO(p) + k) ^ m1, hi = (HI(p) + k) ^ m1;
        if (__builtin_expect(!((lo | hi) & mt), 1)) *(u32 *)(d + x) = lo | hi << 8;
        else { d[x] = cl[p & 255]; d[x + 1] = cl[p >> 8 & 255]; d[x + 2] = cl[p >> 16 & 255]; d[x + 3] = cl[p >> 24]; }
    } }
}
NI void addv4(u8 *d, int ds, int v) { addv(d, ds, v, 4, 4); }
NI void addv8(u8 *d, int ds, int v) { addv(d, ds, v, 8, 8); }
NI void add8(u8 *d, int ds, s16 *b) {
    int i; s16 t[64] __attribute__((aligned(4)));           /* turned: one line of t = one column of the picture */
    for (i = 0; i < 8; i++) {
        s16 *r = b + 8 * i, *q = t + i; u32 w0 = ((u32 *)r)[0], w1 = ((u32 *)r)[1], w2 = ((u32 *)r)[2], w3 = ((u32 *)r)[3];
        if (!(w0 | w1 | w2 | w3)) { q[0] = q[8] = q[16] = q[24] = q[32] = q[40] = q[48] = q[56] = 0; continue; }
        int r1 = r[1], r3 = r[3], r5 = r[5], r7 = r[7], a0 = r[0] + r[4], a2 = r[0] - r[4], a4 = (r[2] >> 1) - r[6], a6 = r[2] + (r[6] >> 1), b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
        int a1 = r5 - r3 - r7 - (r7 >> 1), a3 = r1 + r7 - r3 - (r3 >> 1), a5 = r7 - r1 + r5 + (r5 >> 1), a7 = r3 + r5 + r1 + (r1 >> 1);
        int b1 = a1 + (a7 >> 2), b7 = a7 - (a1 >> 2), b3 = a3 + (a5 >> 2), b5 = (a3 >> 2) - a5;
        q[0] = b0 + b7; q[8] = b2 + b5; q[16] = b4 + b3; q[24] = b6 + b1; q[32] = b6 - b1; q[40] = b4 - b3; q[48] = b2 - b5; q[56] = b0 - b7;
        ((u32 *)r)[0] = 0; ((u32 *)r)[1] = 0; ((u32 *)r)[2] = 0; ((u32 *)r)[3] = 0;
    }
    for (i = 0; i < 8; i++) {
        s16 *r = t + 8 * i; u8 *p = d + i; const u8 *cl = CLIP;
        int r1 = r[1], r3 = r[3], r5 = r[5], r7 = r[7], a0 = r[0] + r[4] + 32, a2 = r[0] - r[4] + 32, a4 = (r[2] >> 1) - r[6], a6 = r[2] + (r[6] >> 1), b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
        int a1 = r5 - r3 - r7 - (r7 >> 1), a3 = r1 + r7 - r3 - (r3 >> 1), a5 = r7 - r1 + r5 + (r5 >> 1), a7 = r3 + r5 + r1 + (r1 >> 1);
        int b1 = a1 + (a7 >> 2), b7 = a7 - (a1 >> 2), b3 = a3 + (a5 >> 2), b5 = (a3 >> 2) - a5;
#define PUT(v) *p = cl[*p + ((v) >> 6)]; p += ds
        PUT(b0 + b7); PUT(b2 + b5); PUT(b4 + b3); PUT(b6 + b1); PUT(b6 - b1); PUT(b4 - b3); PUT(b2 - b5); PUT(b0 - b7);
    }
}

/* ---------------------------------------------------------------- motion compensation */
IL u32 avg4(u32 a, u32 b, u32 mfe) { return (a | b) - (((a ^ b) & mfe) >> 1); }
/* plain copies of 16, 8 or 4 pixels a line */
IL void row(u8 *d, const u8 *s, int w, int al) {
    if (al) { u32 a = ((const u32 *)s)[0], b, c, e; if (w == 4) { *(u32 *)d = a; return; } b = ((const u32 *)s)[1]; if (w == 8) { ((u32 *)d)[0] = a; ((u32 *)d)[1] = b; return; }
        c = ((const u32 *)s)[2]; e = ((const u32 *)s)[3]; ((u32 *)d)[0] = a; ((u32 *)d)[1] = b; ((u32 *)d)[2] = c; ((u32 *)d)[3] = e; }
    else { u32 a = ld32(s), b, c, e; if (w == 4) { *(u32 *)d = a; return; } b = ld32(s + 4); if (w == 8) { ((u32 *)d)[0] = a; ((u32 *)d)[1] = b; return; }
        c = ld32(s + 8); e = ld32(s + 12); ((u32 *)d)[0] = a; ((u32 *)d)[1] = b; ((u32 *)d)[2] = c; ((u32 *)d)[3] = e; }
}
NI void cp16(u8 *d, int ds, const u8 *s, int ss, int h) { do { row(d, s, 16, 1); d += ds; s += ss; } while (--h); }      /* everything on whole words */
NI void cp8(u8 *d, int ds, const u8 *s, int ss, int h) { do { row(d, s, 8, 1); d += ds; s += ss; } while (--h); }
IL void cp4(u8 *d, int ds, const u8 *s, int ss) { int h = 4; do { row(d, s, 4, 1); d += ds; s += ss; } while (--h); }
NI void copyb(u8 *d, int ds, const u8 *s, int ss, int w, int h) {
    if (!((u32)(__SIZE_TYPE__)s & 3)) { if (w == 16) cp16(d, ds, s, ss, h); else if (w == 8) cp8(d, ds, s, ss, h); else do { row(d, s, 4, 1); d += ds; s += ss; } while (--h); }
    else if (w == 16) do { row(d, s, 16, 0); d += ds; s += ss; } while (--h); else if (w == 8) do { row(d, s, 8, 0); d += ds; s += ss; } while (--h); else do { row(d, s, 4, 0); d += ds; s += ss; } while (--h);
}
NI void avgb(u8 *d, int ds, const u8 *a, int as, const u8 *b, int bs, int w, int h) {
    int x; KEEP(mfe, 0xfefefefe); for (; h > 0; h--, d += ds, a += as, b += bs) { PREF(b + bs); for (x = 0; x < w; x += 4) *(u32 *)(d + x) = avg4(*(const u32 *)(a + x), ld32(b + x), mfe); }
}
/* The filters work on two pixels per register, 16 bits each: a - 5b + 20c + 20e - 5f + g. 2560 = 80 * 32 is added so that neither half goes below zero */
#define TAP(a, b, c, e, f, g, k) ({ u32 t_ = (((c) + (e)) << 2) - ((b) + (f)); (a) + (g) + (k) + (t_ << 2) + t_; })
#define FILTERK KEEP(mff, 0x00ff00ff); KEEP(m7, 0x07ff07ff); KEEP(m50, 0x00500050); KEEP(mt, 0xff00ff00)
#define OUT4(p, t, u) do { u32 t_ = (t) - m50, u_ = (u) - m50; if (__builtin_expect(!((t_ | u_) & mt), 1)) *(u32 *)(p) = t_ | u_ << 8; else { (p)[0] = cl[(t) & 0xffff]; (p)[1] = cl[(u) & 0xffff]; (p)[2] = cl[(t) >> 16]; (p)[3] = cl[(u) >> 16]; } } while (0)
NI void fh(u8 *d, int ds, const u8 *s, int ss, int w, int h) {            /* half pixel to the right */
    const u8 *cl = CLIP - 80; FILTERK; KEEP(ka, 0x0a100a10);
    for (; h > 0; h--, d += ds, s += ss) {
        const u8 *q = s + 2; u8 *p = d; int x = w; PREF(s + ss + 2); u32 v = ld32(s - 2), a = LO(v), b = HI(v), c, e; v = ld32(s); c = LO(v); e = HI(v);
        do {
            u32 f, g, i, j, t, u; v = ld32(q); f = LO(v); g = HI(v); v = ld32(q + 2); i = LO(v); j = HI(v);         /* a..g: pixels -2 and 0, -1 and 1, 0 and 2, ... */
            t = TAP(a, b, c, e, f, g, ka) >> 5 & m7; u = TAP(b, c, e, f, g, i, ka) >> 5 & m7;
            OUT4(p, t, u); a = f; b = g; c = i; e = j; p += 4; q += 4;
        } while ((x -= 4) > 0);
    }
}
#define START5 v = ld32(q); al = LO(v); ah = HI(v); q += ss; PREF(q + ss); v = ld32(q); bl = LO(v); bh = HI(v); q += ss; PREF(q + ss); v = ld32(q); c0 = LO(v); ch = HI(v); q += ss; PREF(q + ss); v = ld32(q); el = LO(v); eh = HI(v); q += ss; PREF(q + ss); v = ld32(q); fl = LO(v); fh_ = HI(v); q += ss;
NI void fv(u8 *d, int ds, const u8 *s, int ss, int w, int h) {            /* half pixel down */
    int x; const u8 *cl = CLIP - 80; FILTERK; KEEP(ka, 0x0a100a10);
    for (x = 0; x < w; x += 4) {
        const u8 *q = s + x - 2 * ss; u8 *p = d + x; int y = h; u32 v, al, ah, bl, bh, c0, ch, el, eh, fl, fh_;
        START5
        do {                                             /* two lines per round saves half of the shuffling */
            u32 gl, gh, il, ih, t, u; PREF(q + ss + ss); v = ld32(q); q += ss; gl = LO(v); gh = HI(v);
            t = TAP(al, bl, c0, el, fl, gl, ka) >> 5 & m7; u = TAP(ah, bh, ch, eh, fh_, gh, ka) >> 5 & m7; OUT4(p, t, u); p += ds;
            PREF(q + ss + ss); v = ld32(q); q += ss; il = LO(v); ih = HI(v);
            t = TAP(bl, c0, el, fl, gl, il, ka) >> 5 & m7; u = TAP(bh, ch, eh, fh_, gh, ih, ka) >> 5 & m7; OUT4(p, t, u); p += ds;
            al = c0; ah = ch; bl = el; bh = eh; c0 = fl; ch = fh_; el = gl; eh = gh; fl = il; fh_ = ih;
        } while (y -= 2);
    }
}
NI void fhv(u8 *d, int ds, const u8 *s, int ss, int w, int h) {           /* half pixel right and down: first down (two at a time, not rounded), then to the right */
    u16 t[16 * 24] __attribute__((aligned(4))); int x, y; const u8 *cl = CLIP; KEEP(mff, 0x00ff00ff); KEEP(kb, 0x0a000a00); s -= 2;
    for (x = 0; x < w + 5; x += 4) {                     /* w + 5 columns, 4 at a time (up to 3 too many, they lie inside the picture's lines or are not used) */
        const u8 *q = s + x - 2 * ss; u16 *p = t + x; u32 v, al, ah, bl, bh, c0, ch, el, eh, fl, fh_; y = h;
        START5
        do {
            u32 gl, gh, il, ih, a, b; PREF(q + ss + ss); v = ld32(q); q += ss; gl = LO(v); gh = HI(v);
            a = TAP(al, bl, c0, el, fl, gl, kb); b = TAP(ah, bh, ch, eh, fh_, gh, kb); p[0] = a; p[1] = b; p[2] = a >> 16; p[3] = b >> 16;              /* each + 2560 */
            PREF(q + ss + ss); v = ld32(q); q += ss; il = LO(v); ih = HI(v);
            a = TAP(bl, c0, el, fl, gl, il, kb); b = TAP(bh, ch, eh, fh_, gh, ih, kb); p[24] = a; p[25] = b; p[26] = a >> 16; p[27] = b >> 16; p += 48;
            al = c0; ah = ch; bl = el; bh = eh; c0 = fl; ch = fh_; el = gl; eh = gh; fl = il; fh_ = ih;
        } while (y -= 2);
    }
    for (y = 0; y < h; y++, d += ds) {
        const u16 *q = t + 24 * y; int a = q[0], b = q[1], c = q[2], e = q[3], f = q[4]; q += 5;
        for (x = 0; x < w; x++) { int g = *q++, k = ((c + e) << 2) - (b + f); d[x] = cl[(a + g + (k << 2) + k + 512 - 32 * 2560) >> 10]; a = b; b = c; c = e; e = f; f = g; }
    }
}
NI void mcl(H264 *d, u8 *dst, int ds, const u8 *s, int ss, int w, int h, int fx, int fy) {
    u8 *t = d->tmp, *t2 = d->tmp + 16 * 16;
    if (!(fx | fy)) { copyb(dst, ds, s, ss, w, h); return; }
    if (!fy) { if (fx == 2) { fh(dst, ds, s, ss, w, h); return; } fh(t, 16, s, ss, w, h); avgb(dst, ds, t, 16, s + (fx == 3), ss, w, h); return; }
    if (!fx) { if (fy == 2) { fv(dst, ds, s, ss, w, h); return; } fv(t, 16, s, ss, w, h); avgb(dst, ds, t, 16, s + (fy == 3 ? ss : 0), ss, w, h); return; }
    if (fx == 2 && fy == 2) { fhv(dst, ds, s, ss, w, h); return; }
    if (fx == 2) { fhv(t, 16, s, ss, w, h); fh(t2, 16, s + (fy == 3 ? ss : 0), ss, w, h); }
    else if (fy == 2) { fhv(t, 16, s, ss, w, h); fv(t2, 16, s + (fx == 3), ss, w, h); }
    else { fh(t, 16, s + (fy == 3 ? ss : 0), ss, w, h); fv(t2, 16, s + (fx == 3), ss, w, h); }
    avgb(dst, ds, t, 16, t2, 16, w, h);
}
NI void mcc(u8 *d, int ds, const u8 *s, int ss, int w, int h, int fx, int fy) {
    u32 gx = 8 - fx, gy = 8 - fy; int x;
    if (w < 4) { int a = gx * gy, b = fx * gy, c = gx * fy, e = fx * fy; for (; h > 0; h--, d += ds, s += ss) for (x = 0; x < w; x++) d[x] = (a * s[x] + b * s[x + 1] + c * s[ss + x] + e * s[ss + x + 1] + 32) >> 6; return; }
    if (!(fx | fy)) { copyb(d, ds, s, ss, w, h); return; }
    KEEP(mff, 0x00ff00ff); KEEP(k4, 0x00040004); KEEP(k20, 0x00200020);
    for (x = 0; x < w; x += 4) {                         /* columns of four, two 16 bit lanes per register */
        const u8 *q = s + x; u8 *o = d + x; int y = h; u32 v = ld32(q), l0, h0;
        if (!fy) { do { PREF(q + ss); u32 n = ld32(q + 1); v = ld32(q); l0 = LO(v) * gx + LO(n) * fx + k4; h0 = HI(v) * gx + HI(n) * fx + k4; *(u32 *)o = (l0 >> 3 & mff) | (h0 >> 3 & mff) << 8; q += ss; o += ds; } while (--y); continue; }
        if (!fx) { l0 = LO(v); h0 = HI(v); do { u32 l1, h1; q += ss; PREF(q + ss); v = ld32(q); l1 = LO(v); h1 = HI(v); l0 = l0 * gy + l1 * fy + k4; h0 = h0 * gy + h1 * fy + k4; *(u32 *)o = (l0 >> 3 & mff) | (h0 >> 3 & mff) << 8; l0 = l1; h0 = h1; o += ds; } while (--y); continue; }
        { u32 n = ld32(q + 1); l0 = LO(v) * gx + LO(n) * fx; h0 = HI(v) * gx + HI(n) * fx; }
        do {
            u32 n, l1, h1; q += ss; PREF(q + ss); v = ld32(q); n = ld32(q + 1); l1 = LO(v) * gx + LO(n) * fx; h1 = HI(v) * gx + HI(n) * fx;
            l0 = l0 * gy + l1 * fy + k20; h0 = h0 * gy + h1 * fy + k20;
            *(u32 *)o = (l0 >> 6 & mff) | (h0 >> 6 & mff) << 8; l0 = l1; h0 = h1; o += ds;
        } while (--y);
    }
}
/* a w x h piece at (x, y) of a plane that sticks out of the picture: the border pixels go on for ever */
NI const u8 *reach(H264 *d, const u8 *p, int st, int pw, int ph, int x, int y, int w, int h) {
    u8 *o = d->eb; int i, j;
    for (j = 0; j < h; j++, o += EBS) { int yy = y + j; const u8 *q; yy = yy < 0 ? 0 : yy >= ph ? ph - 1 : yy; q = p + yy * st; for (i = 0; i < w; i++) { int xx = x + i; o[i] = q[xx < 0 ? 0 : xx >= pw ? pw - 1 : xx]; } }
    return d->eb;
}
/* predict a w x h piece at (x, y) inside the macroblock, sizes in pixels, into three planes */
NI void mc(H264 *d, const Buf *r, int x, int y, int w, int h, u32 mv, u8 *oy, int os, u8 *ou, u8 *ov, int oc) {
    int mx = (s16)mv, my = (s32)mv >> 16, px = d->mx * 16 + x, py = d->my * 16 + y, ix = px + (mx >> 2), iy = py + (my >> 2), fx = mx & 3, fy = my & 3, l = fx ? 2 : 0, t = fy ? 2 : 0, k;
    int st = ST, pw = d->W * 16, ph = d->H * 16; const u8 *s = r->p.y + iy * st + ix; int ss = st;
    if (ix < l || iy < t || ix + w + (fx ? 3 : 0) > pw || iy + h + (fy ? 3 : 0) > ph) { s = reach(d, r->p.y, st, pw, ph, ix - 2, iy - 2, w + 5, h + 5) + 2 * EBS + 2; ss = EBS; }
    mcl(d, oy + y * os + x, os, s, ss, w, h, fx, fy);
    /* chroma: eighth pixels */
    mx += px * 4; my += py * 4; fx = mx & 7; fy = my & 7; ix = mx >> 3; iy = my >> 3; w >>= 1; h >>= 1; x >>= 1; y >>= 1; pw >>= 1; ph >>= 1; st = CST;
    l = ix < 0 || iy < 0 || ix + w + !!fx > pw || iy + h + !!fy > ph;
    for (k = 0; k < 2; k++) {
        const u8 *p = k ? r->p.v : r->p.u; s = p + iy * st + ix; ss = st; if (l) { s = reach(d, p, st, pw, ph, ix, iy, w + 1, h + 1); ss = EBS; }
        mcc((k ? ov : ou) + y * oc + x, oc, s, ss, w, h, fx, fy);
    }
}

/* ---------------------------------------------------------------- vector prediction */
IL int med(int a, int b, int c) { return a > b ? (b > c ? b : a > c ? c : a) : (a > c ? a : b > c ? c : b); }
#define PK(x, y) (((u32)(x) & 0xffff) | (u32)(y) << 16)
IL u32 medmv(int ref, int ra, u32 a, int rb, u32 b, int rc, u32 c) {
    if (rb == -2 && rc == -2 && ra != -2) return a;
    int n = (ra == ref) + (rb == ref) + (rc == ref);
    if (n == 1) return ra == ref ? a : rb == ref ? b : c;
    return PK(med((s16)a, (s16)b, (s16)c), med((s32)a >> 16, (s32)b >> 16, (s32)c >> 16));
}
#define AV(q) ((q)->slice == d->slice)
IL const MB *mbn(H264 *d, const MB *q, int ok) { return ok && AV(q) ? q : &mbnone; }
IL u32 mvof(const H264 *d, const MB *q, int i) { return q->one ? q->mv0 : d->mbx[q - d->mb].mv[i]; }
#define VEC(q, i, r) ((r) < 0 ? 0 : mvof(d, q, i))
NI u32 pred16(H264 *d, int ref) {
    const MB *m = d->m, *A = d->A, *B = d->B, *C; int ra = A->refi[1], rb = B->refi[2], rc, ci = 12;
    C = mbn(d, m - d->W + 1, d->my && d->mx + 1 < d->W); rc = C->refi[2];
    if (rc == -2) { C = mbn(d, m - d->W - 1, d->my && d->mx); rc = C->refi[3]; ci = 15; }
    return medmv(ref, ra, VEC(A, 3, ra), rb, VEC(B, 12, rb), rc, VEC(C, ci, rc));
}
/* caches with a border: index 8*(y+1)+x+1 */
NI void fillmv(H264 *d) {
    const MB *m = d->m, *A = d->A, *B = d->B, *C = mbn(d, m - d->W + 1, d->my && d->mx + 1 < d->W), *D = mbn(d, m - d->W - 1, d->my && d->mx);
    u32 *v = d->mvc; s8 *r = d->rfc; int i;
    r[0] = D->refi[3]; v[0] = VEC(D, 15, r[0]); r[5] = C->refi[2]; v[5] = VEC(C, 12, r[5]);
    UNROLL for (i = 0; i < 4; i++) { int k; r[1 + i] = k = B->refi[2 + (i >> 1)]; v[1 + i] = VEC(B, 12 + i, k); r[8 * (i + 1)] = k = A->refi[1 + (i & 2)]; v[8 * (i + 1)] = VEC(A, 4 * i + 3, k); }
    UNROLL for (i = 1; i < 5; i++) { r[8 * i + 1] = r[8 * i + 2] = r[8 * i + 3] = r[8 * i + 4] = r[8 * i + 5] = -2; }
    const MBX *bx_ = B->mvd ? d->mbx + (B - d->mb) : 0, *ax = A->mvd ? d->mbx + (A - d->mb) : 0;
    UNROLL for (i = 0; i < 4; i++) { *(u16 *)d->mdc[1 + i] = bx_ ? *(const u16 *)bx_->mvdb[i] : 0; *(u16 *)d->mdc[8 * (i + 1)] = ax ? *(const u16 *)ax->mvdr[i] : 0; }
}
IL int absmin(int a) { a = a < 0 ? -a : a; return a > 127 ? 127 : a; }
NI int mvd1(CB *c, u16 *ctx, int sum) {
    int m = 1; u16 *s;
    if (!cdecf(c, ctx + (sum < 3 ? 0 : sum > 32 ? 2 : 1))) return 0;
    s = ctx + 3; while (m < 9 && cdecf(c, s)) { if (m < 4) s++; m++; }
    if (m >= 9) { int k = 3; while (cbyp(c) && k < 20) { m += 1 << k; k++; } while (k--) m += cbyp(c) << k; }
    return cbyp(c) ? -m : m;
}
/* a partition at (x, y), w x h, in 4x4 blocks */
NI void part(H264 *d, int x, int y, int w, int h, int ref, int shape) {
    int o = 8 * (y + 1) + x + 1, i, j; u32 *v = d->mvc + o, p; s8 *r = d->rfc + o; u8 (*md)[2] = d->mdc + o;
    int ra = r[-1], rb = r[-8], rc = r[w - 8]; u32 c = v[w - 8];
    if (rc == -2) { rc = r[-9]; c = v[-9]; }
    if (shape == 1 && y == 0 && rb == ref) p = v[-8]; else if (shape == 1 && y && ra == ref) p = v[-1];             /* 16x8 */
    else if (shape == 2 && x == 0 && ra == ref) p = v[-1]; else if (shape == 2 && x && rc == ref) p = c;                /* 8x16 */
    else p = medmv(ref, ra, v[-1], rb, v[-8], rc, c);
    int dx = mvd1(&d->c, d->ctx + 40, md[-1][0] + md[-8][0]), dy = mvd1(&d->c, d->ctx + 47, md[-1][1] + md[-8][1]);
    int ax = absmin(dx), ay = absmin(dy); u16 a; ((u8 *)&a)[0] = ax; ((u8 *)&a)[1] = ay;
    p = PK((s16)p + dx, ((s32)p >> 16) + dy);
    for (j = 0; j < h; j++, v += 8, r += 8, md += 8) for (i = 0; i < w; i++) { v[i] = p; r[i] = ref; *(u16 *)md[i] = a; d->mbx[d->k].mv[(y + j) * 4 + x + i] = p; }
}

/* ---------------------------------------------------------------- intra prediction */
/* L[-1] = corner, T = above, both unfiltered */
NI void i4(u8 *d, int st, const u8 *T, const u8 *L, int mode, int av) {     /* T[-1] = corner, T[0..7], L[0..3]; av: 1 left 2 top */
    int i, x, y; u32 v;
#define P(x, y) d[(y) * st + (x)]
#define F3(a, b, c) (((a) + 2 * (b) + (c) + 2) >> 2)
#define F2(a, b) (((a) + (b) + 1) >> 1)
    switch (mode) {
    case 0: v = ld32(T); UNROLL for (i = 0; i < 4; i++) *(u32 *)(d + i * st) = v; break;
    case 1: UNROLL for (i = 0; i < 4; i++) *(u32 *)(d + i * st) = L[i] * 0x01010101u; break;
    case 2: { int s = av == 3 ? (T[0] + T[1] + T[2] + T[3] + L[0] + L[1] + L[2] + L[3] + 4) >> 3 : av == 2 ? (T[0] + T[1] + T[2] + T[3] + 2) >> 2 : av == 1 ? (L[0] + L[1] + L[2] + L[3] + 2) >> 2 : 128;
        v = s * 0x01010101u; UNROLL for (i = 0; i < 4; i++) *(u32 *)(d + i * st) = v; break; }
    case 3: UNROLL for (y = 0; y < 4; y++) UNROLL for (x = 0; x < 4; x++) P(x, y) = x + y == 6 ? (T[6] + 3 * T[7] + 2) >> 2 : F3(T[x + y], T[x + y + 1], T[x + y + 2]); break;
    default: {
        u8 e[13]; u8 *q = e + 4;             /* the edge in one line: L3..L0, corner, T0..T7 */
        q[-4] = L[3]; q[-3] = L[2]; q[-2] = L[1]; q[-1] = L[0]; q[0] = T[-1]; UNROLL for (i = 0; i < 8; i++) q[1 + i] = T[i];
        if (mode == 4) { UNROLL for (y = 0; y < 4; y++) UNROLL for (x = 0; x < 4; x++) { int k = x - y; P(x, y) = F3(q[k - 1], q[k], q[k + 1]); } }
        else if (mode == 5) UNROLL for (y = 0; y < 4; y++) UNROLL for (x = 0; x < 4; x++) { int z = 2 * x - y, k = x - (y >> 1); P(x, y) = z >= 0 ? (z & 1 ? F3(q[k - 1], q[k], q[k + 1]) : F2(q[k], q[k + 1])) : z == -1 ? F3(q[-1], q[0], q[1]) : F3(q[-y], q[-y + 1], q[-y + 2]); }
        else if (mode == 6) UNROLL for (y = 0; y < 4; y++) UNROLL for (x = 0; x < 4; x++) { int z = 2 * y - x, k = y - (x >> 1); P(x, y) = z >= 0 ? (z & 1 ? F3(q[-k + 1], q[-k], q[-k - 1]) : F2(q[-k], q[-k - 1])) : z == -1 ? F3(q[-1], q[0], q[1]) : F3(q[x], q[x - 1], q[x - 2]); }
        else if (mode == 7) UNROLL for (y = 0; y < 4; y++) UNROLL for (x = 0; x < 4; x++) { int k = x + (y >> 1); P(x, y) = y & 1 ? F3(T[k], T[k + 1], T[k + 2]) : F2(T[k], T[k + 1]); }
        else UNROLL for (y = 0; y < 4; y++) UNROLL for (x = 0; x < 4; x++) { int z = x + 2 * y, k = y + (x >> 1); P(x, y) = z > 5 ? L[3] : z == 5 ? (L[2] + 3 * L[3] + 2) >> 2 : z & 1 ? F3(L[k], L[k + 1], L[k + 2]) : F2(L[k], L[k + 1]); }
    } }
}
NI void i8(u8 *d, int st, const u8 *T0, const u8 *L0, int mode, int av, int tr) {      /* av: 1 left 2 top 4 corner, tr: top right there */
    u8 e[8 + 1 + 16 + 2]; u8 *q = e + 8, *T = q + 1; int i, x, y; u8 L[8]; u32 v;            /* q[0] corner, q[1..16] top, q[-1..-8] left */
    if (av & 2) {
        int t8 = tr ? T0[8] : T0[7];
        T[0] = av & 4 ? F3(T0[-1], T0[0], T0[1]) : (3 * T0[0] + T0[1] + 2) >> 2; for (i = 1; i < 7; i++) T[i] = F3(T0[i - 1], T0[i], T0[i + 1]);
        T[7] = F3(T0[6], T0[7], t8);
        if (tr) { for (i = 8; i < 15; i++) T[i] = F3(T0[i - 1], T0[i], T0[i + 1]); T[15] = (T0[14] + 3 * T0[15] + 2) >> 2; } else for (i = 8; i < 16; i++) T[i] = T0[7];
    }
    if (av & 1) { L[0] = av & 4 ? F3(T0[-1], L0[0], L0[1]) : (3 * L0[0] + L0[1] + 2) >> 2; for (i = 1; i < 7; i++) L[i] = F3(L0[i - 1], L0[i], L0[i + 1]); L[7] = (L0[6] + 3 * L0[7] + 2) >> 2; for (i = 0; i < 8; i++) q[-1 - i] = L[i]; }
    if (av & 4) q[0] = (av & 3) == 3 ? F3(L0[0], T0[-1], T0[0]) : av & 2 ? (3 * T0[-1] + T0[0] + 2) >> 2 : av & 1 ? (3 * T0[-1] + L0[0] + 2) >> 2 : T0[-1];
    switch (mode) {
    case 0: for (y = 0; y < 8; y++) { *(u32 *)(d + y * st) = ld32(T); *(u32 *)(d + y * st + 4) = ld32(T + 4); } break;
    case 1: for (y = 0; y < 8; y++) *(u32 *)(d + y * st) = *(u32 *)(d + y * st + 4) = L[y] * 0x01010101u; break;
    case 2: { int s = 0; if (av & 2) for (i = 0; i < 8; i++) s += T[i]; if (av & 1) for (i = 0; i < 8; i++) s += L[i]; s = (av & 3) == 3 ? (s + 8) >> 4 : av & 3 ? (s + 4) >> 3 : 128; v = s * 0x01010101u;
        for (y = 0; y < 8; y++) *(u32 *)(d + y * st) = *(u32 *)(d + y * st + 4) = v; break; }
    case 3: for (y = 0; y < 8; y++) for (x = 0; x < 8; x++) P(x, y) = x + y == 14 ? (T[14] + 3 * T[15] + 2) >> 2 : F3(T[x + y], T[x + y + 1], T[x + y + 2]); break;
    case 4: for (y = 0; y < 8; y++) for (x = 0; x < 8; x++) { int k = x - y; P(x, y) = F3(q[k - 1], q[k], q[k + 1]); } break;
    case 5: for (y = 0; y < 8; y++) for (x = 0; x < 8; x++) { int z = 2 * x - y, k = x - (y >> 1); P(x, y) = z >= 0 ? (z & 1 ? F3(q[k - 1], q[k], q[k + 1]) : F2(q[k], q[k + 1])) : z == -1 ? F3(q[-1], q[0], q[1]) : F3(q[2 * x - y], q[2 * x - y + 1], q[2 * x - y + 2]); } break;
    case 6: for (y = 0; y < 8; y++) for (x = 0; x < 8; x++) { int z = 2 * y - x, k = y - (x >> 1); P(x, y) = z >= 0 ? (z & 1 ? F3(q[-k + 1], q[-k], q[-k - 1]) : F2(q[-k], q[-k - 1])) : z == -1 ? F3(q[-1], q[0], q[1]) : F3(q[x - 2 * y], q[x - 2 * y - 1], q[x - 2 * y - 2]); } break;
    case 7: for (y = 0; y < 8; y++) for (x = 0; x < 8; x++) { int k = x + (y >> 1); P(x, y) = y & 1 ? F3(T[k], T[k + 1], T[k + 2]) : F2(T[k], T[k + 1]); } break;
    default: for (y = 0; y < 8; y++) for (x = 0; x < 8; x++) { int z = x + 2 * y, k = y + (x >> 1); P(x, y) = z > 13 ? L[7] : z == 13 ? (L[6] + 3 * L[7] + 2) >> 2 : z & 1 ? F3(L[k], L[k + 1], L[k + 2]) : F2(L[k], L[k + 1]); }
    }
}
NI void plane(u8 *d, int st, const u8 *T, int n) {                  /* n = 16 or 8, left column read from the picture */
    int i, x, y, h = 0, v = 0, a, b, c, m = n / 2;
#define LF(i) ((i) < 0 ? T[-1] : d[(i) * st - 1])
    int lf[16]; for (i = 0; i < n; i++) lf[i] = d[i * st - 1];
    for (i = 1; i <= m; i++) { h += i * (T[m - 1 + i] - T[m - 1 - i]); v += i * (lf[m - 1 + i] - (m - 1 - i < 0 ? T[-1] : lf[m - 1 - i])); }
    if (n == 16) { b = (5 * h + 32) >> 6; c = (5 * v + 32) >> 6; } else { b = (34 * h + 32) >> 6; c = (34 * v + 32) >> 6; }
    a = 16 * (lf[n - 1] + T[n - 1]) + 16 - (m - 1) * (b + c);
    for (y = 0; y < n; y++, d += st, a += c) { int s = a; for (x = 0; x < n; x++, s += b) d[x] = clp(s >> 5); }
}
NI void intra16(H264 *d, int mode, int av) {
    u8 *p = d->dy; int st = ST, i, j, s = 0; const u8 *T = d->tyb + 8; u32 v;
    if (mode == 0) { cp16(p, st, T, 0, 16); return; }
    if (mode == 1) { for (i = 0; i < 16; i++) { u32 *q = (u32 *)(p + i * st); q[0] = q[1] = q[2] = q[3] = p[i * st - 1] * 0x01010101u; } return; }
    if (mode == 3) { plane(p, st, T, 16); return; }
    if (av & 2) for (i = 0; i < 16; i++) s += T[i];
    if (av & 1) for (j = 0; j < 16; j++) s += p[j * st - 1];
    s = (av & 3) == 3 ? (s + 16) >> 5 : av & 3 ? (s + 8) >> 4 : 128; v = s * 0x01010101u;
    for (i = 0; i < 16; i++) { u32 *q = (u32 *)(p + i * st); q[0] = q[1] = q[2] = q[3] = v; }
}
NI void intrac(H264 *d, int mode, int av) {
    int k, i; for (k = 0; k < 2; k++) {
        u8 *p = k ? d->dv : d->du; const u8 *T = (k ? d->tvb : d->tub) + 8; int st = CST;
        if (mode == 1) { for (i = 0; i < 8; i++) { u32 *q = (u32 *)(p + i * st); q[0] = q[1] = p[i * st - 1] * 0x01010101u; } }
        else if (mode == 2) { cp8(p, st, T, 0, 8); }
        else if (mode == 3) plane(p, st, T, 8);
        else {
            int t0 = 0, t1 = 0, l0 = 0, l1 = 0, a, b, c, e; if (av & 2) for (i = 0; i < 4; i++) { t0 += T[i]; t1 += T[4 + i]; }
            if (av & 1) for (i = 0; i < 4; i++) { l0 += p[i * st - 1]; l1 += p[(4 + i) * st - 1]; }
            if ((av & 3) == 3) { a = (t0 + l0 + 4) >> 3; b = (t1 + 2) >> 2; c = (l1 + 2) >> 2; e = (t1 + l1 + 4) >> 3; }
            else if (av & 2) { a = c = (t0 + 2) >> 2; b = e = (t1 + 2) >> 2; } else if (av & 1) { a = b = (l0 + 2) >> 2; c = e = (l1 + 2) >> 2; } else a = b = c = e = 128;
            for (i = 0; i < 8; i++) { u32 *q = (u32 *)(p + i * st); q[0] = (i < 4 ? a : c) * 0x01010101u; q[1] = (i < 4 ? b : e) * 0x01010101u; }
        }
    }
}

/* ---------------------------------------------------------------- one macroblock */
NI void chroma(H264 *d, int cbp, int intra) {
    MB *m = d->m; const MB *A = d->A, *B = d->B; CB *cb = &d->c; int k, i, adc = A->type == 255 ? intra * 6 : A->dc, bdc = B->type == 255 ? intra * 6 : B->dc;
    if (!(cbp & 0x30)) return;
    UNROLL for (k = 0; k < 2; k++) {
        u32 *o = cb->out;
        if (h264_resid(cb, d->rc + 3, 0, d->ctx + 97 + (adc >> (1 + k) & 1) + (bdc >> k & 2))) {
            int c[4] = {0, 0, 0, 0}, f = d->dqdc[d->qpc[k][m->qp]], x, y, z, w; u32 *q; m->dc |= 2 << k;
            for (q = o; q < cb->out; q++) c[*q & 3] = (s32)*q >> 16;
            x = c[0] + c[1]; y = c[0] - c[1]; z = c[2] + c[3]; w = c[2] - c[3];
            o[0] = (256 + 64 * k) | (u32)((x + z) * f >> 1) << 16; o[1] = (272 + 64 * k) | (u32)((y + w) * f >> 1) << 16; o[2] = (288 + 64 * k) | (u32)((x - z) * f >> 1) << 16; o[3] = (304 + 64 * k) | (u32)((y - w) * f >> 1) << 16; cb->out = o + 4;
        }
    }
    if (cbp & 0x20) {
        int an = A->type == 255 ? intra * 255 : A->nzc, bn = B->type == 255 ? intra * 255 : B->nzc, all = 0; RC *r = d->rc + 4;
        UNROLL for (k = 0; k < 2; k++, an >>= 4, bn >>= 4) {
            int nz = 0; r->tab = d->dq4[d->qpc[k][m->qp]] + 1;
            UNROLL for (i = 0; i < 4; i++) {
                int a = i & 1 ? nz >> (i - 1) & 1 : an >> (i + 1) & 1, b = i & 2 ? nz >> (i - 2) & 1 : bn >> (i + 2) & 1;
                if (h264_resid(cb, r, 256 + 64 * k + 16 * i, d->ctx + 101 + a + 2 * b)) nz |= 1 << i;
            }
            all |= nz << (4 * k);
        }
        m->nzc = all;
    }
}
IL void newid(H264 *d, u32 *p) { *p = ++d->idc; }
/* add the residual of chroma plane k to the 8x8 pixels at p. Returns 0 when that changes nothing */
NI int addchroma(H264 *d, int k, u8 *p, int ds) {
    MB *m = d->m; int i, ac = m->nzc >> (4 * k) & 15; s16 *c = d->coef + 256 + 64 * k;
    if (!ac) {                                              /* only the average of each 4x4 block changes, very common: most of the time all four by the same amount */
        int a = (c[0] + 32) >> 6, b = (c[16] + 32) >> 6, e = (c[32] + 32) >> 6, f = (c[48] + 32) >> 6; c[0] = c[16] = c[32] = c[48] = 0;
        if (a == b && a == e && a == f) { addv8(p, ds, a); return a; }
        addv4(p, ds, a); addv4(p + 4, ds, b); p += 4 * ds; addv4(p, ds, e); addv4(p + 4, ds, f); return 1;
    }
    UNROLL for (i = 0; i < 4; i++, c += 16) { u8 *o = p + (i >> 1) * 4 * ds + (i & 1) * 4; if (ac >> i & 1) add4(o, ds, c); else if (c[0]) { addv4(o, ds, (c[0] + 32) >> 6); c[0] = 0; } }
    return 1;
}
#define CBF(cat, z) ({ int x_ = bx[z], y_ = by[z], i_ = y_ * 4 + x_; int a_ = x_ ? nz >> (i_ - 1) & 1 : an >> (i_ + 3) & 1, b_ = y_ ? nz >> (i_ - 4) & 1 : bn >> (i_ + 12) & 1; d->ctx + 85 + 4 * (cat) + a_ + 2 * b_; })
static int nbintra(H264 *d) { return (d->A->type != 255 ? 1 : 0) | (d->B->type != 255 ? 2 : 0) | (d->my && d->mx && AV(d->m - d->W - 1) ? 4 : 0) | (d->my && d->mx + 1 < d->W && AV(d->m - d->W + 1) ? 8 : 0); }

static int qpdelta(H264 *d) {
    int v = 0; if (cdecf(&d->c, d->ctx + 60 + (d->lastdqp != 0))) { u16 *s = d->ctx + 62; v = 1; while (v < 110 && cdecf(&d->c, s)) { s = d->ctx + 63; v++; } v = v & 1 ? (v + 1) >> 1 : -(v >> 1); }
    d->lastdqp = v; d->qp = (d->qp + v + 104) % 52; return 0;
}
NI int cbpdec(H264 *d) {
    int a = d->A->type == 255 ? 0x0f : d->A->cbp, b = d->B->type == 255 ? 0x0f : d->B->cbp, p; u16 *s = d->ctx + 73; CB *c = &d->c;
    p = cdecf(c, s + !(a & 2) + 2 * !(b & 4)); p |= cdecf(c, s + !(p & 1) + 2 * !(b & 8)) << 1; p |= cdecf(c, s + !(a & 8) + 2 * !(p & 1)) << 2; p |= cdecf(c, s + !(p & 4) + 2 * !(p & 2)) << 3;
    a >>= 4; b >>= 4; if (cdecf(c, s + 4 + (a > 0) + 2 * (b > 0))) p |= (1 + cdecf(c, s + 8 + (a == 2) + 2 * (b == 2))) << 4;
    return p;
}
NI void lumares(H264 *d, int cbp) {              /* 4x4 or 8x8 blocks, only read */
    MB *m = d->m; int z, nz = 0, dcz = 0, r, in = INTRA(m->type);
    if (m->t8) {
        RC *k = d->rc + 5; k->tab = d->dq8[m->qp];
        for (z = 0; z < 4; z++) if (cbp >> z & 1) { r = h264_resid8(&d->c, k, 64 * z); dcz |= (r & 1) << (4 * z); nz |= 0x33 << ((z & 1) * 2 + (z >> 1) * 8); }
    } else {
        static const u8 at[16] = {6,7,11,12,8,9,13,14,16,17,21,22,18,19,23,24};
        u32 an = d->A->type == 255 ? (in ? 0xffff : 0) : d->A->nz, bn = d->B->type == 255 ? (in ? 0xffff : 0) : d->B->nz, f = (bn >> 12) << 1 | (an >> 3 & 1) << 5 | (an >> 7 & 1) << 10 | (an >> 11 & 1) << 15 | (an >> 15) << 20;
        RC *k = d->rc + 2; k->tab = d->dq4[m->qp];
        for (z = 0; z < 16; z++) { u32 p, t; if (!(cbp >> (z >> 2) & 1)) { z |= 3; continue; } p = at[z]; t = f >> (p - 5); r = h264_resid(&d->c, k, 16 * z, d->ctx + 93 + (t >> 4 & 1) + (t & 1) * 2); if (r) { dcz |= (r & 1) << z; f |= 1u << p; } }
        nz = (f >> 6 & 15) | (f >> 11 & 15) << 4 | (f >> 16 & 15) << 8 | (f >> 21 & 15) << 12;
    }
    m->nz = nz; m->dcz = dcz;
}
/* add the luma residual to the 16x16 pixels at p */
NI void addluma(H264 *d, u8 *p, int ds) {
    MB *m = d->m; int z, i, nz = m->nz; u32 dcz = m->dcz; s16 *c = d->coef;
    for (z = 0; z < 16; z += 4, c += 64) {
        u8 *o = p + (z >> 3) * 8 * ds + (z & 4) * 2; int n = nz >> ((z >> 3) * 8 + (z & 4) / 2);
        if (!(n & 0x33)) continue;
        if (m->t8) { if (dcz >> z & 1) { addv8(o, ds, (c[0] + 32) >> 6); c[0] = 0; } else add8(o, ds, c); continue; }
        UNROLL for (i = 0; i < 4; i++) {
            u8 *q = o + (i >> 1) * 4 * ds + (i & 1) * 4; s16 *b = c + 16 * i;
            if (!(n >> ((i >> 1) * 4 + (i & 1)) & 1)) continue;
            if (dcz >> (z + i) & 1) { addv4(q, ds, (b[0] + 32) >> 6); b[0] = 0; } else add4(q, ds, b);
        }
    }
}
/* the lines above this macroblock, for intra prediction (nothing in this slice has been filtered yet) */
NI void tops(H264 *d, int av) {
    const u8 *y = d->dy - ST, *u = d->du - CST, *v = d->dv - CST; u32 *t = (u32 *)(d->tyb + 8);
    if (av & 2) { row((u8 *)t, y, 16, 1); row(d->tub + 8, u, 8, 1); row(d->tvb + 8, v, 8, 1); }
    if (av & 8) row((u8 *)(t + 4), y + 16, 8, 1);
    if (av & 4) { d->tyb[7] = y[-1]; d->tub[7] = u[-1]; d->tvb[7] = v[-1]; }
}
NI int intraread(H264 *d, int im) {              /* im: 0 = I_NxN, 1..24 = I_16x16, 25 = PCM */
    MB *m = d->m; CB *c = &d->c; int i; MBX *X = d->mbx + d->k;
    *(u32 *)m->refi = *(u32 *)m->refb = 0xffffffff; m->one = 0; m->im = im;
    if (im == 25) {
        const u8 *p = c->p - ((c->bits + 0) >> 3);                      /* the reader is ahead by "bits" bits */
        m->type = T_PCM; m->qp = 0; m->cbp = 0x2f; m->nz = 0xffff; m->nzc = 0xff; m->dc = 7; X->mv[0] = p - d->h;
        { u32 *o = c->out; cstart(c, p + 384, c->end); c->out = o; } d->lastdqp = 0; return 0;
    }
    if (im == 0) {
        s8 *md = X->md; int t8 = d->t8on ? cdecf(c, d->ctx + 399 + d->A->t8 + d->B->t8) : 0;
        m->type = t8 ? T_I8 : T_I4; m->t8 = t8;
        for (i = 0; i < 16; i += t8 ? 4 : 1) {
            int x = bx[i], y = by[i], a, b, p;
            a = x ? md[y * 4 + x - 1] : d->A->type == 255 ? -1 : d->A->type == T_I4 || d->A->type == T_I8 ? d->mbx[d->A - d->mb].md[4 * y + 3] : 2;
            b = y ? md[y * 4 + x - 4] : d->B->type == 255 ? -1 : d->B->type == T_I4 || d->B->type == T_I8 ? d->mbx[d->B - d->mb].md[12 + x] : 2;
            p = a < 0 || b < 0 ? 2 : a < b ? a : b;
            if (!cdecf(c, d->ctx + 68)) { int r = cdecf(c, d->ctx + 69); r |= cdecf(c, d->ctx + 69) << 1; r |= cdecf(c, d->ctx + 69) << 2; p = r + (r >= p); }
            if (t8) md[y * 4 + x] = md[y * 4 + x + 1] = md[y * 4 + x + 4] = md[y * 4 + x + 5] = p; else md[y * 4 + x] = p;
        }
        m->cpm = 0; if (cdecf(c, d->ctx + 64 + (d->A->cpm != 0) + (d->B->cpm != 0))) m->cpm = cdecf(c, d->ctx + 67) ? 2 + cdecf(c, d->ctx + 67) : 1;
        m->cbp = cbpdec(d); if (m->cbp) qpdelta(d); else d->lastdqp = 0;
        m->qp = d->qp; if (m->cbp & 15) lumares(d, m->cbp);
    } else {
        int l15 = im >= 13, cc = ((im - 1) >> 2) % 3, z, a, b;
        m->type = T_I16; m->cbp = (l15 ? 15 : 0) | cc << 4;
        m->cpm = 0; if (cdecf(c, d->ctx + 64 + (d->A->cpm != 0) + (d->B->cpm != 0))) m->cpm = cdecf(c, d->ctx + 67) ? 2 + cdecf(c, d->ctx + 67) : 1;
        qpdelta(d); m->qp = d->qp;
        a = d->A->type == 255 ? 1 : d->A->dc & 1; b = d->B->type == 255 ? 1 : d->B->dc & 1;
        u32 *o = c->out, *w;
        if (h264_resid(c, d->rc, 0, d->ctx + 85 + a + 2 * b)) {
            s16 *q = d->ldc; int f = d->dqdc[m->qp], k; m->dc |= 1;
            for (w = o; w < c->out; w++) q[*w & 15] = (s32)*w >> 16;
            for (k = 0; k < 4; k++) { int s0 = q[4 * k] + q[4 * k + 1], s1 = q[4 * k] - q[4 * k + 1], s2 = q[4 * k + 2] + q[4 * k + 3], s3 = q[4 * k + 2] - q[4 * k + 3]; q[4 * k] = s0 + s2; q[4 * k + 1] = s0 - s2; q[4 * k + 2] = s1 - s3; q[4 * k + 3] = s1 + s3; }
            for (k = 0; k < 4; k++) { int s0 = q[k] + q[4 + k], s1 = q[k] - q[4 + k], s2 = q[8 + k] + q[12 + k], s3 = q[8 + k] - q[12 + k]; q[k] = s0 + s2; q[4 + k] = s0 - s2; q[8 + k] = s1 - s3; q[12 + k] = s1 + s3; }
            for (z = 0; z < 16; z++) *o++ = 16 * z | (u32)((q[by[z] * 4 + bx[z]] * f + 2) >> 2) << 16;
            c->out = o; memset(q, 0, 32);
        }
        if (l15) {
            int nz = 0, an = d->A->type == 255 ? 0xffff : d->A->nz, bn = d->B->type == 255 ? 0xffff : d->B->nz; RC *k = d->rc + 1; k->tab = d->dq4[m->qp] + 1;
            for (z = 0; z < 16; z++) if (h264_resid(c, k, 16 * z, CBF(1, z))) nz |= 1 << (by[z] * 4 + bx[z]);
            m->nz = nz;
        }
    }
    chroma(d, m->cbp, 1);
    return 0;
}
#define DC1(z, f4, p) do { s16 *c_ = d->coef + 16 * (z); if (d->m->dcz >> (z) & 1) { int v_ = (c_[0] + 32) >> 6; c_[0] = 0; if (f4) addv4(p, st, v_); else addv8(p, st, v_); } else if (f4) add4(p, st, c_); else add8(p, st, c_); } while (0)
NI void intradraw(H264 *d) {
    MB *m = d->m; int i, av = nbintra(d), st = ST; u32 *id = d->cur->id + 4 * d->k; const MBX *X = d->mbx + d->k;
    newid(d, id); newid(d, id + 1); newid(d, id + 2); tops(d, av);
    if (m->type == T_PCM) {
        const u8 *p = d->h + X->mv[0]; int y;
        for (y = 0; y < 16; y++, p += 16) memcpy(d->dy + y * st, p, 16);
        for (y = 0; y < 8; y++, p += 8) memcpy(d->du + y * CST, p, 8);
        for (y = 0; y < 8; y++, p += 8) memcpy(d->dv + y * CST, p, 8);
        return;
    }
    if (m->type != T_I16) {
        const s8 *md = X->md; int t8 = m->t8;
        for (i = 0; i < 16; i += t8 ? 4 : 1) {
            int x = bx[i], y = by[i], n = t8 ? 8 : 4, k, a2 = (x || (av & 1) ? 1 : 0) | (y || (av & 2) ? 2 : 0) | ((x && y) || (x && (av & 2)) || (y && (av & 1)) || (av & 4 && !x && !y) ? 4 : 0), tr;
            u8 *p = d->dy + y * 4 * st + x * 4; u8 Lb[8], Tb[1 + 16]; const u8 *T = y ? p - st : d->tyb + 8 + x * 4;
            if (t8) tr = i == 0 ? av & 2 : i == 4 ? av & 8 : i == 8;
            else tr = !y ? (x < 3 ? av & 2 : av & 8) : (0x5750 >> (y * 4 + x)) & 1;
            for (k = 0; k < n; k++) Lb[k] = p[k * st - 1];
            Tb[0] = !y ? T[-1] : p[-st - 1]; memcpy(Tb + 1, T, n); if (tr) memcpy(Tb + 1 + n, T + n, n); else memset(Tb + 1 + n, T[n - 1], n);
            if (t8) { i8(p, st, Tb + 1, Lb, md[y * 4 + x], a2, tr); if (m->cbp >> (i >> 2) & 1) DC1(i, 0, p); }
            else { i4(p, st, Tb + 1, Lb, md[y * 4 + x], a2 & 3); if (m->nz >> (y * 4 + x) & 1) DC1(i, 1, p); }
        }
    } else {
        int z; intra16(d, (m->im - 1) & 3, av);
        if (m->nz | (m->dc & 1)) for (z = 0; z < 16; z++) { s16 *k = d->coef + 16 * z; u8 *p = d->dy + by[z] * 4 * st + bx[z] * 4; if (m->nz >> (by[z] * 4 + bx[z]) & 1) add4(p, st, k); else if (k[0]) { addv4(p, st, (k[0] + 32) >> 6); k[0] = 0; } }
    }
    intrac(d, m->cpm, av);
    if ((m->dc & 2) | (m->nzc & 15)) addchroma(d, 0, d->du, CST); if ((m->dc & 4) | (m->nzc & 0xf0)) addchroma(d, 1, d->dv, CST);
}
NI int intratype(H264 *d, int base, int isl) {
    CB *c = &d->c; u16 *s = d->ctx + base; int t;
    if (isl) { int x = (d->A->type != 255 && d->A->type != T_I4 && d->A->type != T_I8) + (d->B->type != 255 && d->B->type != T_I4 && d->B->type != T_I8); if (!cdecf(c, s + x)) return 0; s += 2; }
    else if (!cdecf(c, s)) return 0;
    if (cterm(c)) return 25;
    t = 1 + 12 * cdecf(c, s + 1); if (cdecf(c, s + 2)) t += 4 + 4 * cdecf(c, s + 2 + isl);
    t += 2 * cdecf(c, s + 3 + isl); t += cdecf(c, s + 3 + 2 * isl); return t;
}
NI int refidx(H264 *d, int q, const s8 *r) {
    int a = q & 1 ? r[q - 1] : d->A->refi[q + 1], b = q & 2 ? r[q - 2] : d->B->refi[q + 2], x = (a > 0) + 2 * (b > 0), v = 0;
    while (v < 32 && cdecf(&d->c, d->ctx + 54 + x)) { v++; x = (x >> 2) + 4; } return v;
}
/* copying whole lines of several macroblocks at once needs far fewer trips to memory than one macroblock after the other */
NI void copyrun(H264 *d, int p) {
    u8 *o = d->rd[p]; const u8 *s = o + d->ro; int n = d->rn[p], h = p ? 8 : 16, st = p ? CST : ST; d->rn[p] = 0;
    do {
        u32 *a = (u32 *)o; const u32 *b = (const u32 *)s; int k = n;
        for (; k >= 2; k -= 2, a += 4, b += 4) { u32 v = b[0], w = b[1], x = b[2], y = b[3]; a[0] = v; a[1] = w; a[2] = x; a[3] = y; }
        if (k) { u32 v = b[0], w = b[1]; a[0] = v; a[1] = w; }
        o += st; s += st;
    } while (--h);
}
NI void copyruns(H264 *d) { if (d->rn[0]) copyrun(d, 0); if (d->rn[1]) copyrun(d, 1); if (d->rn[2]) copyrun(d, 2); }
IL void runsout(H264 *d) { if (d->rn[0] | d->rn[1] | d->rn[2]) copyruns(d); }
NI void later(H264 *d, int p, u8 *o, __PTRDIFF_TYPE__ ro) {
    int n = d->rn[p]; if (ro != d->ro) { runsout(d); n = 0; d->ro = ro; } else if (n && d->rd[p] + 8 * n != o) { copyrun(d, p); n = 0; }
    if (!n) d->rd[p] = o; d->rn[p] = n + (p ? 1 : 2);
}
/* this buffer already holds the reference's pixels wherever the numbers agree: copy only the rest */
static void still(H264 *d, const Buf *r) {
    u32 *a = d->cur->id + 4 * d->k; const u32 *b = r->id + 4 * d->k; __PTRDIFF_TYPE__ o = r->mem - d->cur->mem;      /* all buffers have the same layout */
    if (a[0] != b[0]) { a[0] = b[0]; later(d, 0, d->dy, o); }
    if (a[1] != b[1]) { a[1] = b[1]; later(d, 1, d->du, o); }
    if (a[2] != b[2]) { a[2] = b[2]; later(d, 2, d->dv, o); }
}
/* the same with motion */
NI void reconmv(H264 *d, int ry, int ru, int rv) {
    MB *m = d->m; u32 *id = d->cur->id + 4 * d->k; const int st = ST, cst = CST;
        /* planes with a residual are predicted next to each other in d->w and put together from there */
        u8 *oy = d->dy, *ou = d->du, *ov = d->dv; int os = st, oc = cst;
        if (ry) { oy = d->w; os = 16; } if (ru | rv) { ou = d->w + 256; ov = ou + 8; oc = 16; }
        newid(d, id); newid(d, id + 1); newid(d, id + 2);
        if (m->one) mc(d, d->list[m->refi[0]], 0, 0, 16, 16, m->mv0, oy, os, ou, ov, oc);
        else {
            const u32 *v = d->mbx[d->k].mv; int i, j;
            if (m->type == T_P168) { mc(d, d->list[m->refi[0]], 0, 0, 16, 8, v[0], oy, os, ou, ov, oc); mc(d, d->list[m->refi[2]], 0, 8, 16, 8, v[8], oy, os, ou, ov, oc); }
            else if (m->type == T_P816) { mc(d, d->list[m->refi[0]], 0, 0, 8, 16, v[0], oy, os, ou, ov, oc); mc(d, d->list[m->refi[1]], 8, 0, 8, 16, v[2], oy, os, ou, ov, oc); }
            else for (i = 0; i < 4; i++) {
                int x = (i & 1) * 8, y = (i >> 1) * 8; const u32 *q = v + y + x / 4; const Buf *b = d->list[m->refi[i]]; u32 a = q[0];
                if (q[1] == a && q[4] == a && q[5] == a) mc(d, b, x, y, 8, 8, a, oy, os, ou, ov, oc);
                else if (q[1] == a && q[4] == q[5]) { mc(d, b, x, y, 8, 4, a, oy, os, ou, ov, oc); mc(d, b, x, y + 4, 8, 4, q[4], oy, os, ou, ov, oc); }
                else if (q[4] == a && q[1] == q[5]) { mc(d, b, x, y, 4, 8, a, oy, os, ou, ov, oc); mc(d, b, x + 4, y, 4, 8, q[1], oy, os, ou, ov, oc); }
                else for (j = 0; j < 4; j++) mc(d, b, x + (j & 1) * 4, y + (j >> 1) * 4, 4, 4, q[(j & 1) + (j >> 1) * 4], oy, os, ou, ov, oc);
            }
        }
        if (ry) { addluma(d, d->w, 16); cp16(d->dy, st, d->w, 16, 16); }
        if (ru | rv) { if (ru) addchroma(d, 0, ou, 16); if (rv) addchroma(d, 1, ov, 16); cp8(d->du, cst, ou, 16, 8); cp8(d->dv, cst, ov, 16, 8); }
}
/* prediction and residual of an inter macroblock */
static void recon(H264 *d) {
    MB *m = d->m; u32 *id = d->cur->id + 4 * d->k; int st = ST, cst = CST, ry = m->nz, ru = (m->dc & 2) | (m->nzc & 15), rv = (m->dc & 4) | (m->nzc & 0xf0);
    if (m->one && !m->mv0) {                                /* same place: straight from the reference, or nothing at all */
        const Buf *r = d->list[m->refi[0]]; const u32 *b = r->id + 4 * d->k; __PTRDIFF_TYPE__ o = r->mem - d->cur->mem;
        if (!ry) { if (id[0] != b[0]) { id[0] = b[0]; later(d, 0, d->dy, o); } }
        else if (id[0] == b[0]) { addluma(d, d->dy, st); newid(d, id); } else { cp16(d->w, 16, d->dy + o, st, 16); addluma(d, d->w, 16); cp16(d->dy, st, d->w, 16, 16); newid(d, id); }
#define PLANE(r_, k, p) if (!r_) { if (id[1 + k] != b[1 + k]) { id[1 + k] = b[1 + k]; later(d, 1 + k, p, o); } } \
        else if (id[1 + k] == b[1 + k]) { if (addchroma(d, k, p, cst)) newid(d, id + 1 + k); } \
        else { u8 *w = d->w + 256 + 8 * k; id[1 + k] = b[1 + k]; cp8(w, 16, p + o, cst, 8); if (addchroma(d, k, w, 16)) newid(d, id + 1 + k); cp8(p, cst, w, 16, 8); }
        PLANE(ru, 0, d->du) PLANE(rv, 1, d->dv)
        return;
    }
    reconmv(d, ry, ru, rv);
}
/* the vectors of a macroblock in several pieces, r = reference index of each 8x8 block. Returns: are there pieces smaller than 8x8? */
NI int pieces(H264 *d, int t, s8 *r) {
    MB *m = d->m; CB *c = &d->c; int i, no8 = 0;
        MBX *X = d->mbx + d->k; fillmv(d); m->one = 0;
        if (t == T_P88) {
            int sub[4], j; for (i = 0; i < 4; i++) { sub[i] = cdecf(c, d->ctx + 21) ? 0 : !cdecf(c, d->ctx + 22) ? 1 : cdecf(c, d->ctx + 23) ? 2 : 3; no8 |= sub[i]; }
            if (d->nref > 1) for (i = 0; i < 4; i++) r[i] = refidx(d, i, r);
            m->sub = no8 != 0;
            for (i = 0; i < 4; i++) {
                int x = (i & 1) * 2, y = (i >> 1) * 2;
                if (sub[i] == 0) part(d, x, y, 2, 2, r[i], 0); else if (sub[i] == 1) { part(d, x, y, 2, 1, r[i], 0); part(d, x, y + 1, 2, 1, r[i], 0); }
                else if (sub[i] == 2) { part(d, x, y, 1, 2, r[i], 0); part(d, x + 1, y, 1, 2, r[i], 0); } else for (j = 0; j < 4; j++) part(d, x + (j & 1), y + (j >> 1), 1, 1, r[i], 0);
            }
        } else if (t == T_P168) {
            if (d->nref > 1) { r[0] = r[1] = refidx(d, 0, r); r[2] = r[3] = refidx(d, 2, r); }
            part(d, 0, 0, 4, 2, r[0], 1); part(d, 0, 2, 4, 2, r[2], 1);
        } else {
            if (d->nref > 1) { r[0] = r[2] = refidx(d, 0, r); r[1] = r[3] = refidx(d, 1, r); }
            part(d, 0, 0, 2, 4, r[0], 2); part(d, 2, 0, 2, 4, r[1], 2);
        }
        for (i = 0; i < 4; i++) { *(u16 *)X->mvdr[i] = *(u16 *)d->mdc[8 * (i + 1) + 4]; *(u16 *)X->mvdb[i] = *(u16 *)d->mdc[8 * 4 + 1 + i]; }
        m->mvd = 1; return no8;
}
static int mbread(H264 *d) {
    MB *m = d->m; const MB *A = d->A, *B = d->B; CB *c = &d->c; int t, i;
    ((u32 *)m)[0] = (u32)d->slice << 8 | 1u << 16; ((u32 *)m)[1] = 0; ((u32 *)m)[2] = (u32)d->qp << 16 | (u32)d->dbf << 24; ((u32 *)m)[3] = 0;       /* type 0 = T_SKIP, one = 1, no coefficients, no differences */
    if (!d->isP) return intraread(d, intratype(d, 3, 1));
    if (cdecf(c, d->ctx + 11 + ((u32)(A->type - 1) < 254) + ((u32)(B->type - 1) < 254))) {
        u32 v = 0;
        *(u32 *)m->refi = 0; *(u32 *)m->refb = d->rb0; d->lastdqp = 0;
        if (A->type != 255 && B->type != 255 && !(A->refi[1] == 0 && mvof(d, A, 3) == 0) && !(B->refi[2] == 0 && mvof(d, B, 12) == 0)) v = pred16(d, 0);
        m->mv0 = v; return 0;
    }
    if (cdecf(c, d->ctx + 14)) return intraread(d, intratype(d, 17, 0));
    if (!cdecf(c, d->ctx + 15)) t = cdecf(c, d->ctx + 16) ? T_P88 : T_P16; else t = cdecf(c, d->ctx + 17) ? T_P168 : T_P816;
    m->type = t; s8 r[4] = {0, 0, 0, 0}; int no8 = 0;
    if (t == T_P16) {
        int ax = 0, ay = 0; if (d->nref > 1) r[0] = r[1] = r[2] = r[3] = refidx(d, 0, r);
        if (A->mvd) { const u8 *q = d->mbx[d->k - 1].mvdr[0]; ax = q[0]; ay = q[1]; } if (B->mvd) { const u8 *q = d->mbx[d->k - d->W].mvdb[0]; ax += q[0]; ay += q[1]; }
        u32 p = pred16(d, r[0]); int dx = mvd1(c, d->ctx + 40, ax), dy = mvd1(c, d->ctx + 47, ay);
        if (dx | dy) { u8 *q = d->mbx[d->k].mvdr[0]; int a = absmin(dx), b = absmin(dy); u32 z = (u32)(a | b << 8) * 0x10001u; ((u32 *)q)[0] = z; ((u32 *)q)[1] = z; ((u32 *)q)[2] = z; ((u32 *)q)[3] = z; m->mvd = 1; }
        m->mv0 = PK((s16)p + dx, ((s32)p >> 16) + dy);
    } else {
        no8 = pieces(d, t, r);
    }
    for (i = 0; i < 4; i++) { if (r[i] >= d->nref) return -20; m->refi[i] = r[i]; m->refb[i] = d->list[r[i]] - d->b; }
    m->cbp = cbpdec(d);
    if ((m->cbp & 15) && d->t8on && !no8) m->t8 = cdecf(c, d->ctx + 399 + A->t8 + B->t8);
    if (m->cbp) { qpdelta(d); m->qp = d->qp; if (m->cbp & 15) lumares(d, m->cbp); chroma(d, m->cbp, 0); } else d->lastdqp = 0;
    return 0;
}

/* ---------------------------------------------------------------- edge filter */
/* luma, 16 pixels along the edge, xs = step across it, ys = along it. Return: did a pixel change? */
IL int lf4(u8 *p, int xs, int ys, int a, int b) {                       /* strength 4 */
    int i, c = 0; for (i = 0; i < 16; i++, p += ys) {
        int p0 = p[-xs], q0 = p[0], e = p0 - q0, f, g, p1, q1, p2, q2; if (e < 0) e = -e; if (e >= a) continue;
        p1 = p[-2 * xs]; q1 = p[xs]; f = p1 - p0; g = q1 - q0; if (f < 0) f = -f; if (g < 0) g = -g; if (f >= b || g >= b) continue;
        p2 = p[-3 * xs]; q2 = p[2 * xs]; c = 1;
        if (e < (a >> 2) + 2) {
            f = p2 - p0; if (f < 0) f = -f; g = q2 - q0; if (g < 0) g = -g;
            if (f < b) { int p3 = p[-4 * xs]; p[-xs] = (p2 + 2 * p1 + 2 * p0 + 2 * q0 + q1 + 4) >> 3; p[-2 * xs] = (p2 + p1 + p0 + q0 + 2) >> 2; p[-3 * xs] = (2 * p3 + 3 * p2 + p1 + p0 + q0 + 4) >> 3; } else p[-xs] = (2 * p1 + p0 + q1 + 2) >> 2;
            if (g < b) { int q3 = p[3 * xs]; p[0] = (p1 + 2 * p0 + 2 * q0 + 2 * q1 + q2 + 4) >> 3; p[xs] = (p0 + q0 + q1 + q2 + 2) >> 2; p[2 * xs] = (2 * q3 + 3 * q2 + q1 + q0 + p0 + 4) >> 3; } else p[0] = (2 * q1 + q0 + p1 + 2) >> 2;
        } else { p[-xs] = (2 * p1 + p0 + q1 + 2) >> 2; p[0] = (2 * q1 + q0 + p1 + 2) >> 2; }
    }
    return c;
}
#define CUT(v, t) ({ int v_ = (v), t_ = (t); v_ < -t_ ? -t_ : v_ > t_ ? t_ : v_; })
#define NEAR(x, m) ((u32)((x) + (m)) < 2 * (u32)(m) + 1)                  /* |x| <= m */
/* luma, strengths 1 to 3 (one byte for every four pixels). xs = step across the edge, ys = along it, a and b = thresholds - 1 */
IL int lfn(u8 *p, int xs, int ys, int a, int b, u32 bs, const u8 *tc) {
    int k, c = 0; const u8 *cl = CLIP; do {
        int t0; if (!(bs & 255)) { p += 4 * ys; continue; } t0 = tc[bs & 255]; k = 4;
        do {
            if (xs == 1) PREF(p + ST); int p0 = p[-xs], q0 = p[0], p1 = p[-2 * xs], q1 = p[xs], e = p0 - q0, f = p1 - p0, g = q1 - q0, p2, q2, x, y, v;
            if (!NEAR(e, a)) continue; if (!(NEAR(f, b) & NEAR(g, b))) continue;
            p2 = p[-3 * xs]; q2 = p[2 * xs]; if (!(e | f | g | (p2 ^ p0) | (q2 ^ q0))) continue;                 /* flat: nothing would change */
            x = NEAR(p2 - p0, b); y = NEAR(q2 - q0, b); c = 1; v = CUT((p1 - q1 - 4 * e + 4) >> 3, t0 + x + y);
            p[-xs] = cl[p0 + v]; p[0] = cl[q0 - v];
            if (t0) { e = (p0 + q0 + 1) >> 1; if (x) p[-2 * xs] = p1 + CUT(((p2 + e) >> 1) - p1, t0); if (y) p[xs] = q1 + CUT(((q2 + e) >> 1) - q1, t0); }
        } while (p += ys, --k);
    } while (bs >>= 8);
    return c;
}
/* chroma, two pixels for every strength */
IL int cf(u8 *p, int xs, int ys, int a, int b, u32 bs, const u8 *tc) {
    int k, c = 0; const u8 *cl = CLIP; do {
        int s = bs & 255, t; if (!s) { p += 2 * ys; continue; } t = tc[s] + 1; k = 2;
        UNROLL for (; k; p += ys, --k) {
            if (xs == 1) PREF(p + CST); int p0 = p[-xs], q0 = p[0], p1 = p[-2 * xs], q1 = p[xs], e = p0 - q0, f = p1 - p0, g = q1 - q0, v;
            if (!(e | f | g)) continue; if (!NEAR(e, a)) continue; if (!(NEAR(f, b) & NEAR(g, b))) continue; c = 1;
            if (s == 4) { p[-xs] = (2 * p1 + p0 + q1 + 2) >> 2; p[0] = (2 * q1 + q0 + p1 + 2) >> 2; }
            else { v = CUT((p1 - q1 - 4 * e + 4) >> 3, t); p[-xs] = cl[p0 + v]; p[0] = cl[q0 - v]; }
        }
    } while (bs >>= 8);
    return c;
}
NI int lf4v(u8 *p, int a, int b) { return lf4(p, 1, ST, a + 1, b + 1); }
NI int lf4h(u8 *p, int a, int b) { return lf4(p, ST, 1, a + 1, b + 1); }
NI int lfnv(u8 *p, int a, int b, u32 bs, const u8 *tc) { return lfn(p, 1, ST, a, b, bs, tc); }
NI int lfnh(u8 *p, int a, int b, u32 bs, const u8 *tc) { return lfn(p, ST, 1, a, b, bs, tc); }
NI int cfv(u8 *p, int a, int b, u32 bs, const u8 *tc) { return cf(p, 1, CST, a, b, bs, tc); }
NI int cfh(u8 *p, int a, int b, u32 bs, const u8 *tc) { return cf(p, CST, 1, a, b, bs, tc); }
/* all vertical (dir 0) or horizontal (dir 1) edges of one macroblock. qm, qn: its quantiser and that of its neighbour across the first edge; id, in: their numbers */
NI void edges(H264 *d, u8 *const fp[3], int dir, const u32 *bs, int qm, int qn, u32 *id, u32 *in) {
    int e, k, c; const THR *t;
    int (*const lf)(u8 *, int, int, u32, const u8 *) = dir ? lfnh : lfnv, (*const ch)(u8 *, int, int, u32, const u8 *) = dir ? cfh : cfv;
    if (bs[0]) {
        t = d->thr + ((qm + qn + 1) >> 1);
        if (t->on) { if ((bs[0] & 255) == 4) c = dir ? lf4h(fp[0], t->a, t->b) : lf4v(fp[0], t->a, t->b); else c = lf(fp[0], t->a, t->b, bs[0], t->tc); if (c) { newid(d, id); newid(d, in); } }
        UNROLL for (k = 0; k < 2; k++) { t = d->thr + ((d->qpc[k][qm] + d->qpc[k][qn] + 1) >> 1); if (t->on && ch(fp[1 + k], t->a, t->b, bs[0], t->tc)) { newid(d, id + 1 + k); newid(d, in + 1 + k); } }
    }
    if (!(bs[1] | bs[2] | bs[3])) return;
    t = d->thr + qm;
    if (t->on) { int dy = dir ? 4 * ST : 4; u8 *p = fp[0] + dy; c = 0; UNROLL for (e = 1; e < 4; e++, p += dy) if (bs[e]) c |= lf(p, t->a, t->b, bs[e], t->tc); if (c) newid(d, id); }
    if (bs[2]) { int o = dir ? 4 * CST : 4; UNROLL for (k = 0; k < 2; k++) { t = d->thr + d->qpc[k][qm]; if (t->on && ch((fp[1 + k]) + o, t->a, t->b, bs[2], t->tc)) newid(d, id + 1 + k); } }
}
/* the edge filter for everything drawn since the last call: a pass of its own, so its code stays in the cache */
NI void filter(H264 *d) {
    const FIL *f = d->f, *e = f + d->nf; const H264Pic *p = &d->cur->p; u8 *fp[3]; d->nf = 0;
    for (; f < e; f++) {
        u32 *id = d->cur->id + 4 * f->k; fp[0] = p->y + f->row * (16 * ST) + f->x * 16; fp[1] = p->u + f->row * (8 * CST) + f->x * 8; fp[2] = p->v + f->row * (8 * CST) + f->x * 8;
        if (f->bv[0] | f->bv[1] | f->bv[2] | f->bv[3]) edges(d, fp, 0, f->bv, f->qp, f->ql, id, id - 4);
        if (f->bh[0] | f->bh[1] | f->bh[2] | f->bh[3]) edges(d, fp, 1, f->bh, f->qp, f->qt, id, id - 4 * d->W);
    }
}
IL int mvfar(u32 a, u32 b) { int x = (s16)a - (s16)b, y = ((s32)a >> 16) - ((s32)b >> 16); return (u32)(x + 3) > 6 || (u32)(y + 3) > 6; }
#define BI(m, q) (((q) >> 1 & 1) | ((q) >> 3) << 1)                     /* 8x8 block of 4x4 block q */
/* strengths between two inter macroblocks (or two edges of one): s4 = step along the edge, a0, b0 = first 4x4 block on either side */
NI u32 between(const H264 *d, const MB *m, const MB *n, int s4, int a0, int b0) {
    u32 r = 0; int i; for (i = 0; i < 4; i++) { int a = a0 + i * s4, b = b0 + i * s4; r |= ((m->nz >> a | n->nz >> b) & 1 ? 2u : (u32)(m->refb[BI(m, a)] != n->refb[BI(n, b)] || mvfar(mvof(d, m, a), mvof(d, n, b)))) << (8 * i); } return r;
}
static const u32 spread[16] = { 0, 0x1, 0x100, 0x101, 0x10000, 0x10001, 0x10100, 0x10101, 0x1000000, 0x1000001, 0x1000100, 0x1000101, 0x1010000, 0x1010001, 0x1010100, 0x1010101 };
#define COL(v) (((v) | (v) >> 3 | (v) >> 6 | (v) >> 9) & 15)            /* bits 0, 4, 8, 12 next to each other */
IL u32 outer(const H264 *d, const MB *m, const MB *n, int dir) {
    if (INTRA(n->type)) return 0x04040404;
    if (m->one & n->one) {
        u32 z = dir ? (m->nz & 15) | n->nz >> 12 : COL((m->nz & 0x1111) | (n->nz >> 3 & 0x1111)), s = spread[z];
        return *(const u32 *)m->refb != *(const u32 *)n->refb || mvfar(m->mv0, n->mv0) ? 0x01010101 + s : 2 * s;
    }
    return dir ? between(d, m, n, 1, 0, 12) : between(d, m, n, 4, 0, 3);
}
#define JOIN(two, one) ((two) | ((one) & ~((two) >> 1)))                /* 2 where there are coefficients, else 1 where the vectors differ */
NI void strong(H264 *d, const MB *l, const MB *t) {        /* l, t: left and upper neighbour, or the macroblock itself where there is no edge to filter */
    MB *m = d->m; FIL *f; u32 nz = m->nz; int e;
    f = d->f + d->nf;
    if (INTRA(m->type)) { f->bv[0] = l != m ? 0x04040404 : 0; f->bh[0] = t != m ? 0x04040404 : 0; for (e = 1; e < 4; e++) f->bv[e] = f->bh[e] = m->t8 && (e & 1) ? 0 : 0x03030303; }
    else {
        f->bv[0] = l != m ? outer(d, m, l, 0) : 0; f->bh[0] = t != m ? outer(d, m, t, 1) : 0;
        if (m->one) UNROLL for (e = 1; e < 4; e++) { u32 v = (nz >> e | nz >> (e - 1)) & 0x1111; f->bv[e] = 2 * spread[COL(v)]; f->bh[e] = 2 * spread[(nz >> (4 * e) | nz >> (4 * e - 4)) & 15]; }
        else {
            UNROLL for (e = 1; e < 4; e++) { u32 v = (nz >> e | nz >> (e - 1)) & 0x1111; f->bv[e] = 2 * spread[COL(v)]; f->bh[e] = 2 * spread[(nz >> (4 * e) | nz >> (4 * e - 4)) & 15]; }
            if (m->sub) for (e = 1; e < 4; e++) { f->bv[e] = between(d, m, m, 4, e, e - 1); f->bh[e] = between(d, m, m, 1, 4 * e, 4 * e - 4); }
            else {
                const u32 *v = d->mbx[d->k].mv; const s8 *r = m->refb; u32 a = v[0], b = v[2], c = v[8], g = v[10];
                f->bv[2] = JOIN(f->bv[2], (r[0] != r[1] || mvfar(a, b) ? 0x00000101 : 0) | (r[2] != r[3] || mvfar(c, g) ? 0x01010000 : 0));
                f->bh[2] = JOIN(f->bh[2], (r[0] != r[2] || mvfar(a, c) ? 0x00000101 : 0) | (r[1] != r[3] || mvfar(b, g) ? 0x01010000 : 0));
            }
        }
        if (m->t8) f->bv[1] = f->bv[3] = f->bh[1] = f->bh[3] = 0;
        if (!(f->bv[0] | f->bv[1] | f->bv[2] | f->bv[3] | f->bh[0] | f->bh[1] | f->bh[2] | f->bh[3])) return;
    }
    f->k = d->k; f->x = d->mx; f->row = d->my; f->qp = m->qp; f->ql = l->qp; f->qt = t->qp; d->nf++;
}
/* called for every macroblock after it is decoded: does its edge filter have work to do? If so, remember it */
IL void strengths(H264 *d) {
    MB *m = d->m; const MB *l = d->mx ? m - 1 : m, *t = d->my ? m - d->W : m; u32 nz = m->nz;
    if (d->dbf) { if (d->dbf == 1) return; if (l->slice != m->slice) l = m; if (t->slice != m->slice) t = m; }
    if (!(nz | (l->nz & 0x8888) | (t->nz & 0xf000)) && (m->one & l->one & t->one) && m->mv0 == l->mv0 && m->mv0 == t->mv0 && *(u32 *)m->refb == *(const u32 *)l->refb && *(u32 *)m->refb == *(const u32 *)t->refb) return;      /* by far the most common case */
    strong(d, l, t);
}

/* ---------------------------------------------------------------- headers */
static u32 hb(H264 *d) { u32 v = d->hbit < d->hlen * 8 ? d->h[d->hbit >> 3] >> (7 - (d->hbit & 7)) & 1 : 0; d->hbit++; return v; }
static u32 hu(H264 *d, int n) { u32 v = 0; while (n--) v = v << 1 | hb(d); return v; }
static u32 hue(H264 *d) { int z = 0; while (!hb(d) && z < 31) z++; return (1u << z) - 1 + hu(d, z); }
static int hse(H264 *d) { u32 v = hue(d); return v & 1 ? (int)((v + 1) >> 1) : -(int)(v >> 1); }
#define AL(x) (((x) + 31) & ~31u)
NI void layout(H264 *d) {
    int i, st = ST, cst = CST, h = d->H * 16;
    for (i = 0; i < NBUF; i++) {
        Buf *b = d->b + i; b->p.stride = st; b->p.cstride = cst; b->p.w = d->W * 16; b->p.h = h; b->ref = b->busy = 0;
        { int j; for (j = 0; j < 4 * d->W * d->H; j++) b->id[j] = ++d->idc; } b->used = 0;
        b->p.y = b->mem; b->p.u = b->mem + st * h; b->p.v = b->p.u + cst * (h / 2);
    }
    for (i = 0; i < d->W * d->H; i++) d->mb[i].slice = 0;
}
NI int sps(H264 *d) {
    int prof = hu(d, 8), w, h, n, had = d->have_sps; hu(d, 16); hue(d); d->have_sps = 0;                  /* a damaged one: no pictures until the next good one */
    if (prof == 100 || prof == 110 || prof == 122) { if (hue(d) != 1) return -2; if (hue(d) | hue(d)) return -3; if (hb(d)) return -4; if (hb(d)) return -5; } else if (prof != 77 && prof != 66) return -6;
    d->lfn = hue(d) + 4; d->poct = hue(d); d->dpoz = 0; if ((u32)d->lfn > 16 || (u32)d->poct > 2) return -15; if (d->poct == 0) { d->lpoc = hue(d) + 4; if ((u32)d->lpoc > 16) return -15; } else if (d->poct == 1) { d->dpoz = hb(d); hse(d); hse(d); n = hue(d); if ((u32)n > 255) return -15; while (n-- > 0) hse(d); }
    d->nrefs = hue(d); hb(d); w = hue(d) + 1; h = hue(d) + 1; if (!hb(d)) return -7; if ((u32)d->nrefs > NBUF - 2) return -8;
    if ((u32)(w - 1) >= (u32)d->maxw >> 4 || (u32)(h - 1) >= (u32)d->maxh >> 4 || w * 16 > ST) return -9;
    if (!had || w != d->W || h != d->H) { d->W = w; d->H = h; d->total = w * h; layout(d); d->out = 0; d->cur = 0; }
    d->have_sps = 1; return 0;
}
NI int pps(H264 *d) {
    int i, o; d->have_pps = 0; hue(d); hue(d); d->cabac = hb(d); d->bfpo = hb(d); if (hue(d)) return -10; d->nactive = hue(d) + 1; hue(d); if (hb(d)) return -11; hu(d, 2);
    d->qp0 = 26 + hse(d); hse(d); d->cqo[0] = d->cqo[1] = hse(d); d->dbc = hb(d); if (hb(d)) return -12; d->rpc = hb(d); d->t8on = 0; if (!d->cabac) return -13;
    o = d->hlen * 8 - 1; while (o > 0 && !(d->h[o >> 3] >> (7 - (o & 7)) & 1)) o--;
    if (d->hbit < o) { d->t8on = hb(d); if (hb(d)) return -14; d->cqo[1] = hse(d); }
    for (i = 0; i < 52; i++) { int k; for (k = 0; k < 2; k++) { int q = i + d->cqo[k]; d->qpc[k][i] = qpctab[q < 0 ? 0 : q > 51 ? 51 : q]; } }
    d->have_pps = 1; return 0;
}
static void finish(H264 *d) { d->cur->busy = 0; d->out = d->cur; d->cur = 0; }
#ifndef BATCH
#define BATCH 30                                            /* rows; best value found with mipssim */
#endif
/* prediction, residual and edge filter for the macroblocks from a up to b, beginning at column mx, row my */
NI void draw(H264 *d, int a, int b) {
    const u32 *co = d->co0; int k;
    for (k = a; k < b; k++, d->mx++, d->dy += 16, d->du += 8, d->dv += 8) {
        MB *m = d->mb + k; int n = m->nco; d->m = m; d->k = k;
        if (d->mx == d->W) { d->mx = 0; d->my++; }
        if (k == a || !d->mx) { d->dy = d->cur->p.y + d->my * 16 * ST + d->mx * 16; d->du = d->cur->p.u + d->my * 8 * CST + d->mx * 8; d->dv = d->cur->p.v + d->my * 8 * CST + d->mx * 8; }
        for (; n > 0; n--) { u32 v = *co++; if (!((u32)(__SIZE_TYPE__)co & 31)) PREF(co + 8); d->coef[v & 0xffff] = v >> 16; }
        if (m->type == T_SKIP && !m->mv0) still(d, d->list[0]);
        else if (!INTRA(m->type)) recon(d);
        else { d->A = d->mx && AV(m - 1) ? m - 1 : &mbnone; d->B = d->my && AV(m - d->W) ? m - d->W : &mbnone; runsout(d); intradraw(d); }
        strengths(d);
    }
    runsout(d);
}
/* Seen with a CarPlay dongle: about 1 of 100 pictures has a wrong last byte. All of it is fine except what that byte describes, often a single block in the
 * corner. So when the data ends badly, the blocks from a on come from the picture before, as if they said "nothing changed here" */
NI void rest(H264 *d, int a, u32 *co) {
    int k; if (co) d->c.out = co;
    for (k = a; k < d->total; k++) {
        MB *m = d->mb + k; d->done++;
        ((u32 *)m)[0] = (u32)d->slice << 8 | 1u << 16; ((u32 *)m)[1] = 0; ((u32 *)m)[2] = (u32)d->qp << 16 | (u32)d->dbf << 24; ((u32 *)m)[3] = 0;
        *(u32 *)m->refi = 0; *(u32 *)m->refb = d->rb0; m->mv0 = 0; m->nco = 0;
    }
}
/* all macroblocks of a slice. Returns how far it came, or an error */
NI int blocks(H264 *d, int first) {
    int k, r; const u8 *p0;
    d->nf = 0; d->my = first / d->W; d->mx = first % d->W; d->c.out = d->co0; r = first;
    for (k = first; k < d->total; ) {
        MB *m = d->mb + k; u32 *co = d->c.out; int end, e;
        d->k = k; d->m = m; d->A = d->mx && AV(m - 1) ? m - 1 : &mbnone; d->B = d->my && AV(m - d->W) ? m - d->W : &mbnone;
        p0 = d->c.p; e = mbread(d); end = e >= 0 && cterm(&d->c);
        if (e < 0 || d->c.p > d->c.end + 4 || (end ? k + 1 < d->total && d->single : k + 1 == d->total)) {      /* something is wrong */
            if (!d->isP ? e < 0 || k + 1 < d->total : (!d->single && k + 1 < d->total) || (p0 < d->c.end - 2 && d->total - k > 2 * d->W)) return e < 0 ? e : -41;
            if (d->isP) {
                rest(d, k + end, end ? 0 : co); m->nco = d->c.out - co; d->done += end; k = d->total;
                d->mx = r % d->W; d->my = r / d->W; draw(d, r, k); d->mended++; break;
            }
            end = 1; d->mended++;                            /* a start picture has nothing to take it from: a wrong last block then */
        }
        m->nco = d->c.out - co; d->done++; k++; d->mx++;
        if (d->mx == d->W) { d->mx = 0; d->my++; }
        if (end || (!d->mx && !(d->my % BATCH)) || k == d->total) {      /* read some rows, then draw them: the code for either fits into the instruction cache, for both it does not */
            int x = d->mx, y = d->my; d->mx = r % d->W; d->my = r / d->W; draw(d, r, k); r = k; d->mx = x; d->my = y; d->c.out = d->co0;
        }
        if (end) break;
    }
    if (d->nf) filter(d);
    return k;
}
NI int slice(H264 *d, int type, int ref) {
    int i, j, first, st, k, nmm = 0, idc = 0, ltf = 0; u32 mm[16][3], ord[34][2]; int nord = 0, r;
    if (!d->have_sps || !d->have_pps) return -30;
    first = hue(d); st = hue(d) % 5; hue(d); d->fnum = hu(d, d->lfn); d->idr = type == 5; if (d->idr) hue(d);
    if (d->poct == 0) { hu(d, d->lpoc); if (d->bfpo) hse(d); } else if (d->poct == 1 && !d->dpoz) { hse(d); if (d->bfpo) hse(d); }
    if (d->rpc) hue(d); d->isP = st == 0; if (st != 0 && st != 2) return -31;
    d->nref = d->nactive; if (d->isP) { if (hb(d)) d->nref = hue(d) + 1; if (hb(d)) for (;;) { u32 op = hue(d); if (op > 2) break; if (nord < 33) { ord[nord][0] = op; ord[nord++][1] = hue(d); } else return -32; } }
    if ((u32)(d->nref - 1) > 31 || (u32)first >= (u32)d->total) return -33;
    if (ref) { if (d->idr) { hb(d); ltf = hb(d); } else if (hb(d)) for (;;) { u32 op = hue(d); if (!op) break; if (nmm > 15) return -34; mm[nmm][0] = op; mm[nmm][1] = op == 1 || op == 2 || op == 3 || op == 4 || op == 6 ? hue(d) : 0; mm[nmm][2] = op == 3 ? hue(d) : 0; nmm++; } }
    if (d->isP) idc = hue(d); if ((u32)idc > 2) return -35; d->qp = d->qp0 + hse(d); d->dbf = d->dba = d->dbb = 0; if (d->dbc) { d->dbf = hue(d); if (d->dbf != 1) { d->dba = hse(d) * 2; d->dbb = hse(d) * 2; } }
    if ((u32)d->qp > 51) return -36;
    if (first == 0 || !d->cur) {                         /* a new picture */
        if (d->cur) d->cur->busy = 0;
        if (d->idr) for (i = 0; i < NBUF; i++) d->b[i].ref = 0;
        d->cur = 0; for (i = 0; i < NBUF; i++) if (!d->b[i].ref && !d->b[i].p.hold && d->b + i != d->out && (!d->cur || d->b[i].used > d->cur->used)) d->cur = d->b + i;     /* the freshest free one: least to copy */
        if (!d->cur) return -37; d->cur->busy = 1; d->cur->used = ++d->tick; d->cur->fnum = d->fnum; d->done = 0;
        if (d->idr && d->idc > 0xf0000000u) { u32 n = 0; for (i = 0; i < NBUF; i++) for (j = 0; j < 4 * d->total; j++) d->b[i].id[j] = ++n; d->idc = n; }      /* the numbers run out after some eight hours of film */
    }
    if (++d->slice > 255) d->slice = 1;                      /* never the number of a neighbour from another picture: all of those are overwritten long before the numbers repeat */
    if (d->isP) {                                         /* reference list: short term by falling number, long term by index */
        int n = 0, max = 1 << d->lfn; Buf *b; for (i = 0; i < NBUF; i++) { b = d->b + i; if (b->ref && !b->lng) { b->picnum = b->fnum > d->fnum ? b->fnum - max : b->fnum; for (j = n++; j > 0 && d->list[j - 1]->picnum < b->picnum; j--) d->list[j] = d->list[j - 1]; d->list[j] = b; } }
        k = n; for (i = 0; i < NBUF; i++) { b = d->b + i; if (b->ref && b->lng) { for (j = n++; j > k && d->list[j - 1]->lidx > b->lidx; j--) d->list[j] = d->list[j - 1]; d->list[j] = b; } }
        if (!n) return -39; for (i = n; i <= 32; i++) d->list[i] = d->list[0];
        int pred = d->fnum; for (i = 0; i < nord; i++) {
            b = 0; if (ord[i][0] < 2) { int a = ord[i][1] + 1; pred += ord[i][0] ? a : -a; if (pred < 0) pred += max; if (pred >= max) pred -= max; int pn = pred > d->fnum ? pred - max : pred; for (j = 0; j < NBUF; j++) if (d->b[j].ref && !d->b[j].lng && d->b[j].picnum == pn) b = d->b + j; }
            else for (j = 0; j < NBUF; j++) if (d->b[j].ref && d->b[j].lng && d->b[j].lidx == (int)ord[i][1]) b = d->b + j;
            if (!b) return -40; for (j = d->nref; j > i; j--) d->list[j] = d->list[j - 1]; d->list[i] = b; for (j = k = i + 1; j <= d->nref; j++) if (d->list[j] != b) d->list[k++] = d->list[j];
        }
    }
    for (i = 0; i < 460; i++) { int s = ((h264_cabac_init[d->isP ? idc + 1 : 0][i][0] * d->qp) >> 4) + h264_cabac_init[d->isP ? idc + 1 : 0][i][1]; s = s < 1 ? 1 : s > 126 ? 126 : s; d->ctx[i] = (s < 64 ? (63 - s) << 1 : (s - 64) << 1 | 1) * 8; }
    cstart(&d->c, d->h + ((d->hbit + 7) >> 3), d->h + d->hlen); d->lastdqp = 0;
    if ((u32)d->dbf > 2) return -43;
    if (d->thra != d->dba + 1000 || d->thrb != d->dbb) { d->thra = d->dba + 1000; d->thrb = d->dbb; for (i = 0; i < 52; i++) { int ia = i + d->dba, ib = i + d->dbb; ia = ia < 0 ? 0 : ia > 51 ? 51 : ia; ib = ib < 0 ? 0 : ib > 51 ? 51 : ib; d->thr[i].on = alphat[ia] && betat[ib]; d->thr[i].a = alphat[ia] - 1; d->thr[i].b = betat[ib] - 1; d->thr[i].tc = tc0t[ia]; } }
    if (d->isP) d->rb0 = 0x01010101u * (u32)(d->list[0] - d->b);
    if ((r = blocks(d, first)) < 0) return r;
    if (d->done < d->total) return r >= d->total ? -42 : 0;
    /* the picture is complete: reference marking */
    if (ref) {
        Buf *c = d->cur, *b; c->lng = 0;
        if (d->idr) { if (ltf) { c->lng = 1; c->lidx = 0; } }
        else if (nmm) for (i = 0; i < nmm; i++) {
            int op = mm[i][0], v = mm[i][1], pn = d->fnum - (v + 1);
            for (j = 0; j < NBUF; j++) { b = d->b + j; if (!b->ref || b == c) continue; int p = b->fnum > d->fnum ? b->fnum - (1 << d->lfn) : b->fnum;
                if (op == 1 && !b->lng && p == pn) b->ref = 0; else if (op == 2 && b->lng && b->lidx == v) b->ref = 0; else if (op == 3 && !b->lng && p == pn) { b->err = 2; } else if (op == 4 && b->lng && b->lidx >= v) b->ref = 0; else if (op == 5) b->ref = 0; }
            if (op == 3 || op == 6) { int li = op == 3 ? (int)mm[i][2] : v; for (j = 0; j < NBUF; j++) { b = d->b + j; if (b->ref && b->lng && b->lidx == li && b->err != 2) b->ref = 0; } if (op == 3) { for (j = 0; j < NBUF; j++) if (d->b[j].err == 2) { d->b[j].err = 0; d->b[j].lng = 1; d->b[j].lidx = li; } } else { c->lng = 1; c->lidx = li; } }
            if (op == 5) c->fnum = 0;
        } else {                                      /* sliding window */
            int n = 0; Buf *old = 0; for (j = 0; j < NBUF; j++) { b = d->b + j; if (!b->ref || b == c) continue; n++; if (!b->lng) { b->picnum = b->fnum > d->fnum ? b->fnum - (1 << d->lfn) : b->fnum; if (!old || b->picnum < old->picnum) old = b; } }
            if (n >= (d->nrefs ? d->nrefs : 1) && old) old->ref = 0;
        }
        c->ref = 1;
    } else d->cur->ref = 0;
    finish(d); return 1;
}

/* ---------------------------------------------------------------- outside */
static u32 bufsize(int w, int h) { u32 W = (w + 15) >> 4, H = (h + 15) >> 4; (void)W; return AL(ST * H * 16 + 2 * CST * H * 8); }
unsigned h264_need(int w, int h) { u32 W = (w + 15) >> 4, H = (h + 15) >> 4; return AL(sizeof(H264)) + AL(W * H * sizeof(MB)) + AL(W * H * sizeof(MBX)) + AL(W * H * sizeof(FIL)) + NBUF * (bufsize(w, h) + AL(W * H * 16)) + AL(W * H * 400 + 4096) + W * 400 * 4 * (BATCH < H ? BATCH : H); }
H264 *h264_open(void *mem, int w, int h) {
    u8 *p = mem; H264 *d = mem; int i, j, m; u32 W = (w + 15) >> 4, H = (h + 15) >> 4;
    static const u8 v4[6][3] = {{10,16,13},{11,18,14},{13,20,16},{14,23,18},{16,25,20},{18,29,23}}, v8[6][6] = {{20,18,32,19,25,24},{22,19,35,21,28,26},{26,23,42,24,33,31},{28,25,45,26,35,33},{32,28,51,30,40,38},{36,32,58,34,46,43}};
    memset(mem, 0, sizeof(H264)); p += AL(sizeof(H264)); d->mb = (MB *)p; memset(p, 0, W * H * sizeof(MB)); p += AL(W * H * sizeof(MB)); d->mbx = (MBX *)p; p += AL(W * H * sizeof(MBX)); d->f = (FIL *)p; p += AL(W * H * sizeof(FIL));
    for (i = 0; i < NBUF; i++) { d->b[i].mem = p; p += bufsize(w, h); d->b[i].id = (u32 *)p; p += AL(W * H * 16); }
    d->co0 = (u32 *)p; p += W * 400 * 4 * (BATCH < H ? BATCH : H); d->rbsp = p; d->rbspcap = W * H * 400 + 4000; d->maxw = W * 16; d->maxh = H * 16;
    for (i = 0; i < 128; i++) { int k = i >> 1; for (j = 0; j < 4; j++) CT[i].lps[j] = LPS[k * 4 + j]; CT[i].nm = ((k < 62 ? k + 1 : k) * 2 + (i & 1)) * 8; CT[i].nl = (TL[k] * 2 + (k ? i & 1 : !(i & 1))) * 8; }
    for (i = -CR; i < 256 + CR; i++) CLIP[i] = clp(i);
    for (m = 0; m < 52; m++) {
        for (i = 0; i < 16; i++) { int p_ = zz4[i]; d->dq4[m][i] = (u32)(v4[m % 6][(p_ & 1) && (p_ & 4) ? 1 : (p_ & 1) || (p_ & 4) ? 2 : 0] << (m / 6)) << 16 | p_; }
        d->dqdc[m] = d->dq4[m][0] >> 16;
        for (j = 0; j < 64; j++) { int p_ = zz8[j], y = p_ >> 3, x = p_ & 7, c = !(y & 3) && !(x & 3) ? 0 : (y & 1) && (x & 1) ? 1 : (y & 3) == 2 && (x & 3) == 2 ? 2 : (!(y & 3) && (x & 1)) || ((y & 1) && !(x & 3)) ? 3 : (!(y & 3) && (x & 3) == 2) || ((y & 3) == 2 && !(x & 3)) ? 4 : 5; d->dq8[m][j] = (u32)(v8[m % 6][c] << (m / 6)) << 16 | p_; }
    }
    {
        static const u16 SG[6] = {105,120,134,149,152,402}, LA[6] = {166,181,195,210,213,417}, AB[6] = {227,237,247,257,266,426}; static const u8 end[5] = {15,14,15,3,14};
        for (i = 0; i < 16; i++) plain4[i] = 1u << 16 | zz4[i];
        for (i = 0; i < 4; i++) plain2[i] = 1u << 16 | i;
        for (i = 0; i < 63; i++) { off8[i] = 2 * sig8[i]; off8[64 + i] = 2 * last8[i]; }
        for (i = 0; i < 6; i++) { RC *k = d->rc + i; k->sg = d->ctx + SG[i]; k->la = i == 5 ? (__PTRDIFF_TYPE__)(d->ctx + LA[i]) : 2 * (LA[i] - SG[i]); k->ab = d->ctx + AB[i]; k->end = i == 5 ? (__PTRDIFF_TYPE__)off8 : 2 * end[i]; k->max2 = i == 3 ? 16 : 18; k->tab = i == 3 ? plain2 : plain4; }
    }
    return d;
}
/* position of the first 00 00 03 (where the sender had to put in an extra byte), or len: rare, most pictures have none and can be read in place */
static int extra(const u8 *n, int len) {
    int i = 2; while (i < len) { u32 b = n[i]; if (b > 3) { i += 3; continue; } if (!b) { i++; continue; } if (b == 3 && !n[i - 1] && !n[i - 2]) return i; i += 3; } return len;
}
int h264_nal(H264 *d, const unsigned char *n, int len) {
    int i, z, k, t = n[0] & 31, ref = n[0] >> 5 & 3; const u8 *o = n + 1;
    if (t != 1 && t != 5 && t != 7 && t != 8) return 0; if (len > d->rbspcap || len < 2) return -1;
    i = extra(n + 1, len - 1) + 1; k = len - 1;
    if (i < len) { u8 *q = d->rbsp; o = q; k = i - 1; memcpy(q, n + 1, k); for (z = 0, i++; i < len; i++) { u32 b = n[i]; if (z >= 2 && b == 3) { z = 0; continue; } q[k++] = b; z = b ? 0 : z + 1; } for (i = 0; i < 8; i++) q[k + i] = 0; }
    while (k && !o[k - 1]) k--;
    d->h = o; d->hlen = k; d->hbit = 0;
    return t == 7 ? sps(d) : t == 8 ? pps(d) : slice(d, t, ref);
}
unsigned h264_mended(H264 *d) { return d->mended; }
void h264_single(H264 *d) { d->single = 1; }
const H264Pic *h264_pic(H264 *d) { return d->out ? &d->out->p : 0; }
const unsigned *h264_ids(H264 *d) { return d->out ? d->out->id : 0; }
