/* cpvideo.c - see cpvideo.h. */
#include <windows.h>
#include <objbase.h>
#include "cpvideo.h"
#include "cppush.h"
#include "cplog.h"
#include "../cpdec/cpdec_load.h"

#define QBYTES   (1024 * 1024)
#define QSLOTS   64
#define KEY_MS   1000                   /* do not ask for key pictures more often than this */

static struct { int off, len, key, old; } g_q[QSLOTS];
static unsigned char *g_buf;            /* QBYTES + CPDEC_PAD */
static int   g_qr, g_qn, g_head;        /* first slot, number of slots, next free byte */
static int   g_waitKey = 1;             /* pictures are useless until the next IDR */
static CRITICAL_SECTION g_qLock;        /* the queue */
static CRITICAL_SECTION g_dLock;        /* the bitmap, between the worker and WM_PAINT */
static HANDLE g_ev;
static HWND  g_wnd;
static int   g_w, g_h, g_ready;
static void (*g_needKey)(void);
static DWORD g_keyAsked;
static int   g_asked;
static volatile LONG g_show, g_reset, g_pic;     /* g_pic: the bitmap holds a picture of this session */

static cpdec_api_t g_api;
static void *g_dec;                     /* software decoder, NULL = hardware */
static HDC   g_mdc;
static HBITMAP g_bmp;
static void *g_bits;
static int   g_stride;
static int   g_whole = 1;               /* the window lacks more than the last change: copy everything (g_dLock) */
static DWORD g_wholeAt;

static void askKey(void)
{
    DWORD now = GetTickCount();
    if (g_asked && now - g_keyAsked < KEY_MS) return;
    g_asked = 1; g_keyAsked = now;
    if (g_needKey) g_needKey();
}

/* does this picture stand on its own (IDR slice inside)? */
static int isKey(const unsigned char *p, int n)
{
    int i;
    for (i = 0; i + 3 < n; i++)
        if (!p[i] && !p[i + 1] && p[i + 2] == 1) {
            int t = p[i + 3] & 31;
            if (t == 5) return 1;
            if (t == 1) return 0;
            i += 3;
        }
    return 0;
}

/* room for len bytes in one piece, -1 = full. Call with g_qLock held */
static int place(int len)
{
    int tail;
    if (len > QBYTES || g_qn == QSLOTS) return -1;
    if (!g_qn) return 0;
    tail = g_q[g_qr].off;
    if (g_head > tail) {
        if (QBYTES - g_head >= len) return g_head;
        return tail >= len ? 0 : -1;
    }
    return tail - g_head >= len ? g_head : -1;       /* wrapped; head == tail means full */
}

void cpvideo_frame(const unsigned char *d, int len)
{
    int key, at, ask = 0;
    if (!g_ready || len <= 0) return;
    key = isKey(d, len);
    EnterCriticalSection(&g_qLock);
    if (g_waitKey && !key) ask = 1;
    else if ((at = place(len)) < 0) { g_waitKey = 1; ask = 1; }   /* decoder is too slow: start over at the next IDR */
    else {
        int s = (g_qr + g_qn) % QSLOTS;
        memcpy(g_buf + at, d, len);
        g_q[s].off = at; g_q[s].len = len; g_q[s].key = key; g_q[s].old = 0;
        g_head = at + len; g_qn++; g_waitKey = 0;
    }
    LeaveCriticalSection(&g_qLock);
    if (ask) askKey(); else SetEvent(g_ev);
}

void cpvideo_reset(void)
{
    if (!g_ready) return;
    EnterCriticalSection(&g_qLock);
    /* the slot at the front may be in use by the worker: it stays until the worker lets go of it */
    if (g_qn > 1) { g_qn = 1; g_head = g_q[g_qr].off + g_q[g_qr].len; }
    if (g_qn) g_q[g_qr].old = 1;
    g_waitKey = 1;
    InterlockedExchange((LPLONG)&g_reset, 1);
    LeaveCriticalSection(&g_qLock);
    EnterCriticalSection(&g_dLock);
    InterlockedExchange((LPLONG)&g_pic, 0); g_whole = 1;
    LeaveCriticalSection(&g_dLock);
    SetEvent(g_ev);
}

void cpvideo_show(int on)
{
    if (!g_ready) return;
    EnterCriticalSection(&g_dLock);
    InterlockedExchange((LPLONG)&g_show, on); g_whole = 1;
    LeaveCriticalSection(&g_dLock);
    SetEvent(g_ev);
}

int cpvideo_paint(HDC dc)
{
    int ok = 0;
    if (!g_ready || !g_dec) return 0;
    EnterCriticalSection(&g_dLock);
    if (g_pic) { BitBlt(dc, 0, 0, g_w, g_h, g_mdc, 0, 0, SRCCOPY); ok = 1; }
    LeaveCriticalSection(&g_dLock);
    return ok;
}

static void draw(void)
{
    HDC dc; int b[4], n; DWORD now;
    EnterCriticalSection(&g_dLock);
    if (g_api.size(g_dec) == ((g_w << 16) | g_h) && (n = g_api.update(g_dec, g_bits, g_stride, b)) >= 0) {
        if (!g_reset) InterlockedExchange((LPLONG)&g_pic, 1);
        if (g_show && g_pic) {
            /* only what changed; everything once a second in case something else drew on the screen */
            now = GetTickCount();
            if (g_whole || now - g_wholeAt >= 1000) { b[0] = b[1] = 0; b[2] = g_w; b[3] = g_h; n = 1; }
            dc = n ? GetDC(g_wnd) : NULL;
            if (dc) {
                if (b[2] - b[0] == g_w && b[3] - b[1] == g_h) { g_whole = 0; g_wholeAt = now; }
                BitBlt(dc, b[0], b[1], b[2] - b[0], b[3] - b[1], g_mdc, b[0], b[1], SRCCOPY);
                ReleaseDC(g_wnd, dc);
            }
        } else g_whole = 1;
    }
    LeaveCriticalSection(&g_dLock);
}

