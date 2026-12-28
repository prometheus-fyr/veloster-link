/*
 * cpvid.exe - on-unit DirectShow H.264 render PROBE (dongle-free screen-core test).
 *
 * Runs as a normal app via the CE Explorer (the unit engineering file-explorer -> \MD\cpvid.exe).
 * It builds a DirectShow filter graph with RenderFile() on a sample video found on the USB (\MD),
 * logs every HRESULT and the filters quartz picked (i.e. WHICH H.264 decoder + renderer the unit
 * uses), and renders the video into a fullscreen window. This validates the on-unit decode+render
 * path BEFORE we feed the CarlinKit dongle's H.264 stream into the same graph (later the file
 * source is replaced by a custom push source fed from the UWD USB pipe).
 *
 * Put a sample on the USB root as one of: test.ts / test.mpg / test.mp4 / test.avi / test.h264.
 * Prefer an H.264-in-TS or -MP4 to exercise the real decoder; a plain MPEG also confirms the
 * renderer path works even if H.264 container parsing is the blocker.
 *
 * Standalone (NOT the flashed cpview citizen). Touches no slot/kronos - pure user-mode DShow.
 * Build: clmips + link ole32.lib oleaut32.lib uuid.lib coredll.lib corelibc.lib (GUIDs defined
 * locally, so strmiids.lib is not needed; quartz is loaded at runtime via CoCreateInstance).
 */
#define COBJMACROS
#include <windows.h>
#include <objbase.h>
#include <strmif.h>    /* IGraphBuilder, IFilterGraph, IBaseFilter, IEnumFilters, FILTER_INFO */
#include <control.h>   /* IVideoWindow, IMediaControl, OAHWND  (dshow.h is avoided: it drags the
                          C++ DirectShow base-class headers which don't compile as C) */

/* Standard DirectShow GUIDs (stable values) - defined locally to avoid strmiids.lib. */
static const GUID CLSID_FilterGraph_ = {0xe436ebb3,0x524f,0x11ce,{0x9f,0x53,0x00,0x20,0xaf,0x0b,0xa7,0x70}};
static const GUID IID_IGraphBuilder_ = {0x56a868a9,0x0ad4,0x11ce,{0xb0,0x3a,0x00,0x20,0xaf,0x0b,0xa7,0x70}};
static const GUID IID_IMediaControl_ = {0x56a868b1,0x0ad4,0x11ce,{0xb0,0x3a,0x00,0x20,0xaf,0x0b,0xa7,0x70}};
static const GUID IID_IVideoWindow_  = {0x56a868b4,0x0ad4,0x11ce,{0xb0,0x3a,0x00,0x20,0xaf,0x0b,0xa7,0x70}};

