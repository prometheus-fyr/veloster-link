/* cpite.c - see cpite.h. The drivers' interface was read from this unit's mae_ite.dll, mempool.dll and VideoRenderer.dll. */
#include "cpite.h"
#include "cplog.h"

#define IOCTL_ITE   0x232008                    /* one job, returns when it is done */
#define IOCTL_ALLOC 0x220404
#define IOCTL_FREE  0x220408
#define REQ_BYTES   0x3a0
#define REQ_MAGIC   0x050903a0
#define TIMEOUT     1000

__declspec(dllimport) void CacheSync(int);      /* coredll; 4 = write the data cache back to memory */

static HANDLE g_ite = INVALID_HANDLE_VALUE, g_mem = INVALID_HANDLE_VALUE, g_go, g_done, g_thread;
static DWORD  g_req[REQ_BYTES / 4], g_took;
static volatile LONG g_stop, g_result;
static int    g_busy, g_dead;
static void (*g_then)(void *, int), *g_ctx;     /* what the job wants to have called when it is done */

DWORD cpite_us(void)
{
    static LARGE_INTEGER hz; LARGE_INTEGER t;
    if (!hz.QuadPart && (!QueryPerformanceFrequency(&hz) || !hz.QuadPart)) hz.QuadPart = 1;
    if (hz.QuadPart < 10000 || !QueryPerformanceCounter(&t)) return GetTickCount() * 1000;
    return (DWORD)(t.QuadPart / hz.QuadPart) * 1000000 + (DWORD)(t.QuadPart % hz.QuadPart * 1000000 / hz.QuadPart);
}

static DWORD WINAPI worker(LPVOID p)
{
    DWORD t; int ok;
    (void)p;
    while (WaitForSingleObject(g_go, INFINITE) == WAIT_OBJECT_0 && !g_stop) {
        t = cpite_us();
        CacheSync(4);
        ok = DeviceIoControl(g_ite, IOCTL_ITE, g_req, REQ_BYTES, NULL, 0, NULL, NULL);
        g_took = cpite_us() - t;
        InterlockedExchange((LPLONG)&g_result, ok ? 1 : 0);
        if (g_then) g_then(g_ctx, ok);
        SetEvent(g_done);
    }
    return 0;
}

