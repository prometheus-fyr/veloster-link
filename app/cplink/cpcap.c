/* cpcap.c - see cpcap.h. */
#include "cpcap.h"
#include "cplog.h"

#define RING      (2 * 1024 * 1024)
#define CAP_FILE  (32 * 1024 * 1024)
#define CAP_MEDIA (22 * 1024 * 1024)        /* pictures and sound stop here: the rest is for everything else */
#define CAP_FREE  (32 * 1024 * 1024)
#define VIDEO_MAX (4 * 1024 * 1024)         /* for each session */
#define AUDIO_MAX (2 * 1024 * 1024)
#define MAGIC     0x31525043                /* CPR1 */
#define HEAD      24
#ifndef CAP_FLASH
#define CAP_FLASH L"\\Storage Card\\cpcap.bin"
#define CAP_ROOT  L"\\Storage Card"
#define CAP_STICK L"\\MD\\cpcap_00.bin"
#define CAP_DIGIT 10                        /* where the 00 is */
#define CAP_MARK  L"\\Storage Card\\cpcap.on"
#endif

static CRITICAL_SECTION g_lock;             /* the ring */
static BYTE  *g_ring;
static DWORD  g_in, g_out;                  /* running counts; in - out = bytes waiting */
static DWORD  g_lost;
static DWORD  g_video, g_audio;             /* bytes kept in this session */
static volatile LONG g_size, g_full, g_stick, g_state, g_on;
static HANDLE g_ev;

static void put(const void *p, DWORD n)
{
    DWORD at = g_in % RING, a = RING - at < n ? RING - at : n;
    memcpy(g_ring + at, p, a); memcpy(g_ring, (const BYTE *)p + a, n - a);
    g_in += n;
}

static void head(int kind, DWORD type, DWORD len, DWORD keep)
{
    DWORD h[6];
    h[0] = MAGIC; h[1] = GetTickCount(); h[2] = (DWORD)kind; h[3] = type; h[4] = len; h[5] = keep;
    put(h, HEAD);
}

void cpcap_add(int kind, DWORD type, const void *data, int len, int keep)
{
    if (!g_on || g_full || len < 0) return;
    if (!data || keep < 0) keep = 0;
    if (keep > len) keep = len;
    EnterCriticalSection(&g_lock);
    if (RING - (g_in - g_out) < (DWORD)keep + 2 * HEAD + 4) g_lost++;
    else {
        if (g_lost) { head(CAP_LOST, 0, 4, 4); put(&g_lost, 4); g_lost = 0; }
        head(kind, type, (DWORD)len, (DWORD)keep); put(data, (DWORD)keep);
    }
    LeaveCriticalSection(&g_lock);
    if (g_in - g_out > RING / 8) SetEvent(g_ev);
}

int cpcap_media(int video, int len)
{
    DWORD *n = video ? &g_video : &g_audio;
    if (!g_on || g_size > CAP_MEDIA || *n + len > (DWORD)(video ? VIDEO_MAX : AUDIO_MAX)) return 0;
    *n += len;
    return len;
}

int  cpcap_room(int len) { return !g_on || g_full || RING - (g_in - g_out) >= (DWORD)len + 4 * HEAD; }
void cpcap_session(void) { g_video = g_audio = 0; }
void cpcap_stick(int there) { if (InterlockedExchange((LPLONG)&g_stick, there) != there && g_ev) SetEvent(g_ev); }
int  cpcap_state(void) { return g_state; }

