/*
 * mictest - can cpview hear the microphone on this unit? Run it from a USB stick, no flashing, no dongle.
 * Records RECORD_S seconds the way cpview does it for Siri and writes \MD\mictest.wav. Speak while it says so.
 * Log: \MD\mictest_log.txt. A tap ends it.
 */
#include <windows.h>
#include <stdio.h>
#include "../../app/cplink/cpmic.h"

#define RATE      16000
#define RECORD_S  5
#define SHOW_S    10
#define TICK_MS   250

static short g_rec[RATE * RECORD_S];
static volatile LONG g_got;             /* samples */
static DWORD g_t0;
static int   g_done;
static WCHAR g_text[300];

static void say(const char *fmt, ...)
{
    char b[300]; int n; DWORD d; HANDLE f; va_list ap;
    va_start(ap, fmt); n = _vsnprintf(b, sizeof(b) - 3, fmt, ap); va_end(ap);
    if (n < 0) n = sizeof(b) - 3;
    b[n++] = '\r'; b[n++] = '\n';
    f = CreateFile(L"\\MD\\mictest_log.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    SetFilePointer(f, 0, NULL, FILE_END); WriteFile(f, b, (DWORD)n, &d, NULL); CloseHandle(f);
}

static void sink(const void *pcm, int len, int rate, void *ctx)
{
    LONG at = g_got; int n = len / 2;
    (void)rate; (void)ctx;
    if (n > (int)(sizeof(g_rec) / 2) - at) n = sizeof(g_rec) / 2 - at;
    memcpy(g_rec + at, pcm, n * 2);
    InterlockedExchange((LPLONG)&g_got, at + n);
}

static void save(void)
{
    DWORD h[11], bytes = (DWORD)g_got * 2, d; HANDLE f; int i, peak = 0;
    for (i = 0; i < g_got; i++) { int v = g_rec[i] < 0 ? -g_rec[i] : g_rec[i]; if (v > peak) peak = v; }
    h[0] = 0x46464952; h[1] = 36 + bytes; h[2] = 0x45564157; h[3] = 0x20746D66; h[4] = 16;      /* RIFF, WAVE, fmt */
    h[5] = 0x00010001; h[6] = RATE; h[7] = RATE * 2; h[8] = 0x00100002; h[9] = 0x61746164; h[10] = bytes;
    f = CreateFile(L"\\MD\\mictest.wav", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) { WriteFile(f, h, sizeof(h), &d, NULL); WriteFile(f, g_rec, bytes, &d, NULL); CloseHandle(f); }
    say("microphone: %d of %d samples, loudest %d of 32767 -> %s", (int)g_got, RATE * RECORD_S, peak,
        !g_got ? "NOTHING RECORDED" : peak < 200 ? "SILENCE" : "ok");
    g_done = !g_got ? 1 : peak < 200 ? 2 : 3;
}

static void tick(void)
{
    DWORD t = GetTickCount() - g_t0;
    if (!g_done) {
        wsprintf(g_text, L"mictest: SPEAK NOW   %u of %u s", g_got / RATE, RECORD_S);
        if (g_got >= RATE * RECORD_S || t >= (RECORD_S + 3) * 1000) { cpmic_set(0, sink, NULL); save(); }
        return;
    }
    lstrcpy(g_text, L"microphone: ");
    lstrcat(g_text, g_done == 1 ? L"NOTHING RECORDED" : g_done == 2 ? L"only silence" : L"ok, listen to mictest.wav");
    lstrcat(g_text, L"\n\nTap to quit.");
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_TIMER:
        tick(); InvalidateRect(h, NULL, TRUE);
        if (GetTickCount() - g_t0 >= (RECORD_S + SHOW_S) * 1000) DestroyWindow(h);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps; RECT r; HDC dc = BeginPaint(h, &ps);
        GetClientRect(h, &r); InflateRect(&r, -12, -10); SetBkMode(dc, TRANSPARENT);
        DrawText(dc, g_text, -1, &r, DT_LEFT | DT_NOPREFIX);
        EndPaint(h, &ps);
        return 0; }
    case WM_LBUTTONDOWN: DestroyWindow(h); return 0;
    case WM_DESTROY:     PostQuitMessage(0); return 0;
    }
    return DefWindowProc(h, m, w, l);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cmd, int nshow)
{
    WNDCLASS wc; MSG msg; HWND h;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = L"mictest";
    wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    say("---- mictest ----");
    if (!RegisterClass(&wc)) return 1;
    h = CreateWindow(L"mictest", L"mictest", WS_VISIBLE | WS_POPUP | WS_BORDER, 20, 80, 760, 160, NULL, NULL, inst, NULL);
    if (!h) return 1;
    g_t0 = GetTickCount();
    cpmic_set(RATE, sink, NULL);
    SetTimer(h, 1, TICK_MS, NULL);
    while (GetMessage(&msg, NULL, 0, 0)) DispatchMessage(&msg);
    cpmic_set(0, sink, NULL);
    Sleep(700);                         /* lets the microphone be closed */
    return 0;
}
