/* cpgps.c - see cpgps.h, and docs/VEHICLE-DATA.md for the blocks and messages. */
#include "cpgps.h"
#include "cplog.h"
#include <stdio.h>

#define PERIOD_MS 1000
#define ASK_MS    3000                  /* nothing new for so long: ask (again) */
#define LOST_MS   5000                  /* and for so long: there is no position */
#define NONE      0x7FFFFFFF

/* the unit's own messages: wParam = command << 16 | sender << 8 | length */
#define IPC_MSG   0x8096
#define FROM_NAV  (0x14 << 8)
#define POS_ON    ((0x47 << 16) | FROM_NAV)
#define SAT_ON    ((0x49 << 16) | FROM_NAV)

typedef struct {                        /* POSITIONINFO, 0x90 bytes. Degrees x 1e7, headings x 10, m/s x 10 */
    DWORD  head[2];
    double gpsLon, gpsLat, gpsHeading, gpsSpeed;
    double lon, lat, heading, speed;    /* 0x28 corrected */
    short  altitude;                    /* 0x48 */
    char   fix;                         /* 0x4a 'A' = the receiver has a position */
    BYTE   mode, other[0x28];
    WORD   year; BYTE month, day, hour, minute, second, pad;    /* 0x74 UTC */
    float  hdop, pdop;
    BYTE   rest[0x0c];
} pos_t;

static HANDLE g_wake, g_thread;
static volatile LONG g_on;
static cpgps_sink_t g_sink;
static void *g_ctx;
static const pos_t *g_pos;
static const BYTE  *g_sat;              /* POSITIONSAT; number of satellites at 0x24 */

static const void *openBlock(const WCHAR *name)
{
    const void *v; HANDLE m = CreateFileMapping(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 0, name);  /* size 0: only if it is there */
    if (!m) return NULL;
    v = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0);
    if (!v) CloseHandle(m);
    return v;
}

/* without jupiter's lock: until two copies are the same */
static int readPos(pos_t *p)
{
    pos_t again; int i;
    if (!g_pos) g_pos = (const pos_t *)openBlock(L"POSITIONINFO");
    if (!g_sat) g_sat = (const BYTE *)openBlock(L"POSITIONSAT");
    if (!g_pos) return 0;
    for (i = 0; i < 5; i++) {
        memcpy(p, g_pos, sizeof(*p)); memcpy(&again, g_pos, sizeof(again));
        if (!memcmp(p, &again, sizeof(again))) return 1;
    }
    return 0;
}

/* The request is never taken back: with a map on the unit the navigation may have asked as well, and would lose it */
static void ask(void)
{
    static int told; HWND j = FindWindow(L"jupiter", NULL);
    int ok = j && PostMessage(j, IPC_MSG, POS_ON, 0) && PostMessage(j, IPC_MSG, SAT_ON, 0);
    if (told++ < 3) cplog("cpgps: asked for positions: %s", ok ? "sent" : "NOT sent");
}

/* NONE for anything that is not a sane number, NaN included */
static int num(double v) { return v > -2.1e9 && v < 2.1e9 ? (int)v : NONE; }

static int sentence(char *to, const char *body)
{
    unsigned char sum = 0; const char *p;
    for (p = body; *p; p++) sum ^= (unsigned char)*p;
    return sprintf(to, "$%s*%02X\r\n", body, sum);
}

/* ddmm.mmmm */
static void angle(char *to, int v, int digits)
{
    unsigned u = v < 0 ? (unsigned)-v : (unsigned)v, m = u % 10000000 * 6 / 100;
    sprintf(to, digits == 3 ? "%03u%02u.%04u" : "%02u%02u.%04u", u / 10000000, m / 10000, m % 10000);
}