static HANDLE openFile(const WCHAR *path)
{
    DWORD n; HANDLE f = CreateFile(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return f;
    n = SetFilePointer(f, 0, NULL, FILE_END);
    if (!n && (!WriteFile(f, "CPCAP1\r\n", 8, &n, NULL) || n != 8)) { CloseHandle(f); return INVALID_HANDLE_VALUE; }
    InterlockedExchange((LPLONG)&g_size, (LONG)SetFilePointer(f, 0, NULL, FILE_END));
    return f;
}

static int room(void)
{
    ULARGE_INTEGER mine, all, left;
    return GetDiskFreeSpaceEx(CAP_ROOT, &mine, &all, &left) && (mine.HighPart || mine.LowPart > CAP_FREE);
}

/* a name on the stick that is not taken. 0 = none */
static int freeName(WCHAR *to)
{
    int i;
    lstrcpy(to, CAP_STICK);
    for (i = 1; i < 100; i++) {
        to[CAP_DIGIT] = (WCHAR)(L'0' + i / 10); to[CAP_DIGIT + 1] = (WCHAR)(L'0' + i % 10);
        if (GetFileAttributes(to) == 0xFFFFFFFF) return 1;
    }
    return 0;
}

/* copy, read back, and only then delete. 1 = moved, 0 = nothing there, -1 = failed: the file on the flash stays */
static int move(BYTE *a, DWORD cap)
{
    WCHAR to[32]; HANDLE s, d; DWORD n, m, left, size, half = cap / 2; int ok = 0;
    s = CreateFile(CAP_FLASH, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (s == INVALID_HANDLE_VALUE) return 0;
    size = left = GetFileSize(s, NULL);
    if (size <= 8 || size == 0xFFFFFFFF) { CloseHandle(s); return 0; }
    d = freeName(to) ? CreateFile(to, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL) : INVALID_HANDLE_VALUE;
    if (d != INVALID_HANDLE_VALUE) {
        while (left && ReadFile(s, a, cap, &n, NULL) && n && WriteFile(d, a, n, &m, NULL) && m == n) left -= n;
        if (!left && FlushFileBuffers(d)) {
            SetFilePointer(s, 0, NULL, FILE_BEGIN); SetFilePointer(d, 0, NULL, FILE_BEGIN);
            for (left = size; left; left -= n)
                if (!ReadFile(s, a, half, &n, NULL) || !n || !ReadFile(d, a + half, n, &m, NULL) || m != n || memcmp(a, a + half, n)) break;
            ok = !left;
        }
        CloseHandle(d);
        if (!ok) DeleteFile(to);
    }
    CloseHandle(s);
    cplog("cpcap: %u KB to the stick: %s", (unsigned)(size / 1024), ok ? "moved" : "FAILED, kept on the flash");
    return ok && DeleteFile(CAP_FLASH) ? 1 : -1;
}

static DWORD WINAPI writer(LPVOID unused)
{
    static BYTE b[65536]; HANDLE f = INVALID_HANDLE_VALUE; int on = 0, retry = 0, r; DWORD n, m, done; WCHAR name[32];
    (void)unused;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);    /* the picture comes first */
    for (;;) {
        WaitForSingleObject(g_ev, 1000);
        if (g_stick != on) {                                               /* a stick came or went */
            if (f != INVALID_HANDLE_VALUE) { CloseHandle(f); f = INVALID_HANDLE_VALUE; }
            on = g_stick; retry = 0;
            if (on) {
                InterlockedExchange((LPLONG)&g_state, CAP_MOVING);
                r = move(b, sizeof(b));
                InterlockedExchange((LPLONG)&g_state, !g_stick ? CAP_IDLE : r < 0 ? CAP_FAILED : CAP_MOVED);
            } else InterlockedExchange((LPLONG)&g_state, CAP_IDLE);
            InterlockedExchange((LPLONG)&g_size, 0); InterlockedExchange((LPLONG)&g_full, 0);
        }
        while (g_in != g_out && !g_full) {
            if (f == INVALID_HANDLE_VALUE) {
                if (retry && GetTickCount() - (DWORD)retry < 5000) break;
                if (on && freeName(name)) f = openFile(name);
                if (!on) f = room() ? openFile(CAP_FLASH) : INVALID_HANDLE_VALUE;
                if (f == INVALID_HANDLE_VALUE) { if (!retry) cplog("cpcap: no file, or too little room"); retry = (int)(GetTickCount() | 1); break; }
                retry = 0;
            }
            if (g_size >= CAP_FILE || (!on && !room())) {
                InterlockedExchange((LPLONG)&g_full, 1);
                cplog("cpcap: full at %u KB", (unsigned)(g_size / 1024));
                break;
            }
            EnterCriticalSection(&g_lock);
            n = g_in - g_out; done = g_out % RING;
            LeaveCriticalSection(&g_lock);
            if (n > RING - done) n = RING - done;
            if (n > sizeof(b)) n = sizeof(b);
            if (!WriteFile(f, g_ring + done, n, &m, NULL) || m != n) {      /* pulled out, or full */
                CloseHandle(f); f = INVALID_HANDLE_VALUE; retry = (int)(GetTickCount() | 1);
                cplog("cpcap: write failed, error %u", (unsigned)GetLastError());
                break;
            }
            InterlockedExchange((LPLONG)&g_size, g_size + (LONG)n);
            EnterCriticalSection(&g_lock); g_out += n; LeaveCriticalSection(&g_lock);
        }
        if (g_full) { EnterCriticalSection(&g_lock); g_out = g_in; LeaveCriticalSection(&g_lock); }
        if (f != INVALID_HANDLE_VALUE) FlushFileBuffers(f);                /* the power may go at any time */
    }
}

void cpcap_want(int on)
{
    HANDLE f;
    if ((GetFileAttributes(CAP_MARK) != 0xFFFFFFFF) == (on != 0)) return;
    if (!on) DeleteFile(CAP_MARK);
    else if ((f = CreateFile(CAP_MARK, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL)) != INVALID_HANDLE_VALUE) CloseHandle(f);
    cplog("cpcap: %s from the next start on", on ? "on" : "off");
}

void cpcap_start(void)
{
    HANDLE t; ULARGE_INTEGER mine, all, left; int want = GetFileAttributes(CAP_MARK) != 0xFFFFFFFF;
    if (g_ev || (!want && GetFileAttributes(CAP_FLASH) == 0xFFFFFFFF)) return;
    if (want && (g_ring = (BYTE *)VirtualAlloc(NULL, RING, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)) == NULL) return;
    g_ev = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (!g_ev) return;
    InitializeCriticalSection(&g_lock);
    t = CreateThread(NULL, 0, writer, NULL, 0, NULL);
    if (!t) return;
    CloseHandle(t);
    if (!want) return;
    if (GetDiskFreeSpaceEx(CAP_ROOT, &mine, &all, &left))
        cplog("cpcap: on, %u of %u MB free on the flash", (unsigned)(mine.QuadPart >> 20), (unsigned)(all.QuadPart >> 20));
    InterlockedExchange((LPLONG)&g_on, 1);
}
