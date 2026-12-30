/*
 * climprobe - is the car's climate state where we think it is, and does it mean what we think? Run it from a USB stick.
 *
 * It only reads the shared memory block that the stock climate screen reads; it sends nothing and changes nothing. Turn
 * the climate knobs while it runs: the screen shows our reading next to the raw bytes, the log keeps every change.
 * Log: \MD\climprobe_log.txt. Ends by itself after RUN_S seconds, or on a tap.
 */
#include <windows.h>
#include <stdio.h>
#include "../../app/cplink/cpdatc.h"

#define BLOCK    L"DatcRcvSharedMemory"
#define LOGFILE  L"\\MD\\climprobe_log.txt"
#define TICK_MS  200
#define RUN_S    300

static HANDLE g_map;
static const void *g_view;
static unsigned char g_last[DATC_BLOCK];
static DWORD g_t0, g_changes;
static WCHAR g_text[1000];

static void say(const char *fmt, ...)
{
    char b[600]; int n; DWORD d; HANDLE f; va_list ap;
    va_start(ap, fmt); n = _vsnprintf(b, sizeof(b) - 3, fmt, ap); va_end(ap);
    if (n < 0) n = sizeof(b) - 3;
    b[n++] = '\r'; b[n++] = '\n';
    f = CreateFile(LOGFILE, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    SetFilePointer(f, 0, NULL, FILE_END); WriteFile(f, b, (DWORD)n, &d, NULL); CloseHandle(f);
}

static int openBlock(void)
{
    if (g_view) return 1;
    /* size 0: opens the block if phoenix has made it and fails otherwise; it never makes one */
    g_map = CreateFileMapping(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 0, BLOCK);
    if (!g_map) return 0;
    g_view = MapViewOfFile(g_map, FILE_MAP_READ, 0, 0, 0);
    if (!g_view) { CloseHandle(g_map); g_map = NULL; return 0; }
    say("block found");
    return 1;
}

static char *tenths(char *b, int known, int v)
{
    if (!known) strcpy(b, "?");
    else sprintf(b, "%s%d.%d", v < 0 ? "-" : "", (v < 0 ? -v : v) / 10, (v < 0 ? -v : v) % 10);
    return b;
}
static char yes(const datc_t *d, int bit, int v) { return (char)(!(d->valid & bit) ? '?' : v ? '1' : '0'); }

static void tick(void)
{
    static int told = 0;
    unsigned char b[DATC_BLOCK]; datc_t d; char line[300], raw[40], a[12], p[12], o[12]; int n, i, at = 0;
    if (!openBlock()) {
        lstrcpy(g_text, L"climprobe: the unit has not made the climate block.\n\nTap to quit.");
        if (!told) { told = 1; say("no block"); }
        return;
    }
    memcpy(b, g_view, sizeof(b));
    if (g_changes && !memcmp(b, g_last, sizeof(b))) return;
    g_changes++;
    datc_decode(b, &d);
    sprintf(line, "on %c auto %c ac %c dual %c defrost %c | air %s%s%s%s | fan %c | driver %s%s passenger %s%s outside %s",
        yes(&d, DATC_POWER, d.power), yes(&d, DATC_AUTO, d.autoOn), yes(&d, DATC_AC, d.ac), yes(&d, DATC_DUAL, d.dual),
        yes(&d, DATC_DEFROST, d.defrost), d.valid & DATC_AIRFLOW ? "" : "?", d.airflow & DATC_AIR_FACE ? "face " : "",
        d.airflow & DATC_AIR_FLOOR ? "floor " : "", d.airflow & DATC_AIR_WINDSHIELD ? "windshield" : "",
        d.valid & DATC_FAN ? '0' + d.fan : '?',
        tenths(a, d.valid & DATC_DRIVER, d.driver), d.driverLimit == DATC_LIMIT_LO ? " LOW" : d.driverLimit ? " HIGH" : "",
        tenths(p, d.valid & DATC_PASSENGER, d.passenger), d.passengerLimit == DATC_LIMIT_LO ? " LOW" : d.passengerLimit ? " HIGH" : "",
        tenths(o, d.valid & DATC_OUTSIDE, d.outside));
    say("%6u ms: %s", (unsigned)(GetTickCount() - g_t0), line);
    at = wsprintf(g_text, L"climprobe   changes %u\n%hs\n\n", g_changes, line);
    for (n = 0; n < DATC_FRAMES; n++) {
        for (i = 0; i < DATC_SLOT; i++) sprintf(raw + i * 3, "%02X ", b[n * DATC_SLOT + i]);
        at += wsprintf(g_text + at, L"%hs%s", raw, n & 1 ? L"\n" : L"    ");
        if (g_changes == 1 || memcmp(b + n * DATC_SLOT, g_last + n * DATC_SLOT, DATC_SLOT)) say("           %s", raw);
    }
    lstrcpy(g_text + at, L"\nCompare with the climate panel. Tap to quit.");
    memcpy(g_last, b, sizeof(b));
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    static DWORD drawn = 0xFFFFFFFF;
    switch (m) {
    case WM_TIMER:
        tick();
        if (drawn != g_changes) { drawn = g_changes; InvalidateRect(h, NULL, TRUE); }
        if (GetTickCount() - g_t0 >= RUN_S * 1000) DestroyWindow(h);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps; RECT r; HDC dc = BeginPaint(h, &ps);
        GetClientRect(h, &r); InflateRect(&r, -12, -10);
        SetBkMode(dc, TRANSPARENT);
        DrawText(dc, g_text, -1, &r, DT_LEFT | DT_NOPREFIX | DT_WORDBREAK);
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
    wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = L"climprobe";
    wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    g_t0 = GetTickCount();
    say("---- climprobe ----");
    if (!RegisterClass(&wc)) { say("cannot start"); return 1; }
    h = CreateWindow(L"climprobe", L"climprobe", WS_VISIBLE | WS_POPUP | WS_BORDER, 20, 100, 760, 250, NULL, NULL, inst, NULL);
    if (!h) { say("no window"); return 1; }
    SetTimer(h, 1, TICK_MS, NULL);
    while (GetMessage(&msg, NULL, 0, 0)) DispatchMessage(&msg);
    say("end: block %s, %u changes", g_view ? "found" : "NOT found", (unsigned)g_changes);
    if (g_view) UnmapViewOfFile((LPVOID)g_view);
    if (g_map) CloseHandle(g_map);
    return 0;
}