int cpite_open(void)
{
    if (g_thread) return !g_dead;
    g_mem = CreateFile(L"MEM1:", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    g_ite = CreateFile(L"ITE1:", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (g_mem == INVALID_HANDLE_VALUE || g_ite == INVALID_HANDLE_VALUE) {
        cplog("cpite: MEM1: %s, ITE1: %s, err=%u", g_mem == INVALID_HANDLE_VALUE ? "no" : "ok", g_ite == INVALID_HANDLE_VALUE ? "no" : "ok", (unsigned)GetLastError());
        cpite_close();
        return 0;
    }
    g_stop = 0; g_busy = g_dead = 0;
    g_go = CreateEvent(NULL, FALSE, FALSE, NULL); g_done = CreateEvent(NULL, FALSE, FALSE, NULL);
    g_thread = g_go && g_done ? CreateThread(NULL, 0, worker, NULL, 0, NULL) : NULL;
    if (!g_thread) { cpite_close(); return 0; }
    /* above the caller's decoding, so that the next job starts at once, and level with the camera's (250): of two that wait for the
     * one answer the driver gives, the first is served */
    SetThreadPriority(g_thread, THREAD_PRIORITY_ABOVE_NORMAL);
    return 1;
}

void cpite_close(void)
{
    int stuck = 0;
    if (g_thread) {
        cpite_wait(NULL);
        InterlockedExchange((LPLONG)&g_stop, 1); SetEvent(g_go);
        stuck = WaitForSingleObject(g_thread, TIMEOUT) != WAIT_OBJECT_0;        /* then the driver still has our request */
        CloseHandle(g_thread); g_thread = NULL;
    }
    if (stuck) { cplog("cpite: the hardware never answered, its handles stay open"); return; }
    if (g_go) { CloseHandle(g_go); g_go = NULL; }
    if (g_done) { CloseHandle(g_done); g_done = NULL; }
    if (g_ite != INVALID_HANDLE_VALUE) { CloseHandle(g_ite); g_ite = INVALID_HANDLE_VALUE; }
    if (g_mem != INVALID_HANDLE_VALUE) { CloseHandle(g_mem); g_mem = INVALID_HANDLE_VALUE; }
}

/* regions of MEM1: to ask, one after the other. 1 is the one of the video players; never 2 (screen) and 4 (rear camera) */
static const DWORD g_regions[] = { 1, 0, 3 };

/* raw: 0 number of the block (out), 1 address, 2 physical address, 3 bytes, 4 flags (8 = not cached), 5 region */
int cpite_alloc(cpite_mem_t *m, DWORD bytes, int cached)
{
    DWORD got = 0; int i;
    for (i = 0; i < 3; i++) {
        memset(m, 0, sizeof(*m));
        m->raw[3] = bytes; m->raw[4] = cached ? 0 : 8; m->raw[5] = g_regions[i];
        if (DeviceIoControl(g_mem, IOCTL_ALLOC, m->raw, sizeof(m->raw), NULL, 0, &got, NULL) && m->raw[0] && m->raw[1] && m->raw[2]) break;
        cplog("cpite: no %u KB in memory region %u, err=%u (%x %x %x)", (unsigned)(bytes / 1024), (unsigned)g_regions[i], (unsigned)GetLastError(), (unsigned)m->raw[0], (unsigned)m->raw[1], (unsigned)m->raw[2]);
        if (m->raw[0]) DeviceIoControl(g_mem, IOCTL_FREE, m->raw, sizeof(m->raw), NULL, 0, &got, NULL);
    }
    if (i == 3) { memset(m, 0, sizeof(*m)); return 0; }
    m->p = (void *)m->raw[1]; m->phys = m->raw[2]; m->bytes = bytes;
    memset(m->p, 0, bytes);
    cplog("cpite: %u KB of region %u at %08x, physical %08x%s", (unsigned)(bytes / 1024), (unsigned)g_regions[i], (unsigned)m->raw[1], (unsigned)m->phys, cached ? "" : ", not cached");
    return 1;
}

void cpite_free(cpite_mem_t *m)
{
    DWORD got = 0;
    if (g_dead) return;                                         /* the hardware may still read or write there */
    if (m->p) DeviceIoControl(g_mem, IOCTL_FREE, m->raw, sizeof(m->raw), NULL, 0, &got, NULL);
    memset(m, 0, sizeof(*m));
}

/* source pixels per screen pixel, 16.16, a fraction rounded up to a multiple of 4 as the unit's own player does */
static DWORD ratio(int src, int dst)
{
    DWORD r = ((DWORD)src << 16) / (DWORD)dst;
    if (r & 0xffff || ((DWORD)src << 16) % (DWORD)dst) r = (r + 4) & ~3u;
    return r;
}

void cpite_request(DWORD *r, const cpite_job_t *j)
{
    int i, k;
    memset(r, 0, REQ_BYTES);
    r[0] = REQ_MAGIC; r[1] = 1;                                 /* 1: write the processor's cache back first */
    r[2] = ratio(j->w, j->dw); r[3] = ratio(j->h, j->dh);
    r[4] = r[2] == 0x10000 && r[3] == 0x10000;                  /* 1: no scaling */
    /* six filters (three colours, two directions) of 32 steps between two pixels; four weights, together 64. Plain linear ones */
    for (k = 0; k < 6; k++) for (i = 0; i < 32; i++) r[5 + 32 * k + i] = (DWORD)(2 * i) << 16 | (DWORD)(64 - 2 * i) << 8;
    /* full range BT.601, as y2r.c. Factors times 1024, bit 12 = minus; what is added times 16 */
    r[0x314 / 4] = 0x400; r[0x318 / 4] = 0;      r[0x31c / 4] = 0x59c;          /* red:   y, cb, cr */
    r[0x320 / 4] = 0x400; r[0x324 / 4] = 0x1160; r[0x328 / 4] = 0x12db;         /* green */
    r[0x32c / 4] = 0x400; r[0x330 / 4] = 0x717;  r[0x334 / 4] = 0;              /* blue */
    r[0x338 / 4] = 0xf4c9; r[0x33c / 4] = 0x877; r[0x340 / 4] = 0xf1d3;
    r[0x348 / 4] = 0x400;                                       /* 4:2:0 in three planes */
    r[0x34c / 4] = (DWORD)j->h << 16 | (DWORD)j->w;
    r[0x350 / 4] = j->y; r[0x354 / 4] = j->ys;
    r[0x358 / 4] = j->u; r[0x35c / 4] = j->cs;
    r[0x360 / 4] = j->v; r[0x364 / 4] = j->cs;
    r[0x368 / 4] = 8;                                           /* RGB 5:6:5 */
    r[0x36c / 4] = j->dh; r[0x370 / 4] = j->dst; r[0x374 / 4] = j->ds;
    r[0x37c / 4] = 1;
}

int cpite_wait(DWORD *us)
{
    if (us) *us = g_took;
    if (g_dead) return 0;
    if (!g_busy) return 1;
    if (WaitForSingleObject(g_done, TIMEOUT) != WAIT_OBJECT_0) {
        g_dead = 1; cplog("cpite: NO ANSWER from the hardware, not used again. Restart the unit");
        return 0;
    }
    g_busy = 0;
    if (us) *us = g_took;
    if (!g_result) { g_dead = 1; cplog("cpite: the driver refused the job"); return 0; }
    return 1;
}

int cpite_start(const cpite_job_t *j)
{
    if (!g_thread || !cpite_wait(NULL)) return 0;
    cpite_request(g_req, j);
    g_then = j->then; g_ctx = j->ctx;
    g_busy = 1; SetEvent(g_go);
    return 1;
}

int cpite_rescue(const cpite_job_t *j)
{
    if (g_thread) SetThreadPriority(g_thread, THREAD_PRIORITY_LOWEST);  /* the answer to this job is for the camera, not for us */
    return cpite_start(j) && cpite_wait(NULL);
}
