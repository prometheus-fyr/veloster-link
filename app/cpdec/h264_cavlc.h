/* h264_cavlc.h - the other way H.264 writes a picture down (CAVLC), which third_party's h264sw.c leaves out. Android Auto phones send
 * Constrained Baseline, and that has nothing else. fast.sh puts this into a copy of that file; third_party itself stays as it is.
 * Only reading is new: it fills the same macroblocks and the same list of coefficients, so prediction, residuals and edge filter are shared.
 * Any number of slices, up to 6 references, all partitions, PCM. No 8x8 transform with it, no slice groups. */

/* ---- tables of ITU-T H.264 9.2: lengths and codes, [coefficients * 4 + trailing ones] */
static const u8 vtl[3][68] = {
    {1,0,0,0, 6,2,0,0, 8,6,3,0, 9,8,7,5, 10,9,8,6, 11,10,9,7, 13,11,10,8, 13,13,11,9, 13,13,13,10, 14,14,13,11, 14,14,14,13, 15,15,14,14, 15,15,15,14, 16,15,15,15, 16,16,16,15, 16,16,16,16, 16,16,16,16},
    {2,0,0,0, 6,2,0,0, 6,5,3,0, 7,6,6,4, 8,6,6,4, 8,7,7,5, 9,8,8,6, 11,9,9,6, 11,11,11,7, 12,11,11,9, 12,12,12,11, 12,12,12,11, 13,13,13,12, 13,13,13,13, 13,14,13,13, 14,14,14,13, 14,14,14,14},
    {4,0,0,0, 6,4,0,0, 6,5,4,0, 6,5,5,4, 7,5,5,4, 7,5,5,4, 7,6,6,4, 7,6,6,4, 8,7,7,5, 8,8,7,6, 9,8,8,7, 9,9,8,8, 9,9,9,8, 10,9,9,9, 10,10,10,10, 10,10,10,10, 10,10,10,10} };
static const u8 vtc[3][68] = {
    {1,0,0,0, 5,1,0,0, 7,4,1,0, 7,6,5,3, 7,6,5,3, 7,6,5,4, 15,6,5,4, 11,14,5,4, 8,10,13,4, 15,14,9,4, 11,10,13,12, 15,14,9,12, 11,10,13,8, 15,1,9,12, 11,14,13,8, 7,10,9,12, 4,6,5,8},
    {3,0,0,0, 11,2,0,0, 7,7,3,0, 7,10,9,5, 7,6,5,4, 4,6,5,6, 7,6,5,8, 15,6,5,4, 11,14,13,4, 15,10,9,4, 11,14,13,12, 8,10,9,8, 15,14,13,12, 11,10,9,12, 7,11,6,8, 9,8,10,1, 7,6,5,4},
    {15,0,0,0, 15,14,0,0, 11,15,13,0, 8,12,14,12, 15,10,11,11, 11,8,9,10, 9,14,13,9, 8,10,9,8, 15,14,13,13, 11,14,10,12, 15,10,13,12, 11,14,9,12, 8,10,13,8, 13,7,9,12, 9,12,11,10, 5,8,7,6, 1,4,3,2} };
static const u8 vdl[20] = {2,0,0,0, 6,1,0,0, 6,6,3,0, 6,7,7,6, 6,8,8,7}, vdc[20] = {1,0,0,0, 7,1,0,0, 4,6,1,0, 3,3,2,5, 2,3,2,0};      /* the averages of chroma */
static const u8 vzl[15][16] = { {1,3,3,4,4,5,5,6,6,7,7,8,8,9,9,9}, {3,3,3,3,3,4,4,4,4,5,5,6,6,6,6}, {4,3,3,3,4,4,3,3,4,5,5,6,5,6}, {5,3,4,4,3,3,3,4,3,4,5,5,5}, {4,4,4,3,3,3,3,3,4,5,4,5},
    {6,5,3,3,3,3,3,3,4,3,6}, {6,5,3,3,3,2,3,4,3,6}, {6,4,5,3,2,2,3,3,6}, {6,6,4,2,2,3,2,5}, {5,5,3,2,2,2,4}, {4,4,3,3,1,3}, {4,4,2,1,3}, {3,3,1,2}, {2,2,1}, {1,1} };
