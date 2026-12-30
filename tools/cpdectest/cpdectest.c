/*
 * cpdectest.exe - is the software decoder (cpdec.dll) right, and fast enough, on this unit? No dongle needed.
 *
 * Put cpdectest.exe, cpdec_t.dll (cpdec.dll under a name cpview does not use) and the clips (make_clips.py; .h264 plus .sum) in one folder on the USB stick
 * and start the exe from the CE Explorer. Each clip is decoded twice: once as fast as possible (time and
 * checksum), once at 30 pictures a second on the screen. Results: on the screen and in \MD\cplink_log.txt.
 * Tap = exit. Touches nothing on the unit: no kronos, no audio, no registry. DirectDraw only maps the screen memory.
 *
 * Reading it: "sum ok" = every picture is bit for bit what a PC decodes. "ms/picture" must stay clearly
 * below 33 for 30 pictures a second, sound and USB included.
 */
#include <windows.h>
#include "../../app/cpdec/cpdec_load.h"
#include "../../app/cplink/cplog.h"
#include "../../app/cplink/cpscreen.h"

#define W 800
#define H 480
static const WCHAR *g_clip[] = { L"c1_main", L"c2_high8x8", L"c3_high4x4", L"c4_intra8x8", L"c5_60fps", L"carplay" };
#define NCLIP 6
#define NLINE (2 * NCLIP + 1)
#define NWHOLE 20

static HWND  g_wnd;
static WCHAR g_line[NLINE][300];
static int   g_lines;
static int   g_direct;                 /* the screen memory can be written */
static volatile LONG g_quit;
static cpdec_api_t g_api;
static volatile LONG g_playing;         /* a clip is on the screen: no text now */

static void say(const WCHAR *s)
{
    if (g_lines < NLINE) lstrcpy(g_line[g_lines++], s);
    cplog("cpdectest: %ls", s);
    InvalidateRect(g_wnd, NULL, TRUE);
}

