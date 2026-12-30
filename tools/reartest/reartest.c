/*
 * reartest.exe - can the chip's colour converter (app/cplink/cpite.c) be left to the rear camera in time (app/cplink/cprear.c)?
 * Run itetest first; this one only makes sense when that was good. Stand still, foot on the brake.
 *
 * Step 1 only looks: shift to R, wait 5 seconds, shift back. It measures how long the camera takes to come on and how evenly its
 *        pictures follow. If the warning before the camera is too short, step 2 is left out.
 * Step 2 plays 60 pictures a second through the converter and a layer of the display (app/cplink/cplayer.c) while you do the same five times. The film has to stop before the camera
 *        begins, and the camera has to run as evenly as in step 1.
 *
 * Needs beside it: cpdec_t.dll, e2_60_800.h264. Log: \MD\cplink_log.txt. Tap = exit. A camera that stands still for a second is
 * helped on with one more job for the converter, and the test ends. No kronos commands, no registry changes.
 */
#include <windows.h>
#include "../../app/cpdec/cpdec_load.h"
#include "../../app/cplink/cplog.h"
#include "../../app/cplink/cplayer.h"
#include "../../app/cplink/cpite.h"
#include "../../app/cplink/cprear.h"
#include "../cpdectest/clip.h"

#define W 800
#define H 480
#define FILM 440                        /* lines of the film that can be seen; below it is the line of text */
#define TURNS 5
#define NOTICE 100                      /* ms between the gear and the camera that step 2 wants to see in step 1 */
#define REST 500                        /* ms the camera has to be off before the converter is used again */
#define STUCK 1000                      /* ms without a new picture; three times that for the first one, the camera is only being set up */
#define NLINE 10

static HWND  g_wnd;
static WCHAR g_line[NLINE][300], g_prompt[100];
static int   g_lines;
static volatile LONG g_quit, g_playing;
static cpdec_api_t g_api;
static cpite_mem_t g_dec, g_out;

static void say(const WCHAR *s)
{
    if (g_lines < NLINE) lstrcpy(g_line[g_lines++], s);
    cplog("reartest: %ls", s);
    if (!g_playing) InvalidateRect(g_wnd, NULL, TRUE);
}

static void prompt(const WCHAR *s)
{
    RECT r; r.left = 0; r.right = W; r.top = FILM; r.bottom = H;
    lstrcpy(g_prompt, s); cplog("reartest: > %ls", s);
    InvalidateRect(g_wnd, &r, TRUE);
}

/* What the camera does cannot be seen any more: end without coming back over its picture */
static void vanish(void) { cplog("reartest: ended out of sight"); InterlockedExchange((LPLONG)&g_quit, 1); PostMessage(g_wnd, WM_LBUTTONDOWN, 0, 0); }

static void nap(int ms) { for (; ms > 0 && !g_quit; ms -= 50) Sleep(50); }

/* ------------------------------------------------------------------ one time in reverse */
typedef struct { int camera, first, pics, gap, stuck, after, gone, lost; } turn_t;     /* ms since the gear was seen; -1 = never */

static void job(cpite_job_t *j, const cpdec_pic_t *p, DWORD dst)
{
    DWORD base = g_dec.phys - (DWORD)g_dec.p;
    j->y = (DWORD)p->y + base; j->u = (DWORD)p->u + base; j->v = (DWORD)p->v + base;
    j->ys = p->stride; j->cs = p->cstride; j->w = W; j->h = H;
    j->dst = dst; j->ds = W * 2; j->dw = W; j->dh = H; j->then = NULL;
}

/* The gear has just been seen in reverse, t0 = when. Nobody but the camera uses the converter now. Follows the camera until it
 * has been off for REST ms. help: what to give the converter if the camera waits for an answer that got lost */
