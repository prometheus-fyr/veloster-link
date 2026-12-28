/*
 * cppush - real DirectShow push source for the dongle's H.264 elementary stream.
 *
 * Builds a graph: [our push source filter] --(H264)--> Alchemy Video Decoder --> Alchemy Video
 * Renderer, by AddFilter(push) + IGraphBuilder::Render(push output pin) so quartz picks the decoder
 * and renderer itself (no hard-coded decoder). The renderer draws into `parent` (cpview's window).
 * cpview's on_video callback calls cppush_frame() per access unit; the frame is delivered to the
 * connected decoder input pin via its IMemInputPin/IMemAllocator.
 *
 * cppush_start/stop are called from the link thread; the frame data is copied, so the caller's
 * buffer can be reused immediately.
 */
#ifndef CPPUSH_H
#define CPPUSH_H
#include <windows.h>

int  cppush_start(HWND parent, int width, int height);   /* 0 = ok, <0 = failed to build/run graph */
void cppush_frame(const unsigned char *h264, int len);   /* deliver one H.264 access unit */
void cppush_stop(void);

#endif /* CPPUSH_H */
