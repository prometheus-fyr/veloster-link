/* cpvideo.c - see cpvideo.h. */
#include <windows.h>
#include <objbase.h>
#include "cpvideo.h"
#include "cppush.h"
#include "cpscreen.h"
#include "cpite.h"
#include "cplayer.h"
#include "cprear.h"
#include "cplog.h"
#include "cpcap.h"
#include "../cpdec/cpdec_load.h"

#define QBYTES   (1024 * 1024)
#define QSLOTS   64
#define KEY_MS   1000                   /* do not ask for key pictures more often than this */
#define LATE     250000                 /* us a picture may wait; then ask for a key picture, which lets us skip the queue */
#define LATE_MS  3000                   /* but not more often than this: a key picture is slow to decode itself */

static struct { int off, len, key, old; DWORD at; } g_q[QSLOTS];      /* at: when it came, cpite_us */
static unsigned char *g_buf;            /* QBYTES + CPDEC_PAD */
static int   g_qr, g_qn, g_head;        /* first slot, number of slots, next free byte */
static int   g_waitKey = 1;             /* pictures are useless until the next IDR */
static CRITICAL_SECTION g_qLock;        /* the queue */
static CRITICAL_SECTION g_dLock;        /* the bitmap, between the worker and WM_PAINT */
static HANDLE g_ev;
static HWND  g_wnd;
static int   g_w, g_h, g_ready;
static void (*g_needKey)(int late);     /* late: only to catch up, else there is no picture without */
static DWORD g_keyAsked;
static int   g_asked;
static int   g_skipped;                 /* pictures left out to catch up, for the log (g_qLock) */
static volatile LONG g_prep;            /* a picture comes in a moment: get everything ready, it takes about a second */
static volatile LONG g_show, g_reset, g_pic;     /* g_pic: the bitmap holds a picture of this session */

static cpdec_api_t g_api;
static int   g_soft;                    /* software decoder, 0 = hardware */
static void *g_dec, *g_own;             /* the decoder in use (worker only), the one in normal memory */
static HDC   g_mdc;
static HBITMAP g_bmp;
static void *g_bits;
static int   g_stride;
static int   g_whole = 1;               /* the window lacks more than the last change: copy everything (g_dLock) */
static DWORD g_wholeAt;
static int   g_direct;                  /* the screen memory can be drawn into (worker only) */
static int   g_stale = 1;               /* the bitmap does not hold the picture (g_dLock) */
static volatile LONG g_redraw;          /* the window wants the picture again */
static volatile LONG g_key;             /* the picture is in the layer, the window shows its key colour (g_dLock) */
static HBRUSH g_brush;                  /* of that colour */

static int exists(const WCHAR *p) { return GetFileAttributes(p) != 0xFFFFFFFF; }

static unsigned char g_cfg[256];        /* SPS and PPS that came without a picture (link thread) */
static int   g_cfgLen;

static void askKey(int late)
{
    DWORD now = GetTickCount();
    if (g_asked && now - g_keyAsked < KEY_MS) return;
    g_asked = 1; g_keyAsked = now;
    if (g_needKey) g_needKey(late);
}

/* does this picture stand on its own (IDR slice inside)? -1 = no picture at all. sps: does it say what size it is? */
static int isKey(const unsigned char *p, int n, int *sps)
{
    int i; *sps = 0;
    for (i = 0; i + 3 < n; i++)
        if (!p[i] && !p[i + 1] && p[i + 2] == 1) {
            int t = p[i + 3] & 31;
            if (t == 5) return 1;
            if (t == 1) return 0;
            if (t == 7) *sps = 1;
            i += 3;
        }
    return -1;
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
    int key, at, ask = 0, late = 0, sps, cfg = 0;
    if (!g_ready || len <= 0) return;
    key = isKey(d, len, &sps);
    if (key < 0) {                              /* Android Auto sends SPS and PPS on their own: they belong to the next key picture */
        if (sps) g_cfgLen = 0;
        if (g_cfgLen + len <= (int)sizeof(g_cfg)) { memcpy(g_cfg + g_cfgLen, d, len); g_cfgLen += len; }
        return;
    }
    if (key && !sps) cfg = g_cfgLen;
    EnterCriticalSection(&g_qLock);
    /* A key picture needs none before it: whatever still waits is old news. The one at the front may be in the worker's hands */
    if (key && g_qn > 1) { g_skipped += g_qn - 1; g_qn = 1; g_head = g_q[g_qr].off + g_q[g_qr].len; }
    if (g_waitKey && !key) ask = 1;
    else if ((at = place(cfg + len)) < 0) { g_waitKey = 1; ask = 1; }   /* decoder is too slow: start over at the next IDR */
    else {
        int s = (g_qr + g_qn) % QSLOTS;
        if (cfg) memcpy(g_buf + at, g_cfg, cfg);
        memcpy(g_buf + at + cfg, d, len); len += cfg;
        g_q[s].off = at; g_q[s].len = len; g_q[s].key = key; g_q[s].old = 0; g_q[s].at = cpite_us();
        g_head = at + len; g_qn++; g_waitKey = 0;
        late = g_soft && !key && cpite_us() - g_q[g_qr].at > LATE;
    }
    LeaveCriticalSection(&g_qLock);
    if (ask) askKey(0); else SetEvent(g_ev);
    if (late && (!g_asked || GetTickCount() - g_keyAsked >= LATE_MS)) askKey(1);
}

