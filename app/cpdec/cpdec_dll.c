/* cpdec_dll.c - exports of cpdec.dll. Built by clang (build.sh), not by eVC4.
 * Freestanding: the only imports are what the decoder itself needs. */
#include "h264sw.h"
#include "yuv565.h"
#include "picsum.h"
#include "rects.h"

#define CPDEC_ABI 5             /* keep in step with cpdec.h */

typedef struct {                /* in front of the decoder's memory */
    H264 *d;
    const void *dst; int stride, w, h;      /* the bitmap "seen" describes */
    int  all;                               /* an IDR came: its numbers may have started over */
    unsigned seen[1];                       /* 3 numbers per 16x16 block, as last drawn into dst */
} Dec;

static unsigned head(int w, int h)
{
    return (sizeof(Dec) + 12u * (unsigned)((w + 15) >> 4) * (unsigned)((h + 15) >> 4) + 31) & ~31u;
}

int DllEntry(void *inst, unsigned why, void *res) { (void)inst; (void)why; (void)res; return 1; }

int cpdec_abi(void) { return CPDEC_ABI; }
unsigned cpdec_need(int w, int h) { return head(w, h) + h264_need(w, h); }

void *cpdec_open(void *mem, int w, int h) {
    Dec *c = (Dec *)mem;
    if (!mem || ((unsigned long)mem & 31)) return 0;
    c->d = h264_open((char *)mem + head(w, h), w, h);
    if (!c->d) return 0;
    c->dst = 0; c->stride = 0; c->w = w; c->h = h; c->all = 1;
    h264_single(c->d); y2r_init();
    return c;
}

int cpdec_decode(void *v, const unsigned char *p, int n) {
    Dec *c = (Dec *)v; int i, s = -1, pics = 0, errs = 0;
    for (i = 0; i <= n; i++) {
        if (i < n && !(i + 3 <= n && !p[i] && !p[i + 1] && p[i + 2] == 1)) continue;
        if (s >= 0) {
            int e = i, r;
            while (e > s && !p[e - 1]) e--;             /* zero bytes in front of the next start code */
            if (e > s) {
                if ((p[s] & 31) == 5 || (p[s] & 31) == 7) c->all = 1;
                r = h264_nal(c->d, p + s, e - s);
                if (r < 0) errs++; else pics += r;
            }
        }
        if (i == n) break;
        s = i + 3; i += 2;
    }
    return pics ? pics : -errs;
}

int cpdec_size(void *v) {
    const H264Pic *p = h264_pic(((Dec *)v)->d);
    return p ? p->w << 16 | p->h : 0;
}

/* Colour conversion costs more than decoding on this unit, so only blocks whose pixels differ from what is already in
 * dst are converted. dst must not be drawn on by anyone else. box: see cpdec.h. */
int cpdec_update(void *v, void *dst, int stride, int *box) {
    Dec *c = (Dec *)v; const H264Pic *p = h264_pic(c->d); const unsigned *id = h264_ids(c->d);
    unsigned *s = c->seen; int x, y, bw, bh, n = 0, blocks = 0, all;
    box[4 * RMAX] = 0;
    if (!p || p->w > c->w || p->h > c->h) return -1;
    bw = (p->w + 15) >> 4; bh = (p->h + 15) >> 4;
    all = c->all || c->dst != dst || c->stride != stride;
    c->all = 0; c->dst = dst; c->stride = stride;
    for (y = 0; y < bh; y++) {
        int from = -1, to = 0;
        for (x = 0; x < bw; x++, id += 4, s += 3) {
            if (!all && s[0] == id[0] && s[1] == id[1] && s[2] == id[2]) continue;
            s[0] = id[0]; s[1] = id[1]; s[2] = id[2];
            y2r_block(p, x, y, dst, stride); blocks++;
            if (from >= 0 && x - to > RWASTE) { n = rects_add(box, n, from, to, y); from = -1; }
            if (from < 0) from = x;
            to = x + 1;
        }
        if (from >= 0) n = rects_add(box, n, from, to, y);
    }
    for (x = 0; x < n; x++) {
        int *b = box + 4 * x;
        b[0] <<= 4; b[1] <<= 4; b[2] <<= 4; b[3] <<= 4;
        if (b[2] > p->w) b[2] = p->w;
        if (b[3] > p->h) b[3] = p->h;
    }
    box[4 * RMAX] = blocks;
    return n;
}

void cpdec_forget(void *v) { ((Dec *)v)->all = 1; }

const H264Pic *cpdec_pic(void *v) { return h264_pic(((Dec *)v)->d); }

unsigned cpdec_sum(void *v, unsigned seed) {
    const H264Pic *p = h264_pic(((Dec *)v)->d);
    return p ? picsum(seed, p) : seed;
}

int cpdec_mended(void *v) { return (int)h264_mended(((Dec *)v)->d); }
