/*
 * cpvideo - dongle video on our window.
 *   software  cpdec.dll (app/cpdec) decodes what a CarPlay dongle sends (High, 8x8 transform). The normal path.
 *             The chip turns the picture into RGB (cpite) in a layer of the display that changes as a whole
 *             (cplayer). Where that is not possible, or while the rear camera needs the converter (cprear):
 *             the processor draws into the screen (cpscreen) or the window. A file cpview_nolayer.txt on \MD at
 *             power-on leaves the chip out altogether.
 *   hardware  cppush -> Alchemy decoder + renderer. It does not decode the 8x8 transform (checked on
 *             the unit), so it is only used when a file cpview_hw.txt exists on \MD or \Storage Card,
 *             for experiments with plainer streams.
 * Pictures are queued and decoded on a thread of their own, so a slow picture does not hold up the
 * link thread (and with it the sound).
 */
#ifndef CPVIDEO_H
#define CPVIDEO_H
#include <windows.h>

/* needKey is called (from any thread) when only an IDR picture can get us going again */
int  cpvideo_init(HWND wnd, int w, int h, void (*needKey)(int late));     /* once; 0 = ok, 1 = no usable cpdec.dll (no picture), <0 = no memory */
void cpvideo_frame(const unsigned char *annexb, int len);             /* one picture; copied */
void cpvideo_prepare(void);     /* the phone is connecting: the first picture then shows about a second sooner */
void cpvideo_reset(void);          /* session over: drop everything, back to "no picture" */
void cpvideo_show(int on);         /* our window is shown / hidden (reverse gear!) */
int  cpvideo_paint(HDC dc);        /* WM_PAINT: 1 = drew the last picture, 0 = there is none */
#endif