void cpvideo_reset(void)
{
    if (!g_ready) return;
    g_cfgLen = 0;
    EnterCriticalSection(&g_qLock);
    /* the slot at the front may be in use by the worker: it stays until the worker lets go of it */
    if (g_qn > 1) { g_qn = 1; g_head = g_q[g_qr].off + g_q[g_qr].len; }
    if (g_qn) g_q[g_qr].old = 1;
    g_waitKey = 1;
    InterlockedExchange((LPLONG)&g_prep, 0);
    InterlockedExchange((LPLONG)&g_reset, 1);
    LeaveCriticalSection(&g_qLock);
    EnterCriticalSection(&g_dLock);
    InterlockedExchange((LPLONG)&g_pic, 0); InterlockedExchange((LPLONG)&g_key, 0); g_whole = 1;
    LeaveCriticalSection(&g_dLock);
    SetEvent(g_ev);
}

void cpvideo_prepare(void) { if (g_ready && g_soft) { InterlockedExchange((LPLONG)&g_prep, 1); SetEvent(g_ev); } }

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
    int ok = 0; RECT r;
    if (!g_ready || !g_soft) return 0;
    EnterCriticalSection(&g_dLock);
    if (g_pic) {
        ok = 1;
        if (g_key) { r.left = r.top = 0; r.right = g_w; r.bottom = g_h; FillRect(dc, &r, g_brush); }
        else if (!g_stale) BitBlt(dc, 0, 0, g_w, g_h, g_mdc, 0, 0, SRCCOPY);
        else { InterlockedExchange((LPLONG)&g_redraw, 1); SetEvent(g_ev); }     /* the worker has the picture */
    }
    LeaveCriticalSection(&g_dLock);
    return ok;
}

/* is our window hidden, or anything (volume bar, another screen) on top of it? Drawing into the screen memory is not clipped */
static int covered(void)
{
    HWND w = g_wnd; RECT r; int i;
    if (!IsWindowVisible(w) || !GetWindowRect(w, &r) || r.left || r.top || r.right < g_w || r.bottom < g_h) return 1;
    for (i = 0; i < 100 && (w = GetWindow(w, GW_HWNDPREV)) != NULL; i++)
        if (IsWindowVisible(w) && GetWindowRect(w, &r) && r.left < r.right && r.top < r.bottom
            && r.left < g_w && r.top < g_h && r.right > 0 && r.bottom > 0) return 1;
    return i == 100;
}

/* the last picture to the window. all: also what has not changed */
static void draw(int all)
{
    HDC dc; int b[CPDEC_BOX], n, i; DWORD now = GetTickCount(); LONG pitch; void *scr;
    EnterCriticalSection(&g_dLock);
    if (all || now - g_wholeAt >= 1000) g_whole = 1;        /* once a second in case something else drew on the screen */
    if (g_api.size(g_dec) == ((g_w << 16) | g_h)) {
        if (!g_reset) InterlockedExchange((LPLONG)&g_pic, 1);
        if (!g_show || !g_pic) g_stale = g_whole = 1;       /* nobody sees it: no colours, no copying */
        else if (g_direct && !covered() && (scr = cpscreen_lock(&pitch)) != NULL) {
            if (g_whole) g_api.forget(g_dec);
            n = g_api.update(g_dec, scr, (int)pitch, b);
            cpscreen_unlock();
            g_stale = 1;
            if (n >= 0 && g_whole) { g_whole = 0; g_wholeAt = now; }
            if (covered()) { g_whole = 1; InvalidateRect(NULL, NULL, TRUE); }   /* came up while we drew: may have lost pixels */
        } else if ((n = g_api.update(g_dec, g_bits, g_stride, b)) >= 0) {
            g_stale = 0;
            if (g_whole) { b[0] = b[1] = 0; b[2] = g_w; b[3] = g_h; n = 1; }
            dc = n ? GetDC(g_wnd) : NULL;
            if (dc) {
                if (g_whole) { g_whole = 0; g_wholeAt = now; }
                for (i = 0; i < 4 * n; i += 4) BitBlt(dc, b[i], b[i + 1], b[i + 2] - b[i], b[i + 3] - b[i + 1], g_mdc, b[i], b[i + 1], SRCCOPY);
                ReleaseDC(g_wnd, dc);
            }
        }
    }
    LeaveCriticalSection(&g_dLock);
}