static void follow(turn_t *r, DWORD t0, const cpite_job_t *help)
{
    DWORD now, last = cprear_picture(), changed = 0, on = 0, off = 0, p; int s, geared = 1;
    memset(r, 0, sizeof(*r)); r->camera = r->first = r->after = -1;
    while (!g_quit) {
        now = GetTickCount(); s = cprear_state(); p = cprear_picture();
        if (s & CPREAR_LOST) { r->lost = 1; return; }
        if (geared && !(s & CPREAR_GEAR)) { geared = 0; r->gone = (int)(now - t0); }
        if (s & CPREAR_CAMERA) {
            if (r->camera < 0) r->camera = (int)(now - t0);
            if (!on) { on = now; changed = now; }
            if (p != last) {
                if (r->first < 0) r->first = (int)(now - t0);
                else if ((int)(now - changed) > r->gap) r->gap = (int)(now - changed);
                changed = now; r->pics++;
            } else if (now - changed > (DWORD)(r->pics ? STUCK : 3 * STUCK) && !r->stuck) {
                r->stuck = 1; cplog("reartest: THE CAMERA STANDS STILL");
                if (help) { p = cpite_rescue(help); Sleep(200); cplog("reartest: one more job: %s, camera %s", p ? "done" : "no answer", cprear_picture() != last ? "goes on" : "still stands"); }
                p = cprear_picture(); changed = GetTickCount();
            }
        } else on = 0;
        last = p;
        if (s) off = 0;
        else if (!off) off = now | 1;
        else if ((int)(now - off) >= REST) { r->after = (int)(off - t0) - r->gone; return; }
        Sleep(5);
    }
}

