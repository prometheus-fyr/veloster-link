/* yuv565.h: decoded picture to the screen's 16 bit colours, one 16x16 block at a time */
#ifndef YUV565_H
#define YUV565_H
#include "h264sw.h"
void y2r_init(void);
void y2r_block(const H264Pic *p, int bx, int by, void *dst, int dst_stride);   /* dst = top left corner of the whole picture */
#endif
