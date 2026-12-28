/*
 * cpushtest.exe - dongle-free check of unknown #2 (the Alchemy decoder's H.264 media type).
 *
 * Run from the CE Explorer (USB present). It builds the SAME DShow graph cpview uses for dongle
 * video - our push source -> IGraphBuilder::Render -> (whatever decoder/renderer quartz picks) - but
 * feeds NO frames. Render connecting the graph proves the decoder ACCEPTS our H.264 media type; the
 * cppush logging writes the result to \MD\cplink_log.txt:
 *     cppush: Render(pin) hr=0x00000000 (0=decoder+renderer connected)
 *     cppush: graph filters after Render:  Alchemy Video Decoder / Alchemy Video Renderer
 *     cppush: ReceiveConnection hr=0x00000000
 * If Render fails / no Alchemy decoder is listed, cppush.c fillMediaType() needs adjusting. No dongle
 * needed. Tap to exit. Build: clmips + link cppush.obj cplog.obj ole32 oleaut32 uuid coredll corelibc.
 */
#include <windows.h>
#include <objbase.h>
#include "cppush.h"

static LRESULT CALLBACK WP(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_LBUTTONDOWN || m == WM_TIMER) { PostQuitMessage(0); return 0; }
    return DefWindowProc(h, m, w, l);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPWSTR cmd, int show)
{
    WNDCLASS wc; HWND h; MSG msg; int cx, cy, rc;
    (void)hp; (void)cmd; (void)show;

    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = WP; wc.hInstance = hi;
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = L"CPUSHTEST";
    RegisterClass(&wc);
    cx = GetSystemMetrics(SM_CXSCREEN); cy = GetSystemMetrics(SM_CYSCREEN);
    h = CreateWindowEx(WS_EX_TOPMOST, L"CPUSHTEST", L"CPUSHTEST", WS_POPUP | WS_VISIBLE, 0, 0, cx, cy, NULL, NULL, hi, NULL);
    ShowWindow(h, SW_SHOW); UpdateWindow(h); SetForegroundWindow(h);

    rc = cppush_start(h, 800, 480);   /* logs Render hr + the connected graph filters to cplink_log.txt */
    (void)rc;

    SetTimer(h, 1, 20000, NULL);      /* auto-exit after 20 s; tap to exit sooner */
    while (GetMessage(&msg, NULL, 0, 0)) { TranslateMessage(&msg); DispatchMessage(&msg); }

    cppush_stop();
    CoUninitialize();
    return 0;
}