/* ---- Whole pictures: the chip converts them (cpite.h) into a layer of the display (cplayer.h), which changes over at a refresh.
 * The processor decodes meanwhile, and nothing is drawn into what can be seen. All of it belongs to the worker.
 *
 * Converter, layer and their memory are taken with the first picture of a session and given back when it is over: the unit's own
 * film player uses the same ones. The rear camera needs the converter too, so it is asked for right before each job (cprear.h).
 * Whatever does not work: the pictures are drawn as before, see draw(). ---- */
#define DELAY    20000                  /* us from the moment a picture comes to the refresh it is meant for: decoding and converting */
#define REST     500                    /* ms the camera has to be off before the converter is used again */
#define PATIENCE 200                    /* ms without the converter while our window is up (after the camera); then draw() until it is free */
static int   g_begun, g_never;          /* this session has started; the hardware failed: not again */
static int   g_lay = -1, g_lit;         /* -1 no layer in this session, 0 not yet, 1 there; it is switched on */
static cpite_mem_t g_mem;               /* the decoder's memory when the converter reads from it */
static cpdec_pic_t *g_held;             /* the picture the converter is at */
static struct { int slot; DWORD when; } g_hand[8];
static int   g_cam, g_waiting;
static DWORD g_camAt, g_waitAt, g_keyAt, g_chip, g_chips;

static void begin(void)
{
    void *d = NULL;
    g_begun = 1; g_lay = -1; g_dec = g_own;
    if (g_never || !cprear_open() || !cpite_open()) return;
    if (cpite_alloc(&g_mem, g_api.need(g_w, g_h), 1)) d = g_api.open(g_mem.p, g_w, g_h);
    if (d) { g_dec = d; g_lay = 0; } else cpite_free(&g_mem);
}

static void end(void)
{
    if (!g_begun) return;
    if (g_lay >= 0) cpite_wait(NULL);
    if (g_held) { InterlockedDecrement((LPLONG)&g_held->hold); g_held = NULL; }
    if (g_lay > 0) cplayer_close();
    cpite_free(&g_mem); cpite_close(); cprear_close();
    g_dec = g_own; g_lay = -1; g_begun = g_lit = g_cam = g_waiting = 0;
}

/* the window shows the key colour (and so the layer), or the picture itself */
static void setKey(int on)
{
    EnterCriticalSection(&g_dLock);
    if (!on || !g_reset) {
        if (on) InterlockedExchange((LPLONG)&g_pic, 1);
        if (on != g_key) {
            InterlockedExchange((LPLONG)&g_key, on); g_whole = g_stale = 1; g_keyAt = GetTickCount();
            if (!on) InterlockedExchange((LPLONG)&g_redraw, 1);
            InvalidateRect(g_wnd, NULL, FALSE);
        }
    }
    LeaveCriticalSection(&g_dLock);
}

static int mayConvert(void)
{
    DWORD now = GetTickCount();
    if (cprear_state()) { g_cam = 1; g_camAt = now; return 0; }
    if (g_cam && now - g_camAt < REST) return 0;
    g_cam = 0;
    return 1;
}

static void converted(void *ctx, int ok) { int n = (int)ctx; if (ok) cplayer_ready(n, g_hand[n].when); else cplayer_drop(n); }

