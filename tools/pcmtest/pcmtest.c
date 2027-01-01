/*
 * pcmtest.exe - is the app's own sound output (app/cplink/cpaudio.c) heard, without the dongle? Run it from the USB stick.
 *
 * A CarPlay session sends music (stream 1) and directions (stream 2) at the same time, both often 48000 Hz stereo. Does the
 * unit play two outputs at once? Steps 1 and 2: a low tone that never stops, and high beeps over it. If the low tone breaks up or
 * goes away while it beeps, the unit does not mix. Then the beeps alone in each format, fed in small pieces like the dongle does.
 * Tap = next step.
 * The outputs stay open from step to step, as in the app: when they were closed after step 1, steps 2 to 6 were silent.
 * Restart the unit afterwards: the end of the program closes them, and the sound may be gone until then.
 * Nothing on the unit is changed; phoenix is asked for source 3 every two seconds, as audiotest does.
 * Log: \MD\cplink_log.txt (cpaudio's lines too).
 */
#include <windows.h>
#include "../../app/cplink/cpaudio.h"
#include "../../app/cplink/cplog.h"

#define IPC_MSG  0x8096
#define PNX_WP   0x00020602
#define PIECE_MS 40

static const struct { int low, rate, ch; const WCHAR *name, *ask; } g_step[] = {      /* low: also the low tone, 48000 Hz stereo */
    { 1, 48000, 2, L"1 of 6: low tone + beeps (music + directions)", L"Does the low tone go on, without breaks, while it beeps?" },
    { 1, 16000, 1, L"2 of 6: low tone + 16000 mono beeps", L"Does the low tone go on, without breaks, while it beeps?" },
    { 0, 22050, 1, L"3 of 6: 22050 mono", L"Do you hear beeps?" }, { 0, 44100, 2, L"4 of 6: 44100 stereo", L"Do you hear beeps?" },
    { 0, 48000, 2, L"5 of 6: 48000 stereo", L"Do you hear beeps?" }, { 0, 16000, 1, L"6 of 6: 16000 mono (Siri)", L"Do you hear beeps?" } };
#define STEPS (int)(sizeof(g_step) / sizeof(g_step[0]))
static volatile LONG g_now, g_quit;

static DWORD WINAPI player(LPVOID arg)
{
    static short b[48000 * PIECE_MS / 1000 * 2], a[48000 * PIECE_MS / 1000 * 2]; int was = -1, n = 0, i, c, k = 0, m = 0; DWORD t0 = 0, amp = 0;
    (void)arg;
    while (!g_quit) {
        int s = g_now, rate, ch, len;
        if (s >= STEPS) break;
        rate = g_step[s].rate; ch = g_step[s].ch;
        if (s != was) {
            cpaudio_end();
            cplog("pcmtest: step %d: %d Hz x%d%s", s + 1, rate, ch, g_step[s].low ? ", over the low tone" : "");
            was = s; t0 = GetTickCount(); n = k = m = 0; amp = 0;
        }
        if (GetTickCount() - amp >= 2000 || !amp) {
            HWND p = FindWindow(NULL, L"Phoenix");
            amp = GetTickCount();
            if (p) PostMessage(p, IPC_MSG, PNX_WP, 0x0103); else cplog("pcmtest: phoenix not found");
        }
        len = rate * PIECE_MS / 1000;
        for (i = 0; i < len; i++, k++) {            /* 735 Hz square wave, half a second on, half a second off */
            short v = (short)(k % rate < rate / 2 ? (k * 1470 / rate & 1 ? 8000 : -8000) : 0);
            for (c = 0; c < ch; c++) b[i * ch + c] = v;
            if (k >= rate * 2) k -= rate * 2;       /* no overflow in k * 1470 */
        }
        if (g_step[s].low) {                        /* 200 Hz triangle, 240 frames a turn */
            for (i = 0; i < 48 * PIECE_MS; i++, m = (m + 1) % 240) a[i * 2] = a[i * 2 + 1] = (short)((m < 120 ? m : 240 - m) * 150 - 9000);
            cpaudio_feed(a, sizeof(a), 48000, 2, 16, 1);
        }
        cpaudio_feed(b, len * ch * 2, rate, ch, 16, g_step[s].low ? 2 : 1);
        n++;
        i = (int)(t0 + n * PIECE_MS - GetTickCount());                  /* as fast as it is played, like the dongle */
        if (i > 0) Sleep(i);
    }
    cpaudio_end();
    return 0;
}

static LRESULT CALLBACK WP(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps; HDC dc; RECT r;
    switch (m) {
    case WM_PAINT:
        dc = BeginPaint(h, &ps); GetClientRect(h, &r); FillRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(255, 255, 255));
        r.top = r.bottom / 3;
        DrawText(dc, g_now < STEPS ? g_step[g_now].name : L"done", -1, &r, DT_CENTER | DT_TOP | DT_SINGLELINE);
        r.top += 60;
        DrawText(dc, g_now < STEPS ? g_step[g_now].ask : L"", -1, &r, DT_CENTER | DT_TOP | DT_SINGLELINE);
        r.top += 60;
        DrawText(dc, L"Remember it, then tap for the next step", -1, &r, DT_CENTER | DT_TOP | DT_SINGLELINE);
        EndPaint(h, &ps);
        return 0;
    case WM_LBUTTONDOWN:
        cplog("pcmtest: tap");
        if (InterlockedIncrement((LPLONG)&g_now) >= STEPS) DestroyWindow(h); else InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProc(h, m, wp, lp);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPWSTR cmd, int show)
{
    WNDCLASS wc; HWND h; MSG msg; HANDLE t;
    (void)hp; (void)cmd; (void)show;
    cplog("pcmtest: start");
    memset(&wc, 0, sizeof(wc)); wc.lpfnWndProc = WP; wc.hInstance = hi; wc.lpszClassName = L"PCMTEST";
    RegisterClass(&wc);
    h = CreateWindowEx(WS_EX_TOPMOST, L"PCMTEST", L"PCMTEST", WS_POPUP | WS_VISIBLE, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), NULL, NULL, hi, NULL);
    if (!h) return 1;
    UpdateWindow(h);
    t = CreateThread(NULL, 0, player, NULL, 0, NULL);
    while (GetMessage(&msg, NULL, 0, 0)) { TranslateMessage(&msg); DispatchMessage(&msg); }
    InterlockedExchange((LPLONG)&g_quit, 1);
    if (t) { WaitForSingleObject(t, 3000); CloseHandle(t); }
    cplog("pcmtest: end");
    return 0;
}
