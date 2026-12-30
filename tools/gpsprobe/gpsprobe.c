/*
 * gpsprobe - does the unit hand out the car's position, and is it any good? Run it from a USB stick, no flashing.
 *
 * jupiter (the unit's GPS / dead-reckoning process) keeps the position in the shared memory POSITIONINFO for the
 * navigation. This only reads that block: it does not touch the GPS port and does not even take the block's lock
 * (holding it could stall the navigation); it reads until two copies in a row are the same.
 * jupiter fills the block only after the navigation has asked for it. Without a map the navigation is there but never asks.
 * So when nothing comes for WAIT_MS, this asks in its place, with the navigation's own message, and takes that back at the end.
 * To tell a deaf jupiter from a missing GPS signal it also asks for the satellites (POSITIONSAT) and watches the pulse block
 * (POSITIONDRV), which jupiter keeps going by itself.
 *
 * Screen and log give the exact position, to be compared with a phone: as a decimal number and as the degrees, minutes and
 * seconds a phone's compass shows. So the log says where the car was: do not pass it on.
 * Log: \MD\gpsprobe_log.txt. Ends by itself after RUN_S seconds, or on a tap.
 */
#include <windows.h>
#include <stdio.h>

#define BLOCK    L"POSITIONINFO"
#define LOGFILE  L"\\MD\\gpsprobe_log.txt"
#define TICK_MS  200
#define LOG_MS   5000
#define RUN_S    300
#define WAIT_MS  3000
#define ASK_MS   5000                   /* asks again this often until something arrives */

/* the unit's own messages: wParam = command << 16 | sender << 8 | length */
#define IPC_MSG  0x8096
#define FROM_NAV (0x14 << 8)
#define POS_ON   ((0x47 << 16) | FROM_NAV)
#define POS_OFF  ((0x48 << 16) | FROM_NAV)
#define SAT_ON   ((0x49 << 16) | FROM_NAV)
#define SAT_OFF  ((0x4a << 16) | FROM_NAV)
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
static int    g_asked;                  /* times */
static DWORD  g_askedAt;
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

/* the two other blocks, only to see whether and how often they change */
static struct { const WCHAR *name; int size; HANDLE map; const BYTE *view; BYTE last[0xb8]; DWORD changes; } g_side[2] = {
    { L"POSITIONSAT", 0xb8 }, { L"POSITIONDRV", 0x0c } };

static void look(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        if (!g_side[i].view) {
            g_side[i].map = CreateFileMapping(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 0, g_side[i].name);
            if (!g_side[i].map) continue;
            g_side[i].view = (const BYTE *)MapViewOfFile(g_side[i].map, FILE_MAP_READ, 0, 0, 0);
            if (!g_side[i].view) { CloseHandle(g_side[i].map); continue; }
            memcpy(g_side[i].last, g_side[i].view, g_side[i].size);
        } else if (memcmp(g_side[i].last, g_side[i].view, g_side[i].size)) {
            memcpy(g_side[i].last, g_side[i].view, g_side[i].size); g_side[i].changes++;
        }
    }
}

/* asks jupiter for positions if nobody else has */
static void ask(void)
{
    HWND j; DWORD ms = GetTickCount() - g_t0; BOOL ok;
    if (g_changes > 1 || (g_asked && ms - g_askedAt < ASK_MS) || ms < WAIT_MS) return;
    j = FindWindow(L"jupiter", NULL);
    ok = j && PostMessage(j, IPC_MSG, POS_ON, 0) && PostMessage(j, IPC_MSG, SAT_ON, 0);
    if (g_asked < 3) say("%6u ms: asked for positions: %s", (unsigned)ms, !j ? "jupiter is not running" : ok ? "sent" : "not sent");
    g_asked++; g_askedAt = ms;
}

static void takeBack(void)
{
    HWND j = FindWindow(L"jupiter", NULL);
    if (!g_asked || !j) return;
    say("request taken back: %s", PostMessage(j, IPC_MSG, SAT_OFF, 0) && PostMessage(j, IPC_MSG, POS_OFF, 0) ? "sent" : "not sent");
}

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