/* the last picture to the converter. 1 = on its way, 0 = not now, -1 = the hardware does not answer */
static int convert(DWORD when)
{
    cpdec_pic_t *p = g_api.pic(g_dec); cpite_job_t j; DWORD us, base = g_mem.phys - (DWORD)g_mem.p; int n;
    if (!p) return 0;
    if (!cpite_wait(&us)) return -1;
    if (g_held) { InterlockedDecrement((LPLONG)&g_held->hold); g_held = NULL; g_chip += us; g_chips++; }
    if ((n = cplayer_take(50)) < 0) return 0;
    g_hand[n].when = when;
    j.y = (DWORD)p->y + base; j.u = (DWORD)p->u + base; j.v = (DWORD)p->v + base;
    j.ys = p->stride; j.cs = p->cstride; j.w = j.dw = g_w; j.h = j.dh = g_h;
    j.dst = cplayer_phys(n); j.ds = g_w * 2; j.then = converted; j.ctx = (void *)n;
    if (!mayConvert()) { cplayer_drop(n); return 0; }           /* right before the job */
    if (!cpite_start(&j)) return -1;
    InterlockedIncrement((LPLONG)&p->hold); g_held = p;
    return 1;
}

/* 1 = the layer is there now, -1 = it cannot be had in this session */
static int openLayer(void)
{
    if (!cplayer_open(g_w, g_h)) return g_lay = -1;
    if (!g_brush) g_brush = CreateSolidBrush(cplayer_key());
    return g_lay = 1;
}

/* After each picture (fresh) and now and then. 1 = the layer has it, or nobody sees it. 0 = draw() has to do it */
static int layer(int fresh, DWORD when)
{
    DWORD now = GetTickCount(); int may, r;
    if (g_lay < 0) return 0;
    may = mayConvert();
    if (!g_lay && may) {
        if (openLayer() < 0) return 0;
        when = cpite_us();
    }
    if (g_lit && (!g_show || !may)) { cplayer_show(0); g_lit = 0; }
    if (!g_show) { g_waiting = 0; if (g_lay > 0) setKey(1); return g_lay > 0; }
    if (g_lit && !fresh) return 1;
    if (may && g_api.size(g_dec) == ((g_w << 16) | g_h)) {
        r = convert(when);
        if (r < 0) { g_never = 1; g_lay = -1; g_lit = 0; cplayer_close(); setKey(0); return 0; }
        if (r && !g_lit) {
            cpite_wait(NULL); Sleep(80);                        /* what the layer showed last is an old picture: let this one get there first */
            if (!g_show || !mayConvert()) return 1;
            setKey(1); cplayer_show(1); g_lit = 1;
        }
        if (g_lit) {
            g_waiting = 0;
            if (now - g_keyAt >= 1000) { g_keyAt = now; InvalidateRect(g_wnd, NULL, FALSE); }   /* in case something else drew on the screen */
            return 1;
        }
    }
    if (!g_waiting) { g_waiting = 1; g_waitAt = now; }
    if (now - g_waitAt < PATIENCE) return 1;
    setKey(0);
    return 0;
}

