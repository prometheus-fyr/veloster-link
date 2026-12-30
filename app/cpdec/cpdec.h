/* cpdec.h - software H.264 decoder DLL (cpdec.dll), plain C interface.
 *
 * The decoder itself is third_party/wince-carplay-starter/decoder (MIT, see the
 * LICENSE there). It needs clang (GNU C + MIPS32 assembly), which eVC4's linker
 * cannot take in, so it is a DLL of its own: app/cpdec/build.sh makes it and
 * cpdec_load.c finds it at run time. The DLL allocates nothing itself.
 *
 * Handles what a CarPlay dongle sends: High/Main CABAC, 8x8 transform, no B
 * pictures, up to 800x480. No CAVLC, so x264 "baseline" clips do NOT decode. */
#ifndef CPDEC_H
#define CPDEC_H

#define CPDEC_ABI  5            /* raised whenever a signature below changes */
#define CPDEC_PAD  4096         /* bytes that must stay readable behind the input */
#define CPDEC_RECTS 24          /* most rectangles update() returns */
#define CPDEC_BOX  (4 * CPDEC_RECTS + 1)

typedef struct {                /* the decoded picture itself, 4:2:0 in three planes */
    unsigned char *y, *u, *v; int stride, cstride, w, h;
    volatile LONG hold;         /* above 0: someone still reads it, the decoder keeps away (InterlockedIncrement / Decrement) */
} cpdec_pic_t;

typedef struct {
    int      (*abi)(void);
    unsigned (*need)(int w, int h);                 /* bytes of memory for open() */
    void    *(*open)(void *mem32, int w, int h);    /* mem32: 32 byte aligned */
    /* Annex-B data holding whole NAL units. Returns pictures finished (0..n) or
     * -(errors) when nothing came out and something was wrong. */
    int      (*decode)(void *d, const unsigned char *annexb, int len);
    int      (*size)(void *d);                      /* w<<16 | h of the last picture, 0 = none */
    /* Brings dst (the last picture, top-down RGB565) up to date: converts only the 16x16 blocks that changed since the
     * last call with the same dst, so nobody else may draw on it. box (CPDEC_BOX ints) = x0,y0,x1,y1 of each rectangle
     * that holds changes, its last number = blocks converted. Returns the number of rectangles, -1 = no picture. dst holds whole blocks: round its height up to 16. */
    int      (*update)(void *d, void *dst, int stride, int *box);
    void     (*forget)(void *d);                    /* the next update() converts everything: dst was drawn over */
    /* The last picture, for hardware that converts it. Changes no more, but its memory is used again two pictures later
     * unless hold is raised before the next decode(). At most two pictures held at a time. */
    cpdec_pic_t *(*pic)(void *d);
    unsigned (*sum)(void *d, unsigned seed);        /* checksum, same as "host" on a PC */
    int      (*mended)(void *d);                    /* pictures repaired so far */
} cpdec_api_t;

#define CPDEC_SUM_SEED 2166136261u
#endif