static const u8 vzc[15][16] = { {1,3,2,3,2,3,2,3,2,3,2,3,2,3,2,1}, {7,6,5,4,3,5,4,3,2,3,2,3,2,1,0}, {5,7,6,5,4,3,4,3,2,3,2,1,1,0}, {3,7,5,4,6,5,4,3,3,2,2,1,0}, {5,4,3,7,6,5,4,3,2,1,1,0},
    {1,1,7,6,5,4,3,2,1,1,0}, {1,1,5,4,3,3,2,1,1,0}, {1,1,1,3,3,2,2,1,0}, {1,0,1,3,2,1,1,1}, {1,0,1,3,2,1,1}, {0,1,1,2,1,3}, {0,1,1,1,1}, {0,1,1,1}, {0,1,1}, {0,1} };
static const u8 vyl[3][4] = { {1,2,3,3}, {1,2,2}, {1,1} }, vyc[3][4] = { {1,1,1,0}, {1,1,0}, {1,0} };                                            /* zeros, chroma averages */
static const u8 vrl[6][7] = { {1,1}, {1,2,2}, {2,2,2,2}, {2,2,2,3,3}, {2,2,3,3,3,3}, {2,3,3,3,3,3,3} }, vrc[6][7] = { {1,0}, {1,1,0}, {3,2,1,0}, {3,2,1,1,0}, {3,2,3,2,1,0}, {3,0,1,3,2,5,4} };
static const u8 vcbp[2][48] = {                              /* inter, intra */
    {0,16,1,2,4,8,32,3,5,10,12,15,47,7,11,13,14,6,9,31,35,37,42,44,33,34,36,40,39,43,45,46,17,18,20,24,19,21,26,28,23,27,29,30,22,25,38,41},
    {47,31,15,0,23,27,29,30,7,11,13,14,39,43,45,46,16,3,5,10,12,19,21,26,28,35,37,42,44,1,2,4,8,17,18,20,24,6,9,22,25,32,33,34,36,40,38,41} };

/* made from them once. An entry is value << 5 | length, 0 = no such code */
static u16 VT[3][16 * 8], VD[256], VZ1[512], VZ[14][64], VY[3][8], VR[6][8];
NI void vfill(u16 *t, int bits, const u8 *l, const u8 *c, int n) {
    int i, j; for (i = 0; i < n; i++) if (l[i]) for (j = 0; j < 1 << (bits - l[i]); j++) t[(c[i] << (bits - l[i])) + j] = i << 5 | l[i];
}
static void vtables(void) {
    int t, z, k, i;
    if (VR[0][0]) return;
    /* coefficient counts: long, but never more than three bits after the first 1. So: by the number of zeros in front and those three */
    for (t = 0; t < 3; t++) for (z = 0; z < 16; z++) for (k = 0; k < 8; k++) {
        u32 x = (0x8000u | (u32)k << 12) >> z; for (i = 0; i < 68; i++) if (vtl[t][i] && x >> (16 - vtl[t][i]) == vtc[t][i]) VT[t][z * 8 + k] = i << 5 | vtl[t][i];
    }
    vfill(VD, 8, vdl, vdc, 20); vfill(VZ1, 9, vzl[0], vzc[0], 16); for (i = 1; i < 15; i++) vfill(VZ[i - 1], 6, vzl[i], vzc[i], 16 - i);
    for (i = 0; i < 3; i++) vfill(VY[i], 3, vyl[i], vyc[i], 4 - i);
    for (i = 5; i >= 0; i--) vfill(VR[i], 3, vrl[i], vrc[i], i == 5 ? 7 : i + 2);
}

