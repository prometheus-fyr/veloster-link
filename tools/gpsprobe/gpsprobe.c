/*
 * gpsprobe - does the unit hand out the car's position, and is it any good? Run it from a USB stick, no flashing.
 *
 * jupiter (the unit's GPS / dead-reckoning process) keeps the position in the shared memory POSITIONINFO for the
 * navigation. This only looks at that block: it does not touch the GPS port, sends no message, and does not even take
 * the block's lock (holding it could stall the navigation); it reads until two copies in a row are the same.
 * jupiter fills the block only after the navigation has asked for it, so the navigation must have started.
 *
 * The screen shows the exact position, to be compared with a phone. The log leaves it out on purpose, because it may be
 * passed on: there the position is cut to 0.1 degree and the movement is given in metres from the first position.
 * Log: \MD\gpsprobe_log.txt. Ends by itself after RUN_S seconds, or on a tap.
 */
#include <windows.h>
#include <stdio.h>

#define BLOCK    L"POSITIONINFO"
#define LOGFILE  L"\\MD\\gpsprobe_log.txt"
#define TICK_MS  200
#define LOG_MS   5000
#define RUN_S    180
#define NONE     0x7FFFFFFF

/* The block as jupiter writes it (0x90 bytes). Angles: degrees x 1e7, headings: degrees x 10, speeds: m/s x 10. */
typedef struct {
    WORD   valid;  WORD pad0; DWORD pad1;
    double gpsLon, gpsLat, gpsHeading, gpsSpeed;    /* 0x08 what the receiver says */
    double drLon, drLat, drHeading, drSpeed;        /* 0x28 with gyro and speed pulses */
    short  altitude;                                /* 0x48 */
    char   fix;                                     /* 0x4a 'A' = position found, 'V' = not */
    BYTE   mode;                                    /* 0x4b 2 or 4 */
    BYTE   other[0x28];                             /* 0x4c */
    WORD   year; BYTE month, day, hour, minute, second, pad2;   /* 0x74 UTC */
    float  hdop, pdop;                              /* 0x7c */
    BYTE   rest[0x0c];                              /* 0x84 */
} posinfo_t;

static HWND   g_wnd;
static HANDLE g_map;
static const void *g_view;
static posinfo_t g_last;
static DWORD  g_t0, g_logged, g_changes, g_torn;
static int    g_fixes, g_lon0 = NONE, g_lat0;
static WCHAR  g_text[700];

