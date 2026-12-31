/*
 * pcmtest.exe - is the app's own sound output (app/cplink/cpaudio.c) heard, without the dongle? Run it from the USB stick.
 *
 * audiotest found the amplifier source with PlaySound at 22050 Hz mono. A CarPlay session plays 44100 Hz stereo through
 * waveOut. This plays the same beeps in each format, fed in small pieces like the dongle does. Tap = next step.
 * Nothing on the unit is changed; phoenix is asked for source 3 every two seconds, as audiotest does.
 * Log: \MD\cplink_log.txt (cpaudio's lines too).
 */
#include <windows.h>
#include "../../app/cplink/cpaudio.h"
#include "../../app/cplink/cplog.h"

#define IPC_MSG  0x8096
#define PNX_WP   0x00020602
#define PIECE_MS 40

static const struct { int rate, ch; const WCHAR *name; } g_step[] = {
    { 22050, 1, L"1 of 4: 22050 mono" }, { 44100, 2, L"2 of 4: 44100 stereo (music)" },
    { 48000, 2, L"3 of 4: 48000 stereo" }, { 16000, 1, L"4 of 4: 16000 mono (Siri)" } };
#define STEPS (int)(sizeof(g_step) / sizeof(g_step[0]))
static volatile LONG g_now, g_quit;

static DWORD WINAPI player(LPVOID arg)
{
    static short b[48000 * PIECE_MS / 1000 * 2]; int was = -1, n = 0, i, c, k = 0; DWORD t0 = 0, amp = 0;
    (void)arg;
    while (!g_quit) {
        int s = g_now, rate, ch, len;
        if (s >= STEPS) break;
        rate = g_step[s].rate; ch = g_step[s].ch;
        if (s != was) {
            cpaudio_close();
            cplog("pcmtest: step %d: %d Hz x%d", s + 1, rate, ch);
            was = s; t0 = GetTickCount(); n = k = 0; amp = 0;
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
        cpaudio_feed(b, len * ch * 2, rate, ch, 16);
        n++;
        i = (int)(t0 + n * PIECE_MS - GetTickCount()) - 120;            /* 120 ms ahead */
        if (i > 0) Sleep(i);
    }
    cpaudio_close();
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
        DrawText(dc, L"Do you hear beeps? Remember it, then tap for the next step", -1, &r, DT_CENTER | DT_TOP | DT_SINGLELINE);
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
