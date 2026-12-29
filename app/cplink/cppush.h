/*
 * cppush - real DirectShow push source for the dongle's H.264 elementary stream.
 *
 * Builds a graph: [our push source filter] --(H264)--> Alchemy Video Decoder --> Alchemy Video
 * Renderer, by AddFilter(push) + IGraphBuilder::Render(push output pin) so quartz picks the decoder
 * and renderer itself (no hard-coded decoder). The renderer draws into `parent` (cpview's window).
 * cpvideo's worker thread calls cppush_frame() per access unit; the frame is delivered to the
 * connected decoder input pin via its IMemInputPin/IMemAllocator.
 *
 * All calls come from ONE thread (cpvideo's worker), which is in the COM MTA; the frame data is copied,
 * so the caller's buffer can be reused immediately. cppush_frame may block while the decoder is busy.
 */
#ifndef CPPUSH_H
#define CPPUSH_H
#include <windows.h>

/* 0 = ok, <0 = failed to build/run the graph */
int  cppush_start(HWND parent, int width, int height);
/* deliver one H.264 access unit. 0 = taken, <0 = not (no graph, too big, or the decoder refused it) */
int  cppush_frame(const unsigned char *h264, int len, int isKey);
void cppush_show(int on);                                /* the overlay does not follow our window by itself */
void cppush_stop(void);

#endif /* CPPUSH_H */
