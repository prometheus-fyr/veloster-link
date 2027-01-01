/* cplayer.c - see cplayer.h. The commands were read from this unit's display driver (ddi_au13xxlcd.dll), the values from
 * VideoRenderer.dll and layer_control.exe. Register names as in Linux' au1200fb.h. */
#include "cplayer.h"
#include "cpite.h"
#include "cplog.h"
#include <stdio.h>

#define ESC_SHOW    0x229c44            /* in: number of the layer */
#define ESC_HIDE    0x229c48
#define ESC_CREATE  0x229c4c            /* in: win_t */
#define ESC_DESTROY 0x229c50
#define ESC_BOTH    0x229c54            /* in: number, 0, address: both buffers of the layer, at once */
#define ESC_KEY     0x229c5c            /* out: key colour, mask */
#define ESC_WINDOW  0x229c74            /* in and out: win_t; flags 1 = read the registers */
#define ESC_NEXT    0x229c78            /* in: number, 0, address: the buffer that is not shown now, from the next refresh on */

typedef struct { DWORD idx, ctrl0, ctrl1, ctrl2, buf, flags, r[2]; } win_t;
/* ctrl0: place and alpha. ctrl1: priority 31..30, pipe 29, format 28..25 (6 = RGB 5:6:5), pixel order 23..22, width - 1, height - 1.
 * ctrl2: colour key 25..24 (3 = shown where the window below has the key colour), bytes per line from bit 8.
 * Bit 23 (DBM): seen on this unit: the display goes from one buffer to the other at every refresh by itself. With different pictures
 * in them the film jumps to and fro. With the same address in both it makes no difference to the eye, and bit 1 of buf, which
 * tells the buffer it is at, is a clock that changes with every refresh. Without DBM bit 1 never changes.
 * buf: bit 0 the buffer to show next, bit 1 the one shown now */
#define DBM (1u << 23)

#define SLOTS 6
enum { FREE, TAKEN, WAITING, SHOWN };
static struct { cpite_mem_t mem; volatile LONG state; DWORD when, seq; } g_slot[SLOTS];
static int    g_open, g_idx = -1, g_on, g_works;
static DWORD  g_seq, g_period = 16667, g_last;  /* g_last: address of the picture shown last */
static HANDLE g_event, g_free, g_thread;
static volatile LONG g_stop;
static cplayer_stat_t g_stat;
static CRITICAL_SECTION g_lock;

static int esc(int code, int n, void *in, int m, void *out)
{
    HDC dc = GetDC(NULL); int r = dc ? ExtEscape(dc, code, n, (LPCSTR)in, m, (LPSTR)out) : 0;
    if (dc) ReleaseDC(NULL, dc);
    return r;
}

static DWORD bufctrl(int idx) { win_t w; memset(&w, 0, sizeof(w)); w.idx = idx; w.buf = 0xffffffff; w.flags = 1; esc(ESC_WINDOW, sizeof(w), &w, 0, NULL); return w.buf; }
static void address(int code, DWORD phys) { DWORD a[3]; a[0] = g_idx; a[1] = 0; a[2] = phys; esc(code, sizeof(a), a, 0, NULL); }

static int  at(void) { return bufctrl(g_idx) >> 1 & 1; }

/* A new address counts from the next refresh on: the display takes it when it starts to read a picture out. swap hands it over,
 * settle waits for that refresh. If the display has no clock for us (g_works 0), by the time that a refresh takes. */
static DWORD g_wrote, g_edge;
static int   g_at;
static void swap(DWORD phys)
{
    address(ESC_BOTH, phys); g_wrote = cpite_us();
    if (g_works) g_at = at();
}

static int settle(void)
{
    int d;
    if (!g_works) { while ((d = (int)(g_period - 700 - (cpite_us() - g_wrote))) > 0) Sleep(d > 3000 ? d / 1000 - 1 : 1); return 1; }
    d = (int)(g_period - (cpite_us() - g_edge) % g_period);                     /* until the next one, as far as we know */
    if (d > 4000) Sleep((d - 2500) / 1000);
    while (at() == g_at) {
        if (cpite_us() - g_wrote > 60000u) return 0;
        Sleep(1);
    }
    g_edge = cpite_us();
    return 1;
}