/* ---- bits. Behind the end come zeros, whatever is in memory there */
IL u32 vpeek(const H264 *d) {
    const u8 *p = d->h + (d->hbit >> 3); int s = d->hbit & 7; u32 v;
    if (__builtin_expect((d->hbit >> 3) >= d->hlen, 0)) return 0;
    v = (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; return s ? v << s | p[4] >> (8 - s) : v;
}
NI u32 vue(H264 *d) {
    u32 v = vpeek(d); int z;
    if (!v) { d->vbad = 1; return 0; }
    z = __builtin_clz(v); if (z <= 15) { d->hbit += 2 * z + 1; return (v >> (31 - 2 * z)) - 1; }
    d->hbit += z; v = vpeek(d); d->hbit += z + 1; return (v >> (31 - z)) - 1;
}
NI int vse(H264 *d) { u32 v = vue(d); return v & 1 ? (int)((v + 1) >> 1) : -(int)(v >> 1); }
IL int vbit(H264 *d) { u32 v = vpeek(d); d->hbit++; return v >> 31; }

/* One block of coefficients into the list. n: its neighbours' count (-1: averages of chroma), max: 16, 15 or 4. tab, base: as in h264_resid.
 * Returns the number of coefficients; *one: it is only the very first */
NI int vblock(H264 *d, int n, int max, const u32 *tab, u32 base, int *one) {
    int lev[16], t, tc, t1, i, z, pos, sl; u32 v = vpeek(d), *o = d->c.out;
    if (n < 0) { t = VD[v >> 24]; }
    else if (n >= 8) { t = v >> 26; t = t == 3 ? 6 : ((t >> 2) + 1) << 7 | (t & 3) << 5 | 6; if (((t >> 5) & 3) > t >> 7) t = 0; }
    else { if (v < 0x10000u) { d->vbad = 1; return 0; } z = __builtin_clz(v); t = VT[n < 2 ? 0 : n < 4 ? 1 : 2][z * 8 + (v << z >> 28 & 7)]; }
    if (!t || (tc = t >> 7) > max) { d->vbad = 1; return 0; }
    d->hbit += t & 31; t1 = t >> 5 & 3; *one = 0; if (!tc) return 0;
    if (t1) { v = vpeek(d); d->hbit += t1; for (i = 0; i < t1; i++, v <<= 1) lev[i] = v >> 31 ? -1 : 1; }
    sl = tc > 10 && t1 < 3;
    for (i = t1; i < tc; i++) {
        int p, c, s; v = vpeek(d); if (!v) { d->vbad = 1; return 0; }
        p = __builtin_clz(v); if (p > 15) { d->vbad = 1; return 0; }                       /* longer ones need a profile with more than 8 bits */
        d->hbit += p + 1; s = p == 14 && !sl ? 4 : p == 15 ? 12 : sl; c = p << sl;
        if (s) { v = s <= 31 - p - 1 ? v << (p + 1) : vpeek(d); c += v >> (32 - s); d->hbit += s; }
        if (p == 15 && !sl) c += 15; if (i == t1 && t1 < 3) c += 2;
        lev[i] = c & 1 ? -((c + 1) >> 1) : (c + 2) >> 1; c = lev[i] < 0 ? -lev[i] : lev[i];
        if (!sl) sl = 1; if (c > 3 << (sl - 1) && sl < 6) sl++;
    }
    z = 0; if (tc < max) {
        v = vpeek(d); t = max == 4 ? VY[tc - 1][v >> 29] : tc == 1 ? VZ1[v >> 23] : VZ[tc - 2][v >> 26]; if (!t) { d->vbad = 1; return 0; }
        d->hbit += t & 31; z = t >> 5; if (tc + z > max) { d->vbad = 1; return 0; }
    }
    pos = tc - 1 + z; *one = tc == 1 && !pos;
    for (i = 0; ; pos--) {
        t = tab[pos]; *o++ = ((t & 0xffff) + base) | (u32)(lev[i] * (int)((u32)t >> 16)) << 16; if (++i == tc) break;
        if (z) {
            int r; v = vpeek(d);
            if (z <= 6) { t = VR[z - 1][v >> 29]; d->hbit += t & 31; r = t >> 5; }
            else if (v >> 29) { d->hbit += 3; r = 7 - (v >> 29); } else { if (!v) { d->vbad = 1; return 0; } r = __builtin_clz(v); d->hbit += r + 1; r += 4; }
            if (r > z) { d->vbad = 1; return 0; } z -= r; pos -= r;
        }
    }
    d->c.out = o; return tc;
}

/* ---- numbers of coefficients around a macroblock: g[8 * (y + 1) + x + 1]. 64 = not there, so that the sum tells who is */
#define VN(g, i) ({ int n_ = (g)[(i) - 1] + (g)[(i) - 8]; n_ < 64 ? (n_ + 1) >> 1 : n_ & 31; })
NI void vluma(H264 *d, int cbp, int i16) {
    MB *m = d->m; u8 g[40] __attribute__((aligned(4))), *N = d->nc[d->mx], *L = N - 24; int z, nz = 0, dcz = 0, one, y; const u32 *tab = d->dq4[m->qp] + i16;
    for (y = 0; y < 4; y++) { g[1 + y] = d->B->type == 255 ? 64 : N[12 + y]; g[8 * y + 8] = d->A->type == 255 ? 64 : L[4 * y + 3]; *(u32 *)(N + 4 * y) = 0; }
    if (i16) {                                              /* the averages come first, with the neighbours of the first block */
        u32 *o = d->c.out, *w; int a, b;
        if (vblock(d, VN(g, 9), 16, plain4, 0, &one)) {     /* from here on as intraread does it */
            s16 *q = d->ldc; int f = d->dqdc[m->qp], k; m->dc |= 1;
            for (w = o; w < d->c.out; w++) q[*w & 15] = (s32)*w >> 16;
            for (k = 0; k < 4; k++) { int s0 = q[4 * k] + q[4 * k + 1], s1 = q[4 * k] - q[4 * k + 1], s2 = q[4 * k + 2] + q[4 * k + 3], s3 = q[4 * k + 2] - q[4 * k + 3]; q[4 * k] = s0 + s2; q[4 * k + 1] = s0 - s2; q[4 * k + 2] = s1 - s3; q[4 * k + 3] = s1 + s3; }
            for (k = 0; k < 4; k++) { int s0 = q[k] + q[4 + k], s1 = q[k] - q[4 + k], s2 = q[8 + k] + q[12 + k], s3 = q[8 + k] - q[12 + k]; q[k] = s0 + s2; q[4 + k] = s0 - s2; q[8 + k] = s1 - s3; q[12 + k] = s1 + s3; }
            for (z = 0; z < 16; z++) { a = by[z] * 4 + bx[z]; b = (q[a] * f + 2) >> 2; *o++ = 16 * z | (u32)b << 16; }
            d->c.out = o; memset(q, 0, 32);
        }
    }
    for (z = 0; z < 16; z++) {
        int i, n; if (!(cbp >> (z >> 2) & 1)) { i = 8 * (by[z] + 1) + bx[z] + 1; g[i] = g[i + 1] = g[i + 8] = g[i + 9] = 0; z += 3; continue; }
        i = 8 * (by[z] + 1) + bx[z] + 1; n = vblock(d, VN(g, i), 16 - i16, tab, 16 * z, &one); g[i] = n;
        if (n) { nz |= 1 << (by[z] * 4 + bx[z]); dcz |= one << z; N[by[z] * 4 + bx[z]] = n; }
    }
    m->nz = nz; m->dcz = i16 ? 0 : dcz;
}
NI void vchroma(H264 *d, int cbp) {
    MB *m = d->m; u8 *N = d->nc[d->mx] + 16, *L = N - 24; int k, i, one, all = 0;
    if (cbp & 0x30) for (k = 0; k < 2; k++) {
        u32 *o = d->c.out, *q;
        if (vblock(d, -1, 4, plain2, 0, &one)) {
            int c[4] = {0, 0, 0, 0}, f = d->dqdc[d->qpc[k][m->qp]], x, y, z, w; m->dc |= 2 << k;
            for (q = o; q < d->c.out; q++) c[*q & 3] = (s32)*q >> 16;
            x = c[0] + c[1]; y = c[0] - c[1]; z = c[2] + c[3]; w = c[2] - c[3];
            o[0] = (256 + 64 * k) | (u32)((x + z) * f >> 1) << 16; o[1] = (272 + 64 * k) | (u32)((y + w) * f >> 1) << 16; o[2] = (288 + 64 * k) | (u32)((x - z) * f >> 1) << 16; o[3] = (304 + 64 * k) | (u32)((y - w) * f >> 1) << 16; d->c.out = o + 4;
        }
    }
    for (k = 0; k < 2; k++, N += 4, L += 4) {
        int b0 = d->B->type == 255 ? 64 : N[2], b1 = d->B->type == 255 ? 64 : N[3], a0 = d->A->type == 255 ? 64 : L[1], a1 = d->A->type == 255 ? 64 : L[3];
        *(u32 *)N = 0; if (!(cbp & 0x20)) continue;
        for (i = 0; i < 4; i++) {
            int n = (i & 1 ? N[i - 1] : i ? a1 : a0) + (i & 2 ? N[i - 2] : i ? b1 : b0); n = n < 64 ? (n + 1) >> 1 : n & 31;
            n = vblock(d, n, 15, d->dq4[d->qpc[k][m->qp]] + 1, 256 + 64 * k + 16 * i, &one); N[i] = n; if (n) all |= 1 << (4 * k + i);
        }
    }
    m->nzc = all;
}
IL void vqp(H264 *d) { int v = vse(d); if (v < -26 || v > 25) d->vbad = 1; else d->qp = (d->qp + v + 52) % 52; d->m->qp = d->qp; }
NI int vcpm(H264 *d) { u32 v = vue(d); if (v > 3) { d->vbad = 1; v = 0; } return v; }
NI void vnone(H264 *d) { u32 *n = (u32 *)d->nc[d->mx]; n[0] = n[1] = n[2] = n[3] = n[4] = n[5] = 0; }

NI int vintra(H264 *d, u32 im) {
    MB *m = d->m; MBX *X = d->mbx + d->k; int i;
    if (im > 25) return -51;
    *(u32 *)m->refi = *(u32 *)m->refb = 0xffffffff; m->one = 0; m->im = im;
    if (im == 25) {
        int p = (d->hbit + 7) >> 3; if (p + 384 > d->hlen) return -52;
        m->type = T_PCM; m->qp = 0; m->cbp = 0x2f; m->nz = 0xffff; m->nzc = 0xff; m->dc = 7; X->mv[0] = p; d->hbit = 8 * (p + 384); memset(d->nc[d->mx], 16, 24); return 0;
    }
    if (!im) {
        s8 *md = X->md; u32 c; m->type = T_I4;
        for (i = 0; i < 16; i++) {
            int x = bx[i], y = by[i], a, b, p; u32 v;
            a = x ? md[y * 4 + x - 1] : d->A->type == 255 ? -1 : d->A->type == T_I4 ? d->mbx[d->A - d->mb].md[4 * y + 3] : 2;
            b = y ? md[y * 4 + x - 4] : d->B->type == 255 ? -1 : d->B->type == T_I4 ? d->mbx[d->B - d->mb].md[12 + x] : 2;
            p = a < 0 || b < 0 ? 2 : a < b ? a : b; v = vpeek(d);
            if (v >> 31) d->hbit++; else { int r = v >> 28; d->hbit += 4; p = r + (r >= p); }
            md[y * 4 + x] = p;
        }
        m->cpm = vcpm(d); c = vue(d); if (c > 47) return -53; m->cbp = vcbp[1][c]; if (m->cbp) vqp(d);
        vluma(d, m->cbp, 0);
    } else {
        m->type = T_I16; m->cbp = (im >= 13 ? 15 : 0) | ((im - 1) >> 2) % 3 << 4; m->cpm = vcpm(d); vqp(d);
        vluma(d, m->cbp, 1);
    }
    vchroma(d, m->cbp); return 0;
}
/* as part(), with the difference read here */
NI void vpart(H264 *d, int x, int y, int w, int h, int ref, int shape) {
    int o = 8 * (y + 1) + x + 1, i, j; u32 *v = d->mvc + o, p; s8 *r = d->rfc + o;
    int ra = r[-1], rb = r[-8], rc = r[w - 8]; u32 c = v[w - 8];
    if (rc == -2) { rc = r[-9]; c = v[-9]; }
    if (shape == 1 && y == 0 && rb == ref) p = v[-8]; else if (shape == 1 && y && ra == ref) p = v[-1];
    else if (shape == 2 && x == 0 && ra == ref) p = v[-1]; else if (shape == 2 && x && rc == ref) p = c;
    else p = medmv(ref, ra, v[-1], rb, v[-8], rc, c);
    i = vse(d); j = vse(d); p = PK((s16)p + i, ((s32)p >> 16) + j);
    for (j = 0; j < h; j++, v += 8, r += 8) for (i = 0; i < w; i++) { v[i] = p; r[i] = ref; d->mbx[d->k].mv[(y + j) * 4 + x + i] = p; }
}
IL int vref(H264 *d) { u32 v = d->nref == 2 ? !vbit(d) : vue(d); return v > 31 ? 32 : (int)v; }
IL void vclear(H264 *d) {
    MB *m = d->m; ((u32 *)m)[0] = (u32)d->slice << 8 | 1u << 16; ((u32 *)m)[1] = 0; ((u32 *)m)[2] = (u32)d->qp << 16 | (u32)d->dbf << 24; ((u32 *)m)[3] = 0;
}
IL void vskip(H264 *d) {
    MB *m = d->m; const MB *A = d->A, *B = d->B; u32 v = 0; vclear(d); vnone(d);
    *(u32 *)m->refi = 0; *(u32 *)m->refb = d->rb0;
    if (A->type != 255 && B->type != 255 && !(A->refi[1] == 0 && mvof(d, A, 3) == 0) && !(B->refi[2] == 0 && mvof(d, B, 12) == 0)) v = pred16(d, 0);
    m->mv0 = v;
}
NI int vread(H264 *d) {
    MB *m = d->m; u32 t; int i, j; s8 r[4] = {0, 0, 0, 0};
    vclear(d); t = vue(d); if (d->vbad) return -50;
    if (!d->isP) return vintra(d, t);
    if (t > 4) return vintra(d, t - 5);
    if (t == 0) {
        u32 p; if (d->nref > 1) r[0] = r[1] = r[2] = r[3] = vref(d); if (r[0] >= d->nref) return -20;
        m->type = T_P16; p = pred16(d, r[0]); i = vse(d); j = vse(d); m->mv0 = PK((s16)p + i, ((s32)p >> 16) + j);
    } else {
        m->type = t == 1 ? T_P168 : t == 2 ? T_P816 : T_P88; fillmv(d); m->one = 0;
        if (t > 2) {
            u32 s[4]; for (i = 0; i < 4; i++) { s[i] = vue(d); if (s[i] > 3) return -54; if (s[i]) m->sub = 1; }
            if (d->nref > 1 && t == 3) for (i = 0; i < 4; i++) r[i] = vref(d);
            for (i = 0; i < 4; i++) {
                int x = (i & 1) * 2, y = (i >> 1) * 2; if (r[i] >= d->nref) return -20;
                if (s[i] == 0) vpart(d, x, y, 2, 2, r[i], 0); else if (s[i] == 1) { vpart(d, x, y, 2, 1, r[i], 0); vpart(d, x, y + 1, 2, 1, r[i], 0); }
                else if (s[i] == 2) { vpart(d, x, y, 1, 2, r[i], 0); vpart(d, x + 1, y, 1, 2, r[i], 0); } else for (j = 0; j < 4; j++) vpart(d, x + (j & 1), y + (j >> 1), 1, 1, r[i], 0);
            }
        } else {
            int a, b = 0; a = d->nref > 1 ? vref(d) : 0; if (d->nref > 1) b = vref(d); if (a >= d->nref || b >= d->nref) return -20;
            if (t == 1) { r[0] = r[1] = a; r[2] = r[3] = b; vpart(d, 0, 0, 4, 2, a, 1); vpart(d, 0, 2, 4, 2, b, 1); }
            else { r[0] = r[2] = a; r[1] = r[3] = b; vpart(d, 0, 0, 2, 4, a, 2); vpart(d, 2, 0, 2, 4, b, 2); }
        }
    }
    for (i = 0; i < 4; i++) { m->refi[i] = r[i]; m->refb[i] = d->list[r[i]] - d->b; }
    t = vue(d); if (t > 47) return -53; m->cbp = vcbp[0][t];
    if (!m->cbp) { vnone(d); return 0; }
    vqp(d); vluma(d, m->cbp, 0); vchroma(d, m->cbp); return 0;
}
/* all macroblocks of a slice, as blocks() does it. Here a picture may have several slices, whatever h264_single says */
NI int vblocks(H264 *d, int first) {
    int k, r, run = -1, last = d->hlen * 8 - 1; if (d->hlen < 1) return -50;
    while (!(d->h[last >> 3] >> (7 - (last & 7)) & 1)) last--;                       /* the stop bit; hlen ends with a byte that is not 0 */
    d->nf = 0; d->vbad = 0; d->my = first / d->W; d->mx = first % d->W; d->c.out = d->co0; r = first;
    for (k = first; k < d->total; ) {
        MB *m = d->mb + k; u32 *co = d->c.out; int end, e = 0;
        d->k = k; d->m = m; d->A = d->mx && AV(m - 1) ? m - 1 : &mbnone; d->B = d->my && AV(m - d->W) ? m - d->W : &mbnone;
        if (d->isP && run < 0) { u32 n = vue(d); if (d->vbad || n > (u32)(d->total - k)) { e = -55; n = 0; } run = n; }
        if (e < 0) ; else if (d->isP && run > 0) { vskip(d); end = !--run && d->hbit >= last; if (!run && !end) run = 0; else if (!run) run = -1; }
        else { e = vread(d); run = -1; end = d->hbit >= last; }
        if (e >= 0 && (d->vbad || d->hbit > last)) e = -50;
        if (e >= 0 && !end && k + 1 == d->total) e = -56;
        if (e < 0) {
            if (!d->isP) return e;
            rest(d, k, co); m->nco = 0; k = d->total; d->mx = r % d->W; d->my = r / d->W; draw(d, r, k); d->mended++; break;     /* the rest from the picture before */
        }
        m->nco = d->c.out - co; d->done++; k++; d->mx++;
        if (d->mx == d->W) { d->mx = 0; d->my++; }
        if (end || (!d->mx && !(d->my % BATCH)) || k == d->total) {
            int x = d->mx, y = d->my; d->mx = r % d->W; d->my = r / d->W; draw(d, r, k); r = k; d->mx = x; d->my = y; d->c.out = d->co0;
        }
        if (end) break;
    }
    if (d->nf) filter(d);
    return k;
}