static int nmea(char *to, const pos_t *p)
{
    char b[128], la[16], lo[16]; int n, lat = num(p->lat), lon = num(p->lon), kn, hd, dop, gps = p->fix == 'A';
    if (lat == NONE || lon == NONE || lat < -900000000 || lat > 900000000 || lon < -1800000000 || lon > 1800000000 || (!lat && !lon)
        || p->year < 2020 || p->year > 2079 || p->month < 1 || p->month > 12 || p->day < 1 || p->day > 31
        || p->hour > 23 || p->minute > 59 || p->second > 60) return 0;
    kn = num(p->speed * 1.943844 + 0.5); if (kn == NONE || kn < 0 || kn > 3000) kn = 0;      /* knots x 10 */
    hd = num(p->heading); if (hd == NONE || hd < 0 || hd >= 3600) hd = 0;
    dop = num(p->hdop * 10); if (dop == NONE || dop < 5 || dop > 250) dop = gps ? 10 : 50;
    angle(la, lat, 2); angle(lo, lon, 3);
    /* quality 1 = GPS, 6 = dead reckoning; mode A / E likewise */
    sprintf(b, "GPGGA,%02u%02u%02u.00,%s,%c,%s,%c,%d,%02u,%d.%d,%d.0,M,0.0,M,,", p->hour, p->minute, p->second, la, lat < 0 ? 'S' : 'N',
            lo, lon < 0 ? 'W' : 'E', gps ? 1 : 6, !gps ? 0 : g_sat && g_sat[0x24] >= 3 && g_sat[0x24] <= 24 ? g_sat[0x24] : 8, dop / 10, dop % 10, p->altitude);
    n = sentence(to, b);
    sprintf(b, "GPRMC,%02u%02u%02u.00,A,%s,%c,%s,%c,%d.%d,%d.%d,%02u%02u%02u,,,%c", p->hour, p->minute, p->second, la, lat < 0 ? 'S' : 'N',
            lo, lon < 0 ? 'W' : 'E', kn / 10, kn % 10, hd / 10, hd % 10, p->day, p->month, p->year % 100, gps ? 'A' : 'E');
    return n + sentence(to + n, b);
}

static void session(void)
{
    static pos_t p, last; char s[300]; int n, seen = 0, had = 0, live = 0; DWORD now, news = GetTickCount(), asked = news;
    memset(&last, 0, sizeof(last));
    ask();
    while (g_on) {
        now = GetTickCount();
        if (readPos(&p) && memcmp(&p, &last, sizeof(p))) {
            if (seen++) news = now;                 /* the first one may be old */
            last = p;
        }
        if (now - news >= ASK_MS && now - asked >= ASK_MS) { asked = now; ask(); }
        /* dead reckoning alone counts once the receiver has had a position: at power-on it is only where the car was parked */
        if (seen > 1 && last.fix == 'A') had = 1;
        n = seen > 1 && had && now - news < LOST_MS ? nmea(s, &last) : 0;
        if (n) { if (!live) cplog("cpgps: position found, sending"); live = 1; if (g_on) g_sink(s, n, g_ctx); }
        else if (live) { cplog("cpgps: position lost"); live = 0; if (g_on) g_sink(s, 0, g_ctx); }
        WaitForSingleObject(g_wake, PERIOD_MS);
    }
}

static DWORD WINAPI gpsMain(LPVOID unused)
{
    (void)unused;
    for (;;) { if (g_on) session(); else WaitForSingleObject(g_wake, INFINITE); }
}

void cpgps_set(int on, cpgps_sink_t sink, void *ctx)
{
    if (!g_thread) {
        if (!on) return;
        if (sizeof(pos_t) != 0x90) return;
        g_sink = sink; g_ctx = ctx;
        if (!g_wake) g_wake = CreateEvent(NULL, FALSE, FALSE, NULL);
        if (g_wake) g_thread = CreateThread(NULL, 0, gpsMain, NULL, 0, NULL);
        if (!g_thread) { cplog("cpgps: no thread"); return; }
    }
    InterlockedExchange((LPLONG)&g_on, on);
    SetEvent(g_wake);
}