/* Does bit 1 change with every refresh? What the register says for 60 ms, into the log */
static int ticks(win_t *c, DWORD phys)
{
    DWORD t, v, was = 0xffffffff; char s[200]; int n = 0, turns = 0;
    c->ctrl2 |= DBM; c->flags = 0; c->buf = 0;
    esc(ESC_WINDOW, sizeof(*c), c, 0, NULL); address(ESC_BOTH, phys); address(ESC_NEXT, phys);
    t = cpite_us(); s[0] = 0;
    while (cpite_us() - t < 60000) {
        v = bufctrl(g_idx);
        if (v != was && n < 170) { n += sprintf(s + n, " %x at %u ms", (unsigned)v, (unsigned)((cpite_us() - t) / 1000)); if (was != 0xffffffff && ((v ^ was) & 2)) turns++; was = v; }
        Sleep(1);
    }
    cplog("cplayer: buffer%s", s);
    return turns >= 2;
}

/* Is there a clock, and how often is there a refresh? Asked while the phone connects and everything else runs too: this thread may
 * stand still for some refreshes at any moment. So one miss says nothing, and refreshes that took too long do not count. */
#define TURNS 30
static int findClock(win_t *c, DWORD *known)
{
    DWORD took[TURNS], e, sum = 0; int i, j, n = 0, bad = 0, good = 0, need = *known ? 1 : TURNS;
    for (i = 0; !ticks(c, g_slot[0].mem.phys); ) if (++i == 5) return 0;
    g_works = 1; g_edge = cpite_us(); g_period = 1000;
    swap(g_slot[0].mem.phys); settle();
    if (*known) g_period = *known;
    while (n < need) {
        e = g_edge; swap(g_slot[n & 1].mem.phys);
        if (!settle()) { if (++bad == 8) return 0; continue; }
        e = g_edge - e;
        for (j = n++; j > 0 && took[j - 1] > e; j--) took[j] = took[j - 1];         /* in order of length */
        took[j] = e;
    }
    if (!*known) {
        e = took[TURNS / 2];
        if (e <= 8000 || e >= 25000) return 0;
        for (i = 0; i < TURNS; i++) if (took[i] > e - e / 4 && took[i] < e + e / 4) { sum += took[i]; good++; }
        *known = g_period = sum / good;
    }
    if (bad || (good && good < TURNS)) cplog("cplayer: %d turns missed, %d too long", bad, good ? TURNS - good : 0);
    return 1;
}

static int config(const WCHAR *layer, const WCHAR *value, DWORD *out)
{
    HKEY k; WCHAR p[100]; DWORD n = 4, t; int ok;
    wsprintf(p, L"Drivers\\Display\\AU13XXLCD\\Windows\\%s", layer);
    if (RegOpenKeyEx(HKEY_LOCAL_MACHINE, p, 0, 0, &k)) return 0;
    ok = RegQueryValueEx(k, value, NULL, &t, (LPBYTE)out, &n) == 0;
    RegCloseKey(k);
    return ok;
}

COLORREF cplayer_key(void)
{
    DWORD k[2]; k[0] = k[1] = 0;
    esc(ESC_KEY, 0, NULL, sizeof(k), k);
    return RGB(k[0] >> 16 & 255, k[0] >> 8 & 255, k[0] & 255);
}

DWORD cplayer_refresh(void) { return g_works ? g_period : 0; }
DWORD cplayer_phys(int n) { return g_slot[n].mem.phys; }

/* One picture per refresh. The buffer that was shown before is free once the new one has taken over. */
/* The refresh at which a picture that is due at when should appear. The first one goes to the first refresh after when, and the
 * following keep the distance to it: 30 a second stay for 2 refreshes each, also while when is close to a refresh and would fall
 * now before it, now after it (then they would stay for 1 and 3, and that is seen). Only when that has drifted off, start afresh. */
static DWORD target(DWORD when, DWORD lastwhen, DWORD lastedge, int go_on)
{
    int p = (int)g_period, d, k; DWORD t;
    if (go_on) {
        k = ((int)(when - lastwhen) + p / 2) / p; if (k < 1) k = 1;
        if (k < 60) { t = lastedge + k * p; d = (int)(t - when); if (d >= -p / 4 && d <= p + p / 4) return t; }
    }
    d = (int)(when - g_edge); k = d <= 0 ? 1 : (d + p - 1) / p;
    return g_edge + (k < 1 ? 1 : k) * p;
}

