/* Small H.264 decoder in plain C, made for the stream of a Carlinkit CarPlay dongle and a 32 bit MIPS processor. Pictures up to 800 pixels wide.
 * Handles: Constrained Baseline, Main and High without B pictures, CABAC only, frame pictures, 4:2:0, 8 bit, any number of
 * slices in order, short and long term references, 8x8 transform. No scaling lists, no weighted prediction, no CAVLC. */
#ifndef H264SW_H
#define H264SW_H
typedef struct H264 H264;
typedef struct {
    unsigned char *y, *u, *v; int stride, cstride, w, h;         /* planes start on a cache line, strides are whole cache lines */
    volatile int hold;                                           /* above 0: someone still reads this picture, do not decode into it (count it with Interlocked calls) */
    unsigned user;                                               /* free for the caller */
} H264Pic;
unsigned h264_need(int w, int h);                                /* bytes of memory needed for pictures up to w x h */
H264 *h264_open(void *mem, int w, int h);                        /* mem must be 32 byte aligned */
int h264_nal(H264 *d, const unsigned char *nal, int len);        /* one NAL unit without start code: 1 = picture finished, 0 = go on, < 0 = error. 4 KB behind it must be readable: a damaged stream can send us there */
const H264Pic *h264_pic(H264 *d);                                /* the finished picture, stays valid until the next one is finished, longer while hold is above 0 */
unsigned h264_mended(H264 *d);                                   /* pictures whose end was damaged and taken from the picture before */
void h264_single(H264 *d);                                       /* every picture is one slice (the ones of a CarPlay dongle are): a slice that ends early is damaged */
const unsigned *h264_ids(H264 *d);                               /* four numbers per 16x16 block of that picture (y, cb, cr, unused): same number as before = same pixels */
#endif