/* out of the way of the camera, and back when it is off */
static void away(turn_t *r, DWORD t0, const cpite_job_t *help)
{
    cplayer_show(0); ShowWindow(g_wnd, SW_HIDE);
    follow(r, t0, help);
    if (r->lost) vanish();
    if (g_quit) return;
    ShowWindow(g_wnd, SW_SHOW); SetWindowPos(g_wnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    if (g_playing) { Sleep(100); cplayer_show(1); }
}

/* ------------------------------------------------------------------ step 1 */
static int look(turn_t *r)
{
    static WCHAR s[300]; DWORD t = GetTickCount(), p = cprear_picture(); int st;
    while ((st = cprear_state()) != 0 && GetTickCount() - t < 5000 && !g_quit) Sleep(50);
    if (st & CPREAR_GEAR) { say(L"already in reverse: shift to P and start again"); return 0; }
    if (st) { say(L"the camera program uses the converter all the time: step 2 is not possible"); return 0; }
    nap(500);
    if (cprear_picture() != p) cplog("reartest: the camera took a picture without the gear");
    prompt(L"STEP 1: shift to R, wait 5 seconds, back to P");
    for (t = GetTickCount(); (st = cprear_state()) == 0 && GetTickCount() - t < 120000 && !g_quit; ) Sleep(5);
    if (g_quit) return 0;
    if (!st) { say(L"no reverse gear seen for 2 minutes"); return 0; }
    t = GetTickCount();
    if (st != CPREAR_GEAR) { say(L"the camera came without a warning: step 2 is not possible"); return 0; }
    away(r, t, NULL);
    if (r->camera < 0) wsprintf(s, L"reverse was seen, but the camera did not come on");
    else wsprintf(s, L"step 1: camera on %d ms after the gear, first picture at %d, then %d pictures, longest gap %d ms. Off %d ms after the gear%s",
                  r->camera, r->first, r->pics, r->gap, r->after, r->stuck ? L". IT STOOD STILL" : L"");
    say(s);
    if (r->lost || r->stuck || r->pics < 30) { say(L"too few pictures of the camera (stay in R for 5 seconds): step 2 left out"); return 0; }
    if (r->camera < NOTICE) { say(L"too little warning before the camera: step 2 left out"); return 0; }
    return 1;
}

/* ------------------------------------------------------------------ step 2 */
typedef struct { int slot; DWORD when; } hand_t;
static void filled(void *ctx, int ok) { hand_t *h = (hand_t *)ctx; if (ok) cplayer_ready(h->slot, h->when); else cplayer_drop(h->slot); }

static int film(const turn_t *calm)
{
    static WCHAR s[300]; static int size[700]; static hand_t hand[8]; int len, off = 0, n, k = 0, cnt = 0, slot, turns = 0, good = 1, late = 0, margin = 99999, pics = 0, st; long base = 0;
    unsigned char *d = load(L"e2_60_800", L".h264", &len); void *dec; cpdec_pic_t *p, *before = NULL; cpite_job_t j, help; turn_t r;
    DWORD start, t, us, end, quiet = GetTickCount(), ask = 0, asked = 0;
    if (!d) { say(L"e2_60_800.h264 not found"); return 0; }
    for (n = 0; n < len && cnt < 700; n += size[cnt++]) size[cnt] = picture(d + n, len - n);
    memset(g_dec.p, 0, g_dec.bytes);
    dec = g_api.open(g_dec.p, W, H);
    if (!dec) { say(L"the decoder does not start"); return 0; }
    wsprintf(s, L"STEP 2: the same %d times. Done: 0", TURNS); prompt(s);
    cplayer_show(1);
    start = cpite_us();
    while (!g_quit && good && turns < TURNS) {
        if (GetTickCount() - quiet > 180000) { say(L"no reverse gear for 3 minutes"); break; }
        us = (DWORD)(pics - base) * 50000 / 3; t = cpite_us() - start;                  /* 60 a second */
        if ((int)(us - t) > 1500) Sleep((us - t) / 1000);
        n = g_api.decode(dec, d + off, size[k]);
        off += size[k]; if (++k == cnt) k = off = 0;
        pics++;
        if (n < 1 || (p = g_api.pic(dec)) == NULL) continue;
        if ((slot = cplayer_take(50)) < 0) continue;
        InterlockedIncrement((LPLONG)&p->hold);
        job(&j, p, cplayer_phys(slot));
        hand[slot].slot = slot; hand[slot].when = start + us + 33000; j.then = filled; j.ctx = &hand[slot];
        if (!cpite_wait(NULL)) { say(L"NO ANSWER from the converter. Restart the unit"); good = 0; break; }
        if (before) InterlockedDecrement((LPLONG)&before->hold);
        before = p;
        if ((int)(cpite_us() - start - us) > 33333) late++;
        /* the question right before the job: this is what an app has to do as well */
        t = cpite_us(); st = cprear_state(); ask += cpite_us() - t; asked++;
        if (!st) { if (!cpite_start(&j)) { say(L"NO ANSWER from the converter. Restart the unit"); good = 0; } continue; }
        cplayer_drop(slot);
        /* the job before this one is done already (cpite_wait), so the converter has been free since before "now" */
        end = GetTickCount();
        if (st & CPREAR_LOST) { say(L"the launcher or the camera program is gone"); good = 0; break; }
        job(&help, p, g_out.phys);
        away(&r, end, &help);
        if (g_quit) break;
        if (st & CPREAR_CAMERA) r.camera = 0;                   /* it was faster than we looked */
        if (r.camera < 0 && r.gone < 2000) cplog("reartest: only %d ms in reverse, no camera: not counted", r.gone);     /* on the way from P to D */
        else {
            turns++;
            if (r.camera >= 0 && r.camera < margin) margin = r.camera;
            good = !r.stuck && r.camera > 0 && r.pics > 0 && r.gap <= calm->gap + 100;
            wsprintf(s, L"%d: converter free %d ms before the camera, first picture at %d, %d pictures, longest gap %d ms, off %d ms after the gear: %s", turns,
                     r.camera, r.first, r.pics, r.gap, r.after, good ? L"good" : r.camera < 0 ? L"NO CAMERA" : r.stuck ? L"IT STOOD STILL" : L"NOT GOOD");
            say(s);
        }
        wsprintf(s, L"STEP 2: the same %d times. Done: %d", TURNS, turns); prompt(s);
        base = pics; start = cpite_us(); quiet = GetTickCount();
    }
    if (!cpite_wait(NULL)) good = 0;
    cplayer_show(0);
    if (!pics) pics = 1; if (!asked) asked = 1;
    wsprintf(s, L"RESULT: %s. %d of %d times in reverse, at least %d ms to spare. %d of %d pictures late, each question took %d us",
             good && turns == TURNS ? L"GOOD" : good ? L"not finished" : L"NOT GOOD", turns, TURNS, margin == 99999 ? 0 : margin, late, pics, (int)(ask / asked));
    say(s);
    VirtualFree(d, 0, MEM_RELEASE);
    return good && turns == TURNS;
}

static DWORD WINAPI work(LPVOID arg)
{
    turn_t calm;
    (void)arg;
    cplog("reartest: v5");
    if (!cprear_open()) { say(L"the launcher or the camera program is not the one known here: not possible"); goto out; }
    if (!cpdec_load(&g_api)) { say(L"cpdec_t.dll not found or of another version (it belongs beside this exe)"); goto out; }
    if (!cpite_open()) { say(L"the converter's drivers cannot be opened"); goto out; }
    if (!cpite_alloc(&g_out, W * H * 2, 0) || !cpite_alloc(&g_dec, g_api.need(W, H), 1)) { say(L"not enough video memory"); goto out; }
    if (!look(&calm) || g_quit) goto out;
    nap(1000);
    while (!g_quit && cprear_state()) Sleep(50);
    if (g_quit) goto out;
    if (!cplayer_open(W, H)) { say(L"the layer of the display does not work: step 2 left out"); goto out; }
    InterlockedExchange((LPLONG)&g_playing, 1); InvalidateRect(g_wnd, NULL, TRUE); Sleep(100);
    film(&calm);
out:
    InterlockedExchange((LPLONG)&g_playing, 0);
    cpite_wait(NULL); cplayer_close(); cpite_free(&g_dec); cpite_free(&g_out); cpite_close();
    cprear_close();
    prompt(L"done - tap to exit");
    InvalidateRect(g_wnd, NULL, TRUE);
    return 0;
}

static LRESULT CALLBACK WP(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_LBUTTONDOWN) { InterlockedExchange((LPLONG)&g_quit, 1); PostQuitMessage(0); return 0; }
    if (m == WM_ERASEBKGND && g_playing) return 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; int i; static HFONT font, big; HGDIOBJ old;
        if (!font) {
            LOGFONT f; memset(&f, 0, sizeof(f)); GetObject(GetStockObject(SYSTEM_FONT), sizeof(f), &f); f.lfWidth = 0;
            f.lfHeight = 14; font = CreateFontIndirect(&f); f.lfHeight = 28; big = CreateFontIndirect(&f);
        }
        old = SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(255, 255, 255));
        if (g_playing) {                                        /* the layer is seen where this colour is */
            HBRUSH b = CreateSolidBrush(cplayer_key());
            r.left = 0; r.right = W; r.top = 0; r.bottom = FILM; FillRect(dc, &r, b); DeleteObject(b);
        } else for (i = 0; i < g_lines; i++) { r.left = 10; r.right = W - 10; r.top = 4 + i * 40; r.bottom = r.top + 39; DrawText(dc, g_line[i], -1, &r, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX); }
        r.left = 0; r.right = W; r.top = FILM; r.bottom = H;
        FillRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
        SelectObject(dc, big); SetTextColor(dc, RGB(255, 255, 0));
        r.left = 10; DrawText(dc, g_prompt, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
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
    wc.lpfnWndProc = WP; wc.hInstance = hi; wc.hbrBackground = CreateSolidBrush(RGB(0, 0, 0)); wc.lpszClassName = L"REARTEST";
    RegisterClass(&wc);
    g_wnd = CreateWindowEx(WS_EX_TOPMOST, L"REARTEST", L"REARTEST", WS_POPUP | WS_VISIBLE, 0, 0, W, H, NULL, NULL, hi, NULL);
    if (!g_wnd) return 1;
    ShowWindow(g_wnd, SW_SHOW); UpdateWindow(g_wnd);
    t = CreateThread(NULL, 0, work, NULL, 0, NULL);
    while (GetMessage(&msg, NULL, 0, 0)) { TranslateMessage(&msg); DispatchMessage(&msg); }
    if (t) { WaitForSingleObject(t, 5000); CloseHandle(t); }
    return 0;
}