static DWORD WINAPI present(LPVOID arg)
{
    int i, n, next, shown = 0, old = -1; DWORD now, last = 0, lastwhen = 0; int d;     /* number 0 is on the screen, black */
    (void)arg;
    while (!g_stop) {
        for (n = next = -1, i = 0; i < SLOTS; i++) if (g_slot[i].state == WAITING) {
            if (n < 0 || (int)(g_slot[i].seq - g_slot[n].seq) < 0) { next = n; n = i; }
            else if (next < 0 || (int)(g_slot[i].seq - g_slot[next].seq) < 0) next = i;
        }
        if (n < 0) { WaitForSingleObject(g_event, 100); continue; }
        now = cpite_us();
        if (next >= 0 && (int)(now - g_slot[next].when) >= 0) {         /* its successor is due as well */
            InterlockedExchange((LPLONG)&g_slot[n].state, FREE); SetEvent(g_free);
            EnterCriticalSection(&g_lock); g_stat.out++; LeaveCriticalSection(&g_lock);
            continue;
        }
        d = (int)((g_works ? target(g_slot[n].when, lastwhen, last, last != 0) - g_period / 2 : g_slot[n].when) - now);     /* half a refresh ahead */
        if (d > 500) { Sleep(d > 5000 ? (d - 2000) / 1000 : 1); continue; }
        swap(g_slot[n].mem.phys);
        settle();
        now = g_works ? g_edge : cpite_us();
        InterlockedExchange((LPLONG)&g_slot[n].state, SHOWN);
        if (!g_works) { i = old; old = shown; } else i = shown;         /* by the clock: it may still be read out for a moment */
        if (i >= 0) InterlockedExchange((LPLONG)&g_slot[i].state, FREE);
        SetEvent(g_free);
        if (last) {
            d = (int)((now - last + g_period / 2) / g_period); if (d < 1) d = 1;
            EnterCriticalSection(&g_lock); g_stat.stayed[d > 4 ? 3 : d - 1]++; LeaveCriticalSection(&g_lock);
        }
        shown = n; last = now; lastwhen = g_slot[n].when; g_last = g_slot[n].mem.phys;
    }
    return 0;
}

