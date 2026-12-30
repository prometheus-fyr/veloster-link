/*
 * itetest.exe - smooth pictures with the chip's colour converter (app/cplink/cpite.c) and a layer of the display that changes over
 * between two refreshes (app/cplink/cplayer.c). No dongle needed.
 *
 * The same scenes three times, to be compared by eye, all in 800x480:
 *   1  30 a second, drawn by the processor straight into what is on the screen, as the app does now
 *   2  30 a second, whole pictures
 *   3  60 a second, whole pictures
 * The clips come in as from a phone: a picture is not touched before its time. After that it measures at full speed. About a minute.
 * Tap = exit. Needs beside it: cpdec_t.dll, e1_30_800.h264, e2_60_800.h264 (tools/cpdectest/make_demo.py). Log: \MD\cplink_log.txt.
 * A picture as the hardware made it: \MD\ite_800.bmp (left and right of each pair of pixels exchanged, as the layer wants them).
 *
 * KEEP OUT OF REVERSE while it runs, and no film from USB: both use the same hardware. If the gear is seen in reverse all the same, the
 * test ends at once. No kronos commands, no audio, no registry changes.
 */
#include <windows.h>
#include "../../app/cpdec/cpdec_load.h"
#include "../../app/cplink/cplog.h"
#include "../../app/cplink/cpscreen.h"
#include "../../app/cplink/cpite.h"
#include "../../app/cplink/cplayer.h"
#include "../../app/cplink/cprear.h"
#include "../cpdectest/clip.h"

#define W 800
#define H 480
#define GUARD 8                         /* lines behind the picture that must stay as they are */
#define MARK 0xF81F
#define MAXPICS 700
#define LIST 6                          /* seconds of the first scene of a clip, the list; the rest is the map */
#define DELAY 33000                     /* us from the moment a picture comes to the one it is shown: evens out slow ones */
#define NLINE 12

typedef struct { const WCHAR *name; int w, h, fps; const WCHAR *bmp; } clip_t;
static const clip_t g_c30 = { L"e1_30_800", 800, 480, 30, NULL }, g_c60 = { L"e2_60_800", 800, 480, 60, L"\\MD\\ite_800.bmp" };
enum { TEXT, DIRECT, LAYER, MEMORY };   /* what the window shows / where a clip goes */

static HWND  g_wnd;
static WCHAR g_line[NLINE][300], g_title[100];
static int   g_lines, g_rear;
static volatile LONG g_quit, g_mode;
static cpdec_api_t g_api;
static cpite_mem_t g_dec, g_out;        /* the decoder's memory; what the converter writes in the checks */
static unsigned short *g_ref;           /* the same picture, converted by the processor */

static void say(const WCHAR *s)
{
    if (g_lines < NLINE) lstrcpy(g_line[g_lines++], s);
    cplog("itetest: %ls", s);
    if (g_mode == TEXT) InvalidateRect(g_wnd, NULL, TRUE);
}

static void mode(int m) { InterlockedExchange((LPLONG)&g_mode, m); InvalidateRect(g_wnd, NULL, TRUE); Sleep(100); }

static void title(const WCHAR *s, int ms, int m)                /* text for a while, then the film */
{
    lstrcpy(g_title, s); mode(TEXT);
    for (; ms > 0 && !g_quit; ms -= 100) Sleep(100);
    if (!g_quit) mode(m);
}

/* reverse gear: off the screen and out of the converter at once, and end without coming back over the camera */
static int reverse(void)
{
    if (!g_rear || !cprear_state()) return 0;
    cpite_wait(NULL); cplayer_show(0); ShowWindow(g_wnd, SW_HIDE);
    cplog("itetest: reverse gear, ended");
    InterlockedExchange((LPLONG)&g_quit, 1); PostMessage(g_wnd, WM_LBUTTONDOWN, 0, 0);
    return 1;
}