static HANDLE g_log = INVALID_HANDLE_VALUE;
static void LG(const WCHAR *fmt, ...)
{
    WCHAR b[512]; DWORD n, w; va_list ap;
    va_start(ap, fmt); wvsprintf(b, fmt, ap); va_end(ap);
    n = lstrlen(b);
    if (g_log != INVALID_HANDLE_VALUE) { WriteFile(g_log, b, n * sizeof(WCHAR), &w, NULL); FlushFileBuffers(g_log); }
}
static void openLog(void)
{
    g_log = CreateFile(L"\\MD\\cpvid_log.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (g_log == INVALID_HANDLE_VALUE)
        g_log = CreateFile(L"\\Storage Card\\cpvid_log.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

static const WCHAR *g_samples[] = {
    L"\\MD\\test.ts", L"\\MD\\test.mpg", L"\\MD\\test.mp4", L"\\MD\\test.avi",
    L"\\MD\\test.m2ts", L"\\MD\\test.h264", L"\\MD\\test.264", L"\\MD\\sample.ts", NULL
};

static IGraphBuilder *g_graph = NULL;
static IMediaControl *g_mc = NULL;
static IVideoWindow  *g_vw = NULL;

static void logFilters(void)
{
    IEnumFilters *e = NULL; IBaseFilter *f = NULL; ULONG got = 0;
    if (FAILED(IFilterGraph_EnumFilters((IFilterGraph *)g_graph, &e)) || !e) { LG(L"  (EnumFilters failed)\r\n"); return; }
    while (IEnumFilters_Next(e, 1, &f, &got) == S_OK && f) {
        FILTER_INFO fi;
        if (SUCCEEDED(IBaseFilter_QueryFilterInfo(f, &fi))) {
            LG(L"  filter: %s\r\n", fi.achName);
            if (fi.pGraph) IFilterGraph_Release(fi.pGraph);
        }
        IBaseFilter_Release(f); f = NULL;
    }
    IEnumFilters_Release(e);
}

static LRESULT CALLBACK WP(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_LBUTTONDBLCLK) { PostQuitMessage(0); return 0; }
    if (m == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT rc, r; HBRUSH b; HPEN pen, oldp; WCHAR t[64];
        GetClientRect(h, &rc);
        /* BRIGHT magenta fill (not black) so the window's true extent / any letterbox is obvious,
         * + a 3px yellow border on the exact client edge + the measured size printed on-screen.
         * When a video actually renders, the IVideoWindow child covers this; seeing magenta instead
         * means no video rendered (read cpvid_log.txt for the RenderFile HRESULT). */
        b = CreateSolidBrush(RGB(255, 0, 255)); FillRect(dc, &rc, b); DeleteObject(b);
        pen = CreatePen(PS_SOLID, 3, RGB(255, 255, 0)); oldp = SelectObject(dc, pen);
        SelectObject(dc, GetStockObject(NULL_BRUSH));
        Rectangle(dc, 0, 0, rc.right, rc.bottom);
        SelectObject(dc, oldp); DeleteObject(pen);
        wsprintf(t, L"cpvid  client %d x %d", rc.right, rc.bottom);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(0, 0, 0));
        r = rc; DrawText(dc, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        EndPaint(h, &ps); return 0;
    }
    return DefWindowProc(h, m, wp, lp);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPWSTR cmd, int show)
{
    WNDCLASS wc; HWND h; MSG msg; int cx, cy, i; HRESULT hr; const WCHAR *path = NULL;
    (void)hp; (void)cmd; (void)show;

    openLog();
    LG(L"cpvid DShow probe start\r\n");

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = WP; wc.hInstance = hi;
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = L"CPVID";
    RegisterClass(&wc);
    cx = GetSystemMetrics(SM_CXSCREEN); cy = GetSystemMetrics(SM_CYSCREEN);
    h = CreateWindowEx(WS_EX_TOPMOST, L"CPVID", L"CPVID", WS_POPUP | WS_VISIBLE, 0, 0, cx, cy, NULL, NULL, hi, NULL);
    ShowWindow(h, SW_SHOW); UpdateWindow(h);
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    LG(L"window %dx%d\r\n", cx, cy);

    /* CE's minimal COM rejects STA: CoInitializeEx(APARTMENTTHREADED) -> E_INVALIDARG (0x80070057),
     * which left COM uninitialized so CoCreateInstance returned CO_E_NOTINITIALIZED (0x800401F0) -
     * NOT "quartz missing". Use MTA (the mode CE DShow uses: nike_dvd runs MTA), plain CoInitialize
     * (CE's ole32 has no plain CoInitialize import - CoInitializeEx only). */
    hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    LG(L"CoInitializeEx(MTA) hr=0x%08X\r\n", (DWORD)hr);

    /* Try RenderFile on EACH sample present on \MD, recreating a clean graph per attempt, until
     * one succeeds -> one run maps the whole decode capability (which containers/codecs work). */
    for (i = 0; g_samples[i]; i++) {
        HANDLE t = CreateFile(g_samples[i], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (t == INVALID_HANDLE_VALUE) continue;
        CloseHandle(t);
        hr = CoCreateInstance(&CLSID_FilterGraph_, NULL, CLSCTX_INPROC_SERVER, &IID_IGraphBuilder_, (void **)&g_graph);
        if (FAILED(hr) || !g_graph) { LG(L"CoCreateInstance(FilterGraph) hr=0x%08X -> quartz missing? abort\r\n", (DWORD)hr); goto pump; }
        LG(L"trying %s ...\r\n", g_samples[i]);
        hr = IGraphBuilder_RenderFile(g_graph, g_samples[i], NULL);
        LG(L"  RenderFile hr=0x%08X\r\n", (DWORD)hr);
        LG(L"  -- filters in graph --\r\n"); logFilters();
        if (SUCCEEDED(hr)) { path = g_samples[i]; break; }
        IGraphBuilder_Release(g_graph); g_graph = NULL;   /* failed: drop partial graph, try next */
    }
    if (!path || !g_graph) {
        LG(L"nothing rendered (add test.ts / test.mp4 / test.avi / test.mpg to \\MD). done.\r\n");
        goto pump;
    }
    LG(L"RENDERED via %s\r\n", path);

    if (SUCCEEDED(IGraphBuilder_QueryInterface(g_graph, &IID_IVideoWindow_, (void **)&g_vw)) && g_vw) {
        IVideoWindow_put_Owner(g_vw, (OAHWND)h);
        IVideoWindow_put_WindowStyle(g_vw, WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN);
        IVideoWindow_SetWindowPosition(g_vw, 0, 0, cx, cy);
        IVideoWindow_put_Visible(g_vw, -1);
        LG(L"IVideoWindow attached (fullscreen child)\r\n");
    } else {
        LG(L"no IVideoWindow (audio-only, or overlay/VMR path not via IVideoWindow)\r\n");
    }

    if (SUCCEEDED(IGraphBuilder_QueryInterface(g_graph, &IID_IMediaControl_, (void **)&g_mc)) && g_mc) {
        hr = IMediaControl_Run(g_mc);
        LG(L"IMediaControl::Run hr=0x%08X  <- if video shows now, on-unit decode+render WORKS\r\n", (DWORD)hr);
    } else {
        LG(L"no IMediaControl\r\n");
    }

pump:
    LG(L"entering message loop (double-tap to exit)\r\n");
    while (GetMessage(&msg, NULL, 0, 0)) { TranslateMessage(&msg); DispatchMessage(&msg); }

    if (g_mc) { IMediaControl_Stop(g_mc); IMediaControl_Release(g_mc); }
    if (g_vw) { IVideoWindow_put_Visible(g_vw, 0); IVideoWindow_put_Owner(g_vw, (OAHWND)NULL); IVideoWindow_Release(g_vw); }
    if (g_graph) IGraphBuilder_Release(g_graph);
    CoUninitialize();
    LG(L"exit\r\n");
    if (g_log != INVALID_HANDLE_VALUE) { FlushFileBuffers(g_log); CloseHandle(g_log); }
    return 0;
}