int cplayer_open(int w, int h)
{
    static DWORD known; win_t c, r; DWORD idx = 0, pri = 0, pipe = 0; int i, n;
    if (g_open) return 1;
    if (!config(L"MAE", L"Index", &idx) || idx < 1 || idx > 3) { cplog("cplayer: no layer for films in the registry (%u)", (unsigned)idx); return 0; }
    config(L"MAE", L"Priority", &pri); config(L"MAE", L"Pipe", &pipe);
    for (i = 0; i < 4; i++) {
        memset(&c, 0, sizeof(c)); c.idx = i; c.flags = 1; n = esc(ESC_WINDOW, sizeof(c), &c, 0, NULL);
        cplog("cplayer: layer %d: %d, %08x %08x %08x, buffer %x", i, n, (unsigned)c.ctrl0, (unsigned)c.ctrl1, (unsigned)c.ctrl2, (unsigned)c.buf);
    }
    g_idx = (int)idx; g_works = 0; g_seq = 0; g_stop = 0; g_on = 0;
    InitializeCriticalSection(&g_lock); memset(&g_stat, 0, sizeof(g_stat));
    for (i = 0; i < SLOTS; i++) {
        g_slot[i].state = FREE;
        if (!cpite_alloc(&g_slot[i].mem, w * h * 2, 0)) { while (i--) cpite_free(&g_slot[i].mem); DeleteCriticalSection(&g_lock); return 0; }
    }
    memset(&c, 0, sizeof(c));
    c.idx = idx; c.ctrl1 = 6u << 25 | (DWORD)(w - 1) << 11 | (DWORD)(h - 1); c.ctrl2 = 3u << 24 | (DWORD)(w * 2) << 8;
    n = esc(ESC_CREATE, sizeof(c), &c, 0, NULL);
    memset(&r, 0, sizeof(r)); r.idx = idx; r.flags = 1; esc(ESC_WINDOW, sizeof(r), &r, 0, NULL);
    address(ESC_BOTH, g_last = g_slot[0].mem.phys);
    g_open = 1;
    if (n <= 0 || (r.ctrl1 ^ c.ctrl1) & 0x1fffffff) {                   /* the window would stay dark */
        cplog("cplayer: NO LAYER, create %d, asked for %08x, there is %08x", n, (unsigned)c.ctrl1, (unsigned)r.ctrl1);
        cplayer_close();
        return 0;
    }
    /* all black, and only where the key colour is */
    esc(ESC_SHOW, 4, &idx, 0, NULL);
    i = GetThreadPriority(GetCurrentThread());
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);     /* for half a second, and it sleeps most of that */
    g_works = findClock(&c, &known);
    SetThreadPriority(GetCurrentThread(), i);
    if (!g_works) g_period = 16667;
    esc(ESC_HIDE, 4, &idx, 0, NULL);
    address(ESC_BOTH, g_slot[0].mem.phys); g_slot[0].state = SHOWN;
    cplog("cplayer: layer %u, priority %u, pipe %u, created %d (%08x), key %06x, %s, %u us between refreshes", (unsigned)idx, (unsigned)pri, (unsigned)pipe, n, (unsigned)c.ctrl1,
          (unsigned)cplayer_key(), g_works ? "in step with the refresh" : "NO CLOCK, going by the time", (unsigned)g_period);
    g_event = CreateEvent(NULL, FALSE, FALSE, NULL); g_free = CreateEvent(NULL, FALSE, FALSE, NULL);
    g_thread = g_event && g_free ? CreateThread(NULL, 0, present, NULL, 0, NULL) : NULL;
    if (!g_thread) { cplayer_close(); return 0; }
    SetThreadPriority(g_thread, THREAD_PRIORITY_HIGHEST);               /* it sleeps nearly all the time and must not miss a refresh */
    return 1;
}

void cplayer_show(int on)
{
    DWORD idx = (DWORD)g_idx;
    if (!g_open || on == g_on) return;
    g_on = on;
    if (on) address(ESC_BOTH, g_last);                                  /* the camera program clears the buffers of this layer when it ends */
    esc(on ? ESC_SHOW : ESC_HIDE, 4, &idx, 0, NULL);
}

void cplayer_close(void)
{
    win_t c; int i;
    if (!g_open) return;
    cplayer_show(0);
    if (g_thread) { InterlockedExchange((LPLONG)&g_stop, 1); SetEvent(g_event); WaitForSingleObject(g_thread, 1000); CloseHandle(g_thread); g_thread = NULL; }
    if (g_event) { CloseHandle(g_event); g_event = NULL; }
    if (g_free) { CloseHandle(g_free); g_free = NULL; }
    memset(&c, 0, sizeof(c)); c.idx = g_idx; esc(ESC_DESTROY, sizeof(c), &c, 0, NULL);
    Sleep(40);                                                          /* the display may read the last buffer until the next refresh */
    for (i = 0; i < SLOTS; i++) cpite_free(&g_slot[i].mem);
    DeleteCriticalSection(&g_lock);
    g_open = 0; g_idx = -1;
}

int cplayer_take(DWORD ms)
{
    DWORD t = GetTickCount(); int i;
    for (;;) {
        for (i = 0; i < SLOTS; i++) if (InterlockedCompareExchange((LPLONG)&g_slot[i].state, TAKEN, FREE) == FREE) return i;
        if (GetTickCount() - t >= ms) return -1;
        WaitForSingleObject(g_free, 5);
    }
}

void cplayer_ready(int n, DWORD when)
{
    g_slot[n].when = when; g_slot[n].seq = g_seq++;
    InterlockedExchange((LPLONG)&g_slot[n].state, WAITING);
    SetEvent(g_event);
}

void cplayer_drop(int n) { InterlockedExchange((LPLONG)&g_slot[n].state, FREE); SetEvent(g_free); }

void cplayer_stat(cplayer_stat_t *s)
{
    EnterCriticalSection(&g_lock); *s = g_stat; memset(&g_stat, 0, sizeof(g_stat)); LeaveCriticalSection(&g_lock);
}