static unsigned char *load(const WCHAR *name, const WCHAR *ext, int *len)
{
    WCHAR p[MAX_PATH + 40]; int i, cut = -1; HANDLE f; DWORD n, got = 0; unsigned char *b = NULL;
    GetModuleFileName(NULL, p, MAX_PATH);
    for (i = 0; p[i]; i++) if (p[i] == L'\\') cut = i;
    lstrcpy(p + cut + 1, name); lstrcat(p, ext);
    f = CreateFile(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    n = GetFileSize(f, NULL);
    if (n && n < 16 * 1024 * 1024) b = (unsigned char *)VirtualAlloc(NULL, n + CPDEC_PAD, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (b && (!ReadFile(f, b, n, &got, NULL) || got != n)) { VirtualFree(b, 0, MEM_RELEASE); b = NULL; }
    CloseHandle(f);
    *len = (int)n;
    return b;
}

/* length of the first picture in p: up to the start code after its slice (one slice per picture) */
static int picture(const unsigned char *p, int n)
{
    int i, seen = 0;
    for (i = 0; i + 3 < n; i++)
        if (!p[i] && !p[i + 1] && p[i + 2] == 1) {
            if (seen) return i > 0 && !p[i - 1] ? i - 1 : i;
            if ((p[i + 3] & 31) == 5 || (p[i + 3] & 31) == 1) seen = 1;
            i += 3;
        }
    return n;
}

static unsigned hex(const unsigned char *p, int n)
{
    unsigned v = 0; int i;
    for (i = 0; i < n && i < 8; i++) {
        int c = p[i] | 32;
        v = v << 4 | (unsigned)(c >= 'a' ? c - 'a' + 10 : c - '0');
    }
    return v;
}

static void runClip(const WCHAR *name, HDC mdc, void *bits, void *other)
{
    static WCHAR s[300], s2[200]; unsigned char *d, *e; int len, elen = 0, off, n, r, pics = 0, errs = 0, late = 0;
    void *dec; DWORD hz = lstrcmp(name, L"c5_60fps") ? 30 : 60, slow = 0, t, t0, dms = 0, live, worst = 0, cms = 0, bms = 0, wc, wb, start; int b[CPDEC_BOX], blocks = 0, rects = 0, copied = 0, i, k; unsigned sum = CPDEC_SUM_SEED; HDC dc; LONG pitch2; void *scr2; const WCHAR *v;

    d = load(name, L".h264", &len);
    if (!d) { if (lstrcmp(name, L"carplay")) { wsprintf(s, L"%s: file not found", name); say(s); } return; }
    e = load(name, L".sum", &elen);
    dec = cpdec_create(&g_api, W, H);
    if (!dec) { say(L"no memory for the decoder"); VirtualFree(d, 0, MEM_RELEASE); return; }
    s2[0] = 0; InterlockedExchange((LPLONG)&g_playing, 1);
    dc = GetDC(g_wnd);
    for (off = 0; off < len && !g_quit; off += n) {             /* 1: speed and checksum */
        n = picture(d + off, len - off);
        t0 = GetTickCount(); r = g_api.decode(dec, d + off, n); dms += t = GetTickCount() - t0;
        if (r < 0) errs++;
        if (r > 0) {
            pics++; sum = g_api.sum(dec, sum);
            if (g_api.size(dec) == (W << 16 | H)) {
                t0 = GetTickCount(); i = g_api.update(dec, bits, W * 2, b); t0 = GetTickCount() - t0; cms += t0; t += t0;
                if (i > 0) {
                    blocks += b[CPDEC_BOX - 1]; rects += i; t0 = GetTickCount();
                    for (k = 0; k < 4 * i; k += 4) { copied += (b[k + 2] - b[k]) * (b[k + 3] - b[k + 1]); BitBlt(dc, b[k], b[k + 1], b[k + 2] - b[k], b[k + 3] - b[k + 1], mdc, b[k], b[k + 1], SRCCOPY); }
                    t0 = GetTickCount() - t0; bms += t0; t += t0;
                }
            }
            if (t > worst) worst = t;
        }
    }
    if (g_quit) { ReleaseDC(g_wnd, dc); return; }
    t0 = GetTickCount(); wc = wb = 0;                           /* the same for whole pictures: another bitmap each time */
    if (g_api.size(dec) == (W << 16 | H)) {
        for (i = 0; i < 10; i++) { g_api.update(dec, other, W * 2, b); g_api.update(dec, bits, W * 2, b); }
        wc = GetTickCount() - t0; t0 = GetTickCount();
        for (i = 0; i < 20; i++) BitBlt(dc, 0, 0, W, H, mdc, 0, 0, SRCCOPY);
        wb = GetTickCount() - t0;
    }
    BitBlt(dc, 0, 0, W, H, mdc, 0, 0, SRCCOPY);
    if (g_direct && g_api.size(dec) == (W << 16 | H)) {         /* the same without the bitmap in between */
        DWORD ms = 0; LONG pitch; void *scr;
        for (i = 0; i < NWHOLE && !g_quit; i++) {
            g_api.update(dec, other, W * 2, b);
            t0 = GetTickCount(); scr = cpscreen_lock(&pitch); if (!scr) break;
            g_api.update(dec, scr, pitch, b); cpscreen_unlock(); ms += GetTickCount() - t0;
        }
        if (i) wsprintf(s2, L"%s: straight to the screen: %u.%u ms for a whole picture (colour + copy: %u.%u)", name, ms / i, ms * 10 / i % 10, (wc + wb) / 20, (wc + wb) / 2 % 10);
    }
    live = 0; start = GetTickCount(); n = 0;
    for (off = 0, r = 0; off < len && !g_quit; off += n, r++) {  /* 2: as in real life */
        DWORD due = start + (DWORD)r * 1000 / hz, now;
        DWORD pic0 = GetTickCount();
        n = picture(d + off, len - off);
        g_api.decode(dec, d + off, n);
        t0 = GetTickCount();
        if (g_api.size(dec) != (W << 16 | H)) ;
        else if (g_direct && (scr2 = cpscreen_lock(&pitch2)) != NULL) { g_api.update(dec, scr2, (int)pitch2, b); cpscreen_unlock(); }
        else { i = g_api.update(dec, bits, W * 2, b); for (k = 0; k < 4 * i; k += 4) BitBlt(dc, b[k], b[k + 1], b[k + 2] - b[k], b[k + 3] - b[k + 1], mdc, b[k], b[k + 1], SRCCOPY); }
        now = GetTickCount(); live += now - t0;
        if (now - pic0 > 1000 / hz) slow++;
        if ((int)(now - due) > 33) late++; else if ((int)(due - now) > 0) Sleep(due - now);
    }
    ReleaseDC(g_wnd, dc); InterlockedExchange((LPLONG)&g_playing, 0);
    v = errs || !pics ? L"ERRORS" : !e ? L"no .sum file" : hex(e, elen) == sum ? L"sum ok" : L"SUM WRONG";
    if (!pics) pics = 1;
    wsprintf(s, L"%s: %d pictures, %d errors, %s (%08x). decode %u.%u + colour %u.%u + copy %u.%u ms/picture (%d%% changed, %d%% copied in %d pieces), worst %u, late %d. whole picture: colour %u.%u, copy %u.%u",
             name, pics, errs, v, sum, dms / pics, dms * 10 / pics % 10, cms / pics, cms * 10 / pics % 10, bms / pics, bms * 10 / pics % 10,
             blocks / (pics * 15), copied / (pics * (W * H / 100)), rects / pics, worst, late, wc / 20, wc / 2 % 10, wb / 20, wb / 2 % 10);
    say(s);
    if (s2[0]) { WCHAR t[90]; wsprintf(t, L". only what changed: %u.%u ms. at %u a second %u pictures took too long", live / pics, live * 10 / pics % 10, hz, slow); lstrcat(s2, t); say(s2); }
    VirtualFree(d, 0, MEM_RELEASE); if (e) VirtualFree(e, 0, MEM_RELEASE);
}

static DWORD WINAPI work(LPVOID p)
{
    struct { BITMAPINFOHEADER h; DWORD mask[3]; } bi; HDC dc, mdc; HBITMAP bmp; void *bits = NULL, *other; int i;
    (void)p;
    if (!cpdec_load(&g_api)) say(L"cpdec_t.dll not found or of another version (it belongs beside this exe)");
    else {
        memset(&bi, 0, sizeof(bi));
        bi.h.biSize = sizeof(bi.h); bi.h.biWidth = W; bi.h.biHeight = -H; bi.h.biPlanes = 1; bi.h.biBitCount = 16; bi.h.biCompression = BI_BITFIELDS;
        bi.mask[0] = 0xF800; bi.mask[1] = 0x07E0; bi.mask[2] = 0x001F;
        dc = GetDC(g_wnd); mdc = CreateCompatibleDC(dc); bmp = CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0); ReleaseDC(g_wnd, dc);
        other = VirtualAlloc(NULL, W * H * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        g_direct = cpscreen_open(W, H);
        if (mdc && bmp && bits && other) { SelectObject(mdc, bmp); for (i = 0; i < NCLIP && !g_quit; i++) runClip(g_clip[i], mdc, bits, other); }
        else say(L"no memory for the picture");
    }
    cpscreen_close();
    say(L"done - tap to exit");
    return 0;
}

static LRESULT CALLBACK WP(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_LBUTTONDOWN) { InterlockedExchange((LPLONG)&g_quit, 1); PostQuitMessage(0); return 0; }
    if (m == WM_ERASEBKGND && g_playing) return 1;
    if (m == WM_PAINT && g_playing) { ValidateRect(h, NULL); return 0; }
    if (m == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; int i;
        static HFONT font; HGDIOBJ old;
        if (!font) { LOGFONT f; memset(&f, 0, sizeof(f)); GetObject(GetStockObject(SYSTEM_FONT), sizeof(f), &f); f.lfHeight = 14; f.lfWidth = 0; font = CreateFontIndirect(&f); }
        old = SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(255, 255, 255));
        for (i = 0; i < g_lines; i++) { r.left = 10; r.right = W - 10; r.top = 4 + i * 36; r.bottom = r.top + 35; DrawText(dc, g_line[i], -1, &r, DT_LEFT | DT_WORDBREAK); }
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
    wc.lpfnWndProc = WP; wc.hInstance = hi; wc.hbrBackground = CreateSolidBrush(RGB(0, 0, 0)); wc.lpszClassName = L"CPDECTEST";
    RegisterClass(&wc);
    g_wnd = CreateWindowEx(WS_EX_TOPMOST, L"CPDECTEST", L"CPDECTEST", WS_POPUP | WS_VISIBLE, 0, 0, W, H, NULL, NULL, hi, NULL);
    if (!g_wnd) return 1;
    ShowWindow(g_wnd, SW_SHOW); UpdateWindow(g_wnd);
    t = CreateThread(NULL, 0, work, NULL, 0, NULL);
    while (GetMessage(&msg, NULL, 0, 0)) { TranslateMessage(&msg); DispatchMessage(&msg); }
    if (t) { WaitForSingleObject(t, 3000); CloseHandle(t); }
    return 0;
}