static void say(const char *fmt, ...)
{
    char b[400]; int n; DWORD d; HANDLE f; va_list ap;
    va_start(ap, fmt); n = _vsnprintf(b, sizeof(b) - 3, fmt, ap); va_end(ap);
    if (n < 0) n = sizeof(b) - 3;
    b[n++] = '\r'; b[n++] = '\n';
    f = CreateFile(LOGFILE, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    SetFilePointer(f, 0, NULL, FILE_END); WriteFile(f, b, (DWORD)n, &d, NULL); CloseHandle(f);
}

/* NONE for anything that is not a sane number, NaN included */
static int num(double v) { return v > -2.1e9 && v < 2.1e9 ? (int)v : NONE; }
static int kmh(double v) { int n = num(v * 0.36); return n; }

static int openBlock(void)
{
    if (g_view) return 1;
    /* size 0: opens the block if jupiter has made it and fails otherwise; it never makes one */
    g_map = CreateFileMapping(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 0, BLOCK);
    if (!g_map) return 0;
    g_view = MapViewOfFile(g_map, FILE_MAP_READ, 0, 0, 0);
    if (!g_view) { CloseHandle(g_map); g_map = NULL; return 0; }
    say("%6u ms: block found", (unsigned)(GetTickCount() - g_t0));
    return 1;
}

static int readBlock(posinfo_t *p)
{
    posinfo_t again; int i;
    for (i = 0; i < 5; i++) {
        memcpy(p, g_view, sizeof(*p));
        memcpy(&again, g_view, sizeof(again));
        if (!memcmp(p, &again, sizeof(again))) return 1;
        g_torn++;
    }
    return 0;
}

/* metres north / east of the first position with a fix */
static void moved(int lon, int lat, int *north, int *east)
{
    double x = lat * 1.7453292519943e-9, c = 1 - x * x / 2 + x * x * x * x / 24;    /* cosine, good to 1% up to 60 deg */
    *north = (int)((double)(lat - g_lat0) * 0.0111320);
    *east  = (int)((double)(lon - g_lon0) * 0.0111320 * c);
}

static const WCHAR *degrees(WCHAR *b, int v)
{
    unsigned u = v < 0 ? (unsigned)-v : (unsigned)v;
    if (v == NONE) lstrcpy(b, L"?");
    else wsprintf(b, L"%s%u.%06u", v < 0 ? L"-" : L"", u / 10000000, u % 10000000 / 10);
    return b;
}

static void tick(void)
{
    posinfo_t p; WCHAR a[20], b[20], c[20], d[20];
    int lon, lat, dlon, dlat, n = 0, e = 0, dn = 0, de = 0, here;
    DWORD ms = GetTickCount() - g_t0;

    if (!openBlock()) {
        lstrcpy(g_text, L"gpsprobe: the unit has not made the position block yet.\n\nIs the navigation running?\n\nTap to quit.");
        if (ms - g_logged >= LOG_MS) { g_logged = ms; say("%6u ms: no block", (unsigned)ms); }
        return;
    }
    if (!readBlock(&p)) return;
    if (memcmp(&p, &g_last, sizeof(p))) { g_last = p; g_changes++; if (p.fix == 'A') g_fixes++; }
    lon = num(p.gpsLon); lat = num(p.gpsLat); dlon = num(p.drLon); dlat = num(p.drLat);
    here = p.fix == 'A' && lon != NONE && lat != NONE;
    if (here && g_lon0 == NONE) { g_lon0 = lon; g_lat0 = lat; }
    if (here) moved(lon, lat, &n, &e);
    if (g_lon0 != NONE && dlon != NONE && dlat != NONE) moved(dlon, dlat, &dn, &de);

    wsprintf(g_text,
        L"gpsprobe: %s   updates %u\n\n"
        L"GPS  lat %s   lon %s\nDR   lat %s   lon %s\n\n"
        L"speed %d km/h (DR %d)   heading %d (DR %d)   altitude %d m\n"
        L"UTC %u-%02u-%02u %02u:%02u:%02u   mode %u\n\nCompare with a phone. Tap to quit.",
        p.fix == 'A' ? L"POSITION FOUND" : L"no position yet", g_changes,
        degrees(a, lat), degrees(b, lon), degrees(c, dlat), degrees(d, dlon),
        kmh(p.gpsSpeed), kmh(p.drSpeed), num(p.gpsHeading / 10), num(p.drHeading / 10), p.altitude,
        p.year, p.month, p.day, p.hour, p.minute, p.second, p.mode);

    if (ms - g_logged < LOG_MS && g_logged) return;
    g_logged = ms;
    say("%6u ms: valid %u fix %c mode %u updates %u | gps %d,%d (0.1 deg) moved N %d E %d m, %d km/h, heading %d | "
        "dr N %d E %d m, %d km/h, heading %d | alt %d hdop %d pdop %d (x10) | %u-%02u-%02u %02u:%02u:%02u",
        (unsigned)ms, p.valid, p.fix >= ' ' && p.fix < 127 ? p.fix : '?', p.mode, (unsigned)g_changes,
        lat == NONE ? NONE : lat / 1000000, lon == NONE ? NONE : lon / 1000000, n, e, kmh(p.gpsSpeed), num(p.gpsHeading / 10),
        dn, de, kmh(p.drSpeed), num(p.drHeading / 10), p.altitude, num(p.hdop * 10), num(p.pdop * 10),
        p.year, p.month, p.day, p.hour, p.minute, p.second);
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_TIMER:
        tick();
        InvalidateRect(h, NULL, TRUE);
        if (GetTickCount() - g_t0 >= RUN_S * 1000) DestroyWindow(h);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps; RECT r; HDC dc = BeginPaint(h, &ps);
        GetClientRect(h, &r); InflateRect(&r, -12, -10);
        SetBkMode(dc, TRANSPARENT);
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
    WNDCLASS wc; MSG msg;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = L"gpsprobe";
    wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    g_t0 = GetTickCount();
    say("---- gpsprobe ----");
    if (sizeof(posinfo_t) != 0x90 || !RegisterClass(&wc)) { say("cannot start"); return 1; }
    g_wnd = CreateWindow(L"gpsprobe", L"gpsprobe", WS_VISIBLE | WS_POPUP | WS_BORDER, 20, 80, 760, 260, NULL, NULL, inst, NULL);
    if (!g_wnd) { say("no window"); return 1; }
    SetTimer(g_wnd, 1, TICK_MS, NULL);
    while (GetMessage(&msg, NULL, 0, 0)) DispatchMessage(&msg);
    say("end: block %s, %u updates, %d of them with a position, %u torn reads",
        g_view ? "found" : "NOT found", (unsigned)g_changes, g_fixes, (unsigned)g_torn);
    if (g_view) UnmapViewOfFile((LPVOID)g_view);
    if (g_map) CloseHandle(g_map);
    return 0;
}