static void save(const WCHAR *name, const unsigned short *p)
{
    static unsigned short row[W]; BITMAPFILEHEADER f; struct { BITMAPINFOHEADER h; DWORD mask[3]; } b; DWORD n; int y; HANDLE o;
    o = CreateFile(name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (o == INVALID_HANDLE_VALUE) return;
    memset(&f, 0, sizeof(f)); memset(&b, 0, sizeof(b));
    f.bfType = 0x4D42; f.bfOffBits = 14 + sizeof(b); f.bfSize = f.bfOffBits + W * H * 2;
    b.h.biSize = sizeof(b.h); b.h.biWidth = W; b.h.biHeight = -H; b.h.biPlanes = 1; b.h.biBitCount = 16; b.h.biCompression = BI_BITFIELDS;
    b.mask[0] = 0xF800; b.mask[1] = 0x07E0; b.mask[2] = 0x001F;
    WriteFile(o, &f, 14, &n, NULL); WriteFile(o, &b, sizeof(b), &n, NULL);
    for (y = 0; y < H; y++) { memcpy(row, p + y * W, W * 2); WriteFile(o, row, W * 2, &n, NULL); }
    CloseHandle(o);
}

static void job(cpite_job_t *j, const cpdec_pic_t *p, const clip_t *c, DWORD dst)
{
    DWORD base = g_dec.phys - (DWORD)g_dec.p;
    memset(j, 0, sizeof(*j));
    j->y = (DWORD)p->y + base; j->u = (DWORD)p->u + base; j->v = (DWORD)p->v + base;
    j->ys = p->stride; j->cs = p->cstride; j->w = c->w; j->h = c->h;    /* the decoder's own size is a multiple of 16 */
    j->dst = dst; j->ds = W * 2; j->dw = W; j->dh = H;
}

/* The first picture of a clip into memory of ours. Compared with the nearest pixels of what the processor makes of it. 1 = good */
static int check(const clip_t *c)
{
    static WCHAR s[300]; int len, x, y, n, a, good, left = 0, over = 0, far_ = 0, worst = 0; unsigned char *d = load(c->name, L".h264", &len);
    void *dec; const cpdec_pic_t *p; cpite_job_t j; DWORD us = 0, sum = 0; int box[CPDEC_BOX]; unsigned short *o = (unsigned short *)g_out.p;
    if (!d) { wsprintf(s, L"%s: file not found", c->name); say(s); return 0; }
    memset(g_dec.p, 0, g_dec.bytes);
    dec = g_api.open(g_dec.p, W, H);
    n = picture(d, len);
    if (!dec || g_api.decode(dec, d, n) < 1 || (p = g_api.pic(dec)) == NULL) { say(L"the decoder made no picture"); VirtualFree(d, 0, MEM_RELEASE); return 0; }
    g_api.update(dec, g_ref, W * 2, box);
    for (x = 0; x < W * (H + GUARD); x++) o[x] = MARK;
    job(&j, p, c, g_out.phys);
    good = cpite_start(&j) && cpite_wait(&us);
    if (good) {
        for (y = 0; y < H + GUARD; y++) for (x = 0; x < W; x++) {
            int v = o[y * W + (x ^ 1)], best = 255, sx = x * c->w / W, sy = y * c->h / H, dx, dy;
            if (y >= H) { over += v != MARK && y * W + x > W * H; continue; }   /* one pixel after the last does no harm */
            if (v == MARK) left++;
            for (dy = 0; dy <= (c->h < H); dy++) for (dx = 0; dx <= (c->w < W); dx++) {         /* the four it is mixed from */
                int r, e, f;
                if (sx + dx >= c->w || sy + dy >= c->h) continue;
                r = g_ref[(sy + dy) * W + sx + dx];
                e = (v >> 11) - (r >> 11); f = e < 0 ? -e : e;
                e = (v >> 5 & 63) - (r >> 5 & 63); if (e < 0) e = -e; if (e / 2 > f) f = e / 2;
                e = (v & 31) - (r & 31); if (e < 0) e = -e; if (e > f) f = e;
                if (f < best) best = f;
            }
            sum += best; if (best > worst) worst = best; if (best > 6) far_++;
        }
        good = !over && left < W * H / 100 && far_ < W * H / 20;
    }
    a = (int)(sum * 100 / (W * H));
    wsprintf(s, L"%s by hardware: %u.%u ms, colour off by %d.%02d of 31 (worst %d, %d clearly), %d not drawn, %d too many: %s", c->name,
             us / 1000, us / 100 % 10, a / 100, a % 100, worst, far_, left, over, good ? L"good" : L"NOT GOOD");
    say(s);
    save(c->bmp, o);
    VirtualFree(d, 0, MEM_RELEASE);
    return good;
}

/* the converter has filled a buffer of the layer */
typedef struct { int slot; DWORD when; } hand_t;
static void filled(void *ctx, int ok) { hand_t *h = (hand_t *)ctx; if (ok) cplayer_ready(h->slot, h->when); else cplayer_drop(h->slot); }

typedef struct { int pics, shown, lag; DWORD dec, worst, draw; cplayer_stat_t l; } scene_t;
#define TENTHS(sum, n) (sum) / (n) / 1000, (sum) / (n) / 100 % 10

static void play(const clip_t *c, int to)
{
    static WCHAR s[300]; static int size[MAXPICS]; static hand_t hand[8]; int len, off, n, k, slot = 0, bad = 0, idle = 0, lag, skip = 0, cnt = 0, box[CPDEC_BOX]; unsigned char *d = load(c->name, L".h264", &len);
    void *dec, *scr; cpdec_pic_t *p, *before = NULL; cpite_job_t j; LONG pitch; DWORD t0, t1, start, all, us, room = 1000000 / c->fps; scene_t sc[2], *a = sc;
    if (!d) { wsprintf(s, L"%s: file not found", c->name); say(s); return; }
    for (off = 0; off < len && cnt < MAXPICS; off += size[cnt++]) size[cnt] = picture(d + off, len - off);
    memset(sc, 0, sizeof(sc));
    memset(g_dec.p, 0, g_dec.bytes);
    dec = g_api.open(g_dec.p, W, H);
    if (to == LAYER) { cplayer_show(1); cplayer_stat(&sc[0].l); }
    start = cpite_us();
    for (off = 0, k = 0; dec && k < cnt && !g_quit && !bad; off += size[k++]) {
        DWORD due = (DWORD)k * 1000 / c->fps * 1000 + (DWORD)k * 1000 % c->fps * 1000 / c->fps;
        if (k == LIST * c->fps) { if (to == LAYER) cplayer_stat(&a->l); a = &sc[1]; }
        if (to != MEMORY) { t0 = cpite_us() - start; if ((int)(due - t0) > 1500) { Sleep((due - t0) / 1000); idle += (int)(cpite_us() - start - t0); } }
        t0 = cpite_us();
        n = g_api.decode(dec, d + off, size[k]);
        t1 = cpite_us() - t0; a->dec += t1; if (t1 > a->worst) a->worst = t1;
        a->pics++;
        if (n < 1 || (p = g_api.pic(dec)) == NULL) continue;
        lag = to == MEMORY ? 0 : (int)(cpite_us() - start - due);       /* since the moment the phone would have sent it */
        if (lag > a->lag) a->lag = lag;
        /* the next one is waiting already. Only when the processor draws: with the chip nothing is gained by leaving one out */
        if (to == DIRECT && lag > (int)room + DELAY && skip < 3) { skip++; continue; }
        skip = 0;
        if (to == DIRECT) {
            t0 = cpite_us();
            scr = cpscreen_lock(&pitch);
            if (scr) { g_api.update(dec, scr, (int)pitch, box); cpscreen_unlock(); }
            us = cpite_us() - t0;
        } else {
            if (to == LAYER && (slot = cplayer_take(50)) < 0) continue;
            InterlockedIncrement((LPLONG)&p->hold);
            job(&j, p, c, to == LAYER ? cplayer_phys(slot) : g_out.phys);
            if (to == LAYER) { hand[slot].slot = slot; hand[slot].when = start + due + DELAY; j.then = filled; j.ctx = &hand[slot]; }
            if (!cpite_wait(&us)) { bad = 1; break; }
            if (reverse()) break;                               /* the question right before the job */
            if (!cpite_start(&j)) { bad = 1; break; }
            if (before) InterlockedDecrement((LPLONG)&before->hold);
            before = p;
        }
        a->shown++; a->draw += us;
    }
    if (to != DIRECT) cpite_wait(NULL);
    all = (cpite_us() - start) / 1000; if (!all) all = 1;
    if (to == LAYER) { if (!g_quit) Sleep(100); cplayer_stat(&a->l); cplayer_show(0); }
    for (k = 0; k < 2; k++) { if (!sc[k].pics) sc[k].pics = 1; if (!sc[k].shown) sc[k].shown = 1; }
    if (to != MEMORY) for (k = 0, a = sc; k < 2; k++, a++) {
        n = wsprintf(s, L"%s %d, %s: %d of %d drawn, at most %d ms late, decode %u.%u ms (worst %u), %s %u.%u", to == LAYER ? L"whole pictures" : L"as now", c->fps, k ? L"map" : L"list", a->shown, a->pics, a->lag / 1000,
                 TENTHS(a->dec, a->pics), a->worst / 1000, to == LAYER ? L"chip" : L"drawing", TENTHS(a->draw, a->shown));
        if (to == LAYER) wsprintf(s + n, L". Stayed for 1, 2, 3, more refreshes: %d %d %d %d, left out %d%s", a->l.stayed[0], a->l.stayed[1], a->l.stayed[2], a->l.stayed[3], a->l.out, bad ? L" STOPPED" : L"");
        if (!g_quit) say(s);
    } else {
        wsprintf(s, L"at full speed: %u a second, decode: list %u.%u ms, map %u.%u ms%s", (DWORD)cnt * 1000 / all, TENTHS(sc[0].dec, sc[0].pics), TENTHS(sc[1].dec, sc[1].pics), bad ? L" STOPPED" : L"");
        if (!g_quit) say(s);
    }
    if (to != MEMORY) cplog("itetest: processor free %d%%", idle / 10 / (int)all);
    VirtualFree(d, 0, MEM_RELEASE);
}

static DWORD WINAPI work(LPVOID arg)
{
    static WCHAR s[300]; int layer = 0;
    (void)arg;
    cplog("itetest: v10");
    if (!cpdec_load(&g_api)) { say(L"cpdec_t.dll not found or of another version (it belongs beside this exe)"); goto out; }
    g_rear = cprear_open();
    if (reverse()) goto out;
    if (!cpite_open()) { say(L"the converter's drivers cannot be opened"); goto out; }
    g_ref = (unsigned short *)VirtualAlloc(NULL, W * H * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!g_ref || !cpite_alloc(&g_out, W * (H + GUARD) * 2, 0) || !cpite_alloc(&g_dec, g_api.need(W, H), 1)) { say(L"not enough video memory"); goto out; }
    if (check(&g_c60) && !g_quit) layer = cplayer_open(W, H);
    if (layer && !cplayer_refresh()) wsprintf(s, L"layer: ready, changes by the clock");
    else if (layer) wsprintf(s, L"layer: ready, the screen refreshes every %u.%02u ms", cplayer_refresh() / 1000, cplayer_refresh() / 10 % 100);
    say(layer ? s : L"layer: NOT READY, 2 and 3 are left out");
    if (!g_quit && cpscreen_open(W, H)) { title(L"1: as it is now, 30 a second", 3000, DIRECT); play(&g_c30, DIRECT); }
    if (!g_quit && layer) { title(L"2: whole pictures, 30 a second", 3000, LAYER); play(&g_c30, LAYER); }
    if (!g_quit && layer) { title(L"3: whole pictures, 60 a second", 3000, LAYER); play(&g_c60, LAYER); }
    if (!g_quit) { title(L"measuring at full speed, please wait...", 100, TEXT); play(&g_c60, MEMORY); }
out:
    cpite_wait(NULL); cplayer_close();
    cpscreen_close();
    cpite_free(&g_dec); cpite_free(&g_out); cpite_close(); cprear_close();
    cplog("itetest: done");
    lstrcpy(g_title, L"done - tap to exit"); InterlockedExchange((LPLONG)&g_mode, TEXT); InvalidateRect(g_wnd, NULL, TRUE);
    return 0;
}

static LRESULT CALLBACK WP(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_LBUTTONDOWN) { InterlockedExchange((LPLONG)&g_quit, 1); PostQuitMessage(0); return 0; }
    if (m == WM_ERASEBKGND && g_mode != TEXT) return 1;
    if (m == WM_PAINT && g_mode == DIRECT) { ValidateRect(h, NULL); return 0; }
    if (m == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; int i; static HFONT font, big; HGDIOBJ old;
        if (g_mode == LAYER) {                                  /* the layer is seen where this colour is */
            HBRUSH b = CreateSolidBrush(cplayer_key());
            GetClientRect(h, &r); FillRect(dc, &r, b); DeleteObject(b); EndPaint(h, &ps);
            return 0;
        }
        if (!font) {
            LOGFONT f; memset(&f, 0, sizeof(f)); GetObject(GetStockObject(SYSTEM_FONT), sizeof(f), &f); f.lfWidth = 0;
            f.lfHeight = 13; font = CreateFontIndirect(&f); f.lfHeight = 28; big = CreateFontIndirect(&f);
        }
        old = SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(255, 255, 255));
        for (i = 0; i < g_lines; i++) { r.left = 10; r.right = W - 10; r.top = 2 + i * 34; r.bottom = r.top + 33; DrawText(dc, g_line[i], -1, &r, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX); }
        SelectObject(dc, big); SetTextColor(dc, RGB(255, 255, 0));
        r.left = 10; r.right = W - 10; r.top = H - 60; r.bottom = H - 10; DrawText(dc, g_title, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old); EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPWSTR cmd, int show)
{
    WNDCLASS wc; MSG msg; HANDLE t;
    (void)hp; (void)cmd; (void)show;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = WP; wc.hInstance = hi; wc.hbrBackground = CreateSolidBrush(RGB(0, 0, 0)); wc.lpszClassName = L"ITETEST";
    RegisterClass(&wc);
    g_wnd = CreateWindowEx(WS_EX_TOPMOST, L"ITETEST", L"ITETEST", WS_POPUP | WS_VISIBLE, 0, 0, W, H, NULL, NULL, hi, NULL);
    if (!g_wnd) return 1;
    ShowWindow(g_wnd, SW_SHOW); UpdateWindow(g_wnd);
    t = CreateThread(NULL, 0, work, NULL, 0, NULL);
    while (GetMessage(&msg, NULL, 0, 0)) { TranslateMessage(&msg); DispatchMessage(&msg); }
    if (t) { WaitForSingleObject(t, 5000); CloseHandle(t); }
    return 0;
}