static DWORD WINAPI worker(LPVOID arg)
{
    int hwUp = 0, hwBad = 0, hwTried = 0, shown = -1, undrawn = 0;
    DWORD hwTry = 0, t0 = 0, n = 0, busy = 0;
    (void)arg;
    if (!g_dec) CoInitializeEx(NULL, COINIT_MULTITHREADED);
    for (;;) {
        int off = 0, len = 0, key = 0, more = 0, r = 0, resetNow, stale;
        WaitForSingleObject(g_ev, INFINITE);
        for (;;) {
            DWORD t;
            EnterCriticalSection(&g_qLock);
            resetNow = InterlockedExchange((LPLONG)&g_reset, 0);
            while (g_qn && g_q[g_qr].old)       /* left over from the session before */ { g_qr = (g_qr + 1) % QSLOTS; g_qn--; }
            if (g_qn) { off = g_q[g_qr].off; len = g_q[g_qr].len; key = g_q[g_qr].key; }
            more = g_qn;
            LeaveCriticalSection(&g_qLock);
            if (resetNow && !g_dec) { cppush_stop(); hwUp = 0; hwBad = 0; hwTried = 0; }
            if (!g_dec && hwUp && shown != g_show) { shown = g_show; cppush_show(shown); }
            if (!more) break;

            t = GetTickCount();
            if (g_dec) {
                r = g_api.decode(g_dec, g_buf + off, len);
                /* behind schedule: decode everything, but draw only every 4th picture until caught up */
                if (r > 0) { if (more > 2 && undrawn < 3) undrawn++; else { undrawn = 0; draw(); } }
            } else {
                r = -1;
                if (!hwUp && key && (!hwTried || t - hwTry > 5000)) {
                    hwTried = 1; hwTry = t;
                    hwUp = cppush_start(g_wnd, g_w, g_h) == 0; shown = 1; hwBad = 0;
                }
                if (hwUp) {
                    r = cppush_frame(g_buf + off, len, key);
                    hwBad = r < 0 ? hwBad + 1 : 0;
                    if (hwBad == 30) { cplog("cpvideo: hardware decoder keeps refusing, rebuilding"); cppush_stop(); hwUp = 0; }
                }
            }
            busy += GetTickCount() - t;
            if (!n++) t0 = t;
            if (n == 300) { cplog("cpvideo: 300 pictures in %u ms, decoder busy %u ms", (unsigned)(GetTickCount() - t0), (unsigned)busy); n = busy = 0; }

            EnterCriticalSection(&g_qLock);
            g_qr = (g_qr + 1) % QSLOTS; g_qn--;
            stale = g_reset;
            if (r < 0 && !stale && !g_dec) g_waitKey = 1;   /* the software decoder patches damage from the picture before */
            LeaveCriticalSection(&g_qLock);
            if (r < 0 && !stale) askKey();
        }
    }
}

static int exists(const WCHAR *p) { return GetFileAttributes(p) != 0xFFFFFFFF; }

int cpvideo_init(HWND wnd, int w, int h, void (*needKey)(void))
{
    struct { BITMAPINFOHEADER h; DWORD mask[3]; } bi; HDC dc; HANDLE t; int hw = 0;
    if (g_ready) return 0;
    g_wnd = wnd; g_w = w; g_h = h; g_needKey = needKey;
    g_buf = (unsigned char *)VirtualAlloc(NULL, QBYTES + CPDEC_PAD, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    g_ev = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (!g_buf || !g_ev) return -1;
    InitializeCriticalSection(&g_qLock); InitializeCriticalSection(&g_dLock);

    if (exists(L"\\MD\\cpview_hw.txt") || exists(L"\\Storage Card\\cpview_hw.txt")) hw = 1;
    else if (cpdec_load(&g_api)) {
        memset(&bi, 0, sizeof(bi));
        bi.h.biSize = sizeof(bi.h); bi.h.biWidth = w; bi.h.biHeight = -((h + 15) & ~15);  /* the decoder writes whole 16x16 blocks */
        bi.h.biPlanes = 1; bi.h.biBitCount = 16; bi.h.biCompression = BI_BITFIELDS;
        bi.mask[0] = 0xF800; bi.mask[1] = 0x07E0; bi.mask[2] = 0x001F;
        g_stride = (w * 2 + 3) & ~3;
        dc = GetDC(wnd);
        g_mdc = CreateCompatibleDC(dc);
        g_bmp = CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &g_bits, NULL, 0);
        ReleaseDC(wnd, dc);
        if (g_mdc && g_bmp && g_bits) { SelectObject(g_mdc, g_bmp); g_dec = cpdec_create(&g_api, w, h); }
    }
    cplog("cpvideo: %s", g_dec ? "software decoder" : hw ? "cpview_hw.txt -> hardware decoder" : "no decoder, no picture");
    if (!g_dec && !hw) return 1;
    t = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    if (!t) return -1;
    CloseHandle(t);
    g_ready = 1;
    return 0;
}