static DWORD WINAPI worker(LPVOID arg)
{
    int hwUp = 0, hwBad = 0, hwTried = 0, shown = -1, undrawn = 0, have = 0; cplayer_stat_t st;
    DWORD hwTry = 0, t0 = 0, n = 0, busy = 0, lag, lagSum = 0, lagMax = 0, took, keys = 0, keyMs = 0, most = 0;
    (void)arg;
    if (!g_soft) CoInitializeEx(NULL, COINIT_MULTITHREADED);
    else if (!exists(L"\\MD\\cpview_gdi.txt")) g_direct = cpscreen_open(g_w, g_h);
    for (;;) {
        int off = 0, len = 0, key = 0, more = 0, r = 0, resetNow, stale, left; DWORD at = 0;
        WaitForSingleObject(g_ev, g_lay >= 0 ? 100 : INFINITE);         /* with the layer: is the camera about to come, or gone? */
        for (;;) {
            DWORD t;
            EnterCriticalSection(&g_qLock);
            resetNow = InterlockedExchange((LPLONG)&g_reset, 0);
            while (g_qn && g_q[g_qr].old)       /* left over from the session before */ { g_qr = (g_qr + 1) % QSLOTS; g_qn--; }
            if (g_qn) { off = g_q[g_qr].off; len = g_q[g_qr].len; key = g_q[g_qr].key; at = g_q[g_qr].at; }
            more = g_qn;
            LeaveCriticalSection(&g_qLock);
            if (resetNow && g_soft) { end(); have = 0; }
            if (resetNow && !g_soft) { cppush_stop(); hwUp = 0; hwBad = 0; hwTried = 0; }
            if (!g_soft && hwUp && shown != g_show) { shown = g_show; cppush_show(shown); }
            if (g_soft && InterlockedExchange((LPLONG)&g_prep, 0) && !g_begun) { begin(); if (!g_lay && mayConvert()) openLayer(); }
            if (have && !more) layer(0, cpite_us());
            if (g_soft && !g_key && InterlockedExchange((LPLONG)&g_redraw, 0) && g_pic) draw(1);
            if (!more) break;
            if (g_soft && !g_begun) begin();

            t = GetTickCount();
            if (g_soft) {
                r = g_api.decode(g_dec, g_buf + off, len);
                if (r > 0) have = 1;
                /* behind schedule: decode everything, but draw only every 4th picture until caught up. The layer leaves out by itself */
                if (r > 0 && !layer(1, at + DELAY)) { if (more > 2 && undrawn < 3) undrawn++; else { undrawn = 0; draw(0); } }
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
            took = GetTickCount() - t; busy += took;
            if (key) { keys++; keyMs += took; } else if (took > most) most = took;
            { DWORD v[5]; v[1] = GetTickCount(); v[0] = v[1] - (cpite_us() - at) / 1000; v[2] = took; v[3] = (DWORD)len; v[4] = (DWORD)key; cpcap_add(CAP_PIC, 0, v, sizeof(v), sizeof(v)); }
            lag = (cpite_us() - at) / 1000; lagSum += lag; if (lag > lagMax) lagMax = lag;
            if (!n++) t0 = t;
            if (n == 300) { cplog("cpvideo: 300 pictures in %u ms, decoder busy %u ms", (unsigned)(GetTickCount() - t0), (unsigned)busy);
                EnterCriticalSection(&g_qLock); left = g_skipped; g_skipped = 0; LeaveCriticalSection(&g_qLock);
                cplog("cpvideo: from arrival to done %u ms on average, %u at most, %d skipped to catch up", (unsigned)(lagSum / n), (unsigned)lagMax, left);
                cplog("cpvideo: %u key pictures of %u ms, the slowest other one %u ms", (unsigned)keys, (unsigned)(keys ? keyMs / keys : 0), (unsigned)most);
                lagSum = lagMax = keys = keyMs = most = 0;
                if (g_lay > 0) {
                    cplayer_stat(&st);
                    cplog("cpvideo: layer: stayed for 1, 2, 3, more refreshes: %d %d %d %d, left out %d, chip %u us", st.stayed[0], st.stayed[1], st.stayed[2], st.stayed[3], st.out, (unsigned)(g_chips ? g_chip / g_chips : 0));
                    g_chip = g_chips = 0;
                }
                n = busy = 0;
            }

            EnterCriticalSection(&g_qLock);
            g_qr = (g_qr + 1) % QSLOTS; g_qn--;
            stale = g_reset;
            if (r < 0 && !stale && !g_soft) g_waitKey = 1;   /* the software decoder patches damage from the picture before */
            LeaveCriticalSection(&g_qLock);
            if (r < 0 && !stale) askKey(0);
        }
    }
}

int cpvideo_init(HWND wnd, int w, int h, void (*needKey)(int late))
{
    struct { BITMAPINFOHEADER h; DWORD mask[3]; } bi; HDC dc; HANDLE t; int hw = 0;
    if (g_ready) return 0;
    g_wnd = wnd; g_w = w; g_h = h; g_needKey = needKey;
    g_buf = (unsigned char *)VirtualAlloc(NULL, QBYTES + CPDEC_PAD, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    g_ev = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (!g_buf || !g_ev) return -1;
    InitializeCriticalSection(&g_qLock); InitializeCriticalSection(&g_dLock);

    if (exists(L"\\MD\\cpview_hw.txt")) hw = 1;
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
        if (g_mdc && g_bmp && g_bits) { SelectObject(g_mdc, g_bmp); g_dec = g_own = cpdec_create(&g_api, w, h); }
        g_soft = g_dec != NULL;
        if (exists(L"\\MD\\cpview_nolayer.txt")) { g_never = 1; cplog("cpvideo: cpview_nolayer.txt -> drawing straight into the screen"); }
    }
    cplog("cpvideo: %s", g_soft ? "software decoder" : hw ? "cpview_hw.txt -> hardware decoder" : "no decoder, no picture");
    if (!g_soft && !hw) return 1;
    t = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    if (!t) return -1;
    CloseHandle(t);
    g_ready = 1;
    return 0;
}