/* 37 15'25.1" the way a phone writes it */
static const WCHAR *dms(WCHAR *b, int v)
{
    unsigned u = v < 0 ? (unsigned)-v : (unsigned)v, m = u % 10000000 * 6, s = m % 1000000 * 6;
    if (v == NONE) lstrcpy(b, L"?");
    else wsprintf(b, L"%s%u%c%02u'%02u.%u\"", v < 0 ? L"-" : L"", u / 10000000, 0xB0, m / 1000000, s / 100000, s % 100000 / 10000);
    return b;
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
    posinfo_t p; WCHAR a[20], b[20], c[20], d[20], f[24], g[24];
    int lon, lat, dlon, dlat, n = 0, e = 0, dn = 0, de = 0, here;
    DWORD ms = GetTickCount() - g_t0;

    ask(); look();
    if (!openBlock()) {
        lstrcpy(g_text, L"gpsprobe: the unit has not made the position block yet.\n\nTap to quit.");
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
        L"GPS  lat %s   lon %s\n     %s   %s\nDR   lat %s   lon %s\n\n"
        L"speed %d km/h (DR %d)   heading %d (DR %d)   altitude %d m\n"
        L"UTC %u-%02u-%02u %02u:%02u:%02u   mode %u   satellites %u   asked %d   alive %u\n\n%s",
        p.fix == 'A' ? L"POSITION FOUND" : L"no position yet", g_changes,
        degrees(a, lat), degrees(b, lon), dms(f, lat), dms(g, lon), degrees(c, dlat), degrees(d, dlon),
        kmh(p.gpsSpeed), kmh(p.drSpeed), num(p.gpsHeading / 10), num(p.drHeading / 10), p.altitude,
        p.year, p.month, p.day, p.hour, p.minute, p.second, p.mode,
        g_side[0].last[0x24], g_asked, g_side[0].changes + g_side[1].changes,
        here ? L"Compare with a phone. Tap to quit." : L"Please wait, up to 5 minutes under open sky. Tap to quit.");

    if (ms - g_logged < LOG_MS && g_logged) return;
    g_logged = ms;
    say("%6u ms: satellites %u (fix %c, %u changes) pulse %u changes", (unsigned)ms, g_side[0].last[0x24],
        g_side[0].last[0] >= ' ' && g_side[0].last[0] < 127 ? g_side[0].last[0] : '?', (unsigned)g_side[0].changes, (unsigned)g_side[1].changes);
    say("%6u ms: valid %u fix %c mode %u updates %u | gps %ls,%ls moved N %d E %d m, %d km/h, heading %d | "
        "dr %ls,%ls N %d E %d m, %d km/h, heading %d | alt %d hdop %d pdop %d (x10) | %u-%02u-%02u %02u:%02u:%02u",
        (unsigned)ms, p.valid, p.fix >= ' ' && p.fix < 127 ? p.fix : '?', p.mode, (unsigned)g_changes,
        a, b, n, e, kmh(p.gpsSpeed), num(p.gpsHeading / 10),
        c, d, dn, de, kmh(p.drSpeed), num(p.drHeading / 10), p.altitude, num(p.hdop * 10), num(p.pdop * 10),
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
    g_wnd = CreateWindow(L"gpsprobe", L"gpsprobe", WS_VISIBLE | WS_POPUP | WS_BORDER, 20, 80, 760, 290, NULL, NULL, inst, NULL);
    if (!g_wnd) { say("no window"); return 1; }
    SetTimer(g_wnd, 1, TICK_MS, NULL);
    say("navigation %s", FindWindow(L"LGENavi", NULL) ? "running" : "not running");
    while (GetMessage(&msg, NULL, 0, 0)) DispatchMessage(&msg);
    takeBack();
    say("end: block %s, %u updates, %d of them with a position, %u torn reads",
        g_view ? "found" : "NOT found", (unsigned)g_changes, g_fixes, (unsigned)g_torn);
    say("end: satellites %u changes, pulse %u changes, asked %d times", (unsigned)g_side[0].changes, (unsigned)g_side[1].changes, g_asked);
    if (g_view) UnmapViewOfFile((LPVOID)g_view);
    if (g_map) CloseHandle(g_map);
    return 0;
}
