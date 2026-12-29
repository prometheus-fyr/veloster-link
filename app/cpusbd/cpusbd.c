/* cpusbd.c - see cpusbd.h for what this is and for the safety rules. */
#include <windows.h>
#include "cpusbd.h"

/* ---- the host stack of THIS unit (USBware 3.5.14.41). Every number is useless on any other build; the
 *      checksum over the whole code section is what makes it safe to use them. ---- */
#ifndef STACK_BASE                  /* the emulator test moves everything below 0x80000000 */
#define STACK_BASE      0xC0960000u
#define STACK_CRC       0x9A8FF4AEu
#define KERNEL_SPACE    0x80000000u
#endif
#define STACK_CODE      0x1000u
#define STACK_CODE_LEN  0x3C58Cu
#define FN(rva, ret, args)  ((ret (*) args)(STACK_BASE + (rva)))
#define VAR(rva)            (*(volatile DWORD *)(STACK_BASE + (rva)))

typedef void *dev_t, *usbdev_t, *iface_t, *pipe_t, *xfer_t;
typedef void (*xfer_done_t)(xfer_t, void *priv, int status);
typedef struct { void *data; void *resv1; void *resv2; } xbuf_t;

typedef struct {                    /* class driver methods, in the stack's order */
    int  (*probe)(dev_t);           /* 0 = not mine, else priority */
    int  (*attach)(dev_t);
    int  (*detach)(dev_t);
    void *suspend, *resume, *childGone, *resv6, *resv7, *deinit;     /* NULL is allowed for these */
} methods_t;

typedef struct {                    /* what the stack hands to probe and attach */
    DWORD    port, config, ifaceNo;
    DWORD    vendor, product, release;
    usbdev_t dev;                   /* 0x18 */
    iface_t  iface;                 /* 0x1C: NULL while the device as a whole is offered */
} attach_arg_t;

/* one big lock around the stack, not recursive: the stack's callbacks already hold it */
#define stackEnter      FN(0x0871C, void, (void))
#define stackLeave      FN(0x0873C, void, (void))
/* needed on top for adding a driver; call with the big lock held, it lets go of it while it waits */
#define topologyLock    FN(0x08C64, void, (void))
#define topologyUnlock  FN(0x08CAC, void, (void))
#define stackAlloc      FN(0x05300, void *, (DWORD size, DWORD zero))
#define stackFree       FN(0x05338, void, (void *))
#define registerDriver  FN(0x0B9DC, int, (int bus, const methods_t *, const char *name, int softc, void **handle))
#define attachArgs      FN(0x0BB10, attach_arg_t *, (dev_t))
#define ifaceDesc       FN(0x0E3FC, const BYTE *, (iface_t))
#define endpointDesc    FN(0x0E40C, const BYTE *, (iface_t, DWORD index))
#define openPipe        FN(0x0E8A4, int, (iface_t, DWORD address, DWORD exclusive, pipe_t *))
#define abortPipe       FN(0x0F754, void, (pipe_t))
#define closePipe       FN(0x0DB98, void, (pipe_t))
#define allocXfer       FN(0x0E0DC, xfer_t, (usbdev_t))
#define freeXfer        FN(0x0E1BC, void, (xfer_t))
#define setupXfer       FN(0x0E288, void, (xfer_t, pipe_t, void *priv, xbuf_t *, DWORD len, DWORD flags, DWORD ms, xfer_done_t))
#define startXfer       FN(0x0EA54, int, (xfer_t))
#define xferStatus      FN(0x0E3A8, void, (xfer_t, void **priv, void **buf, DWORD *count, int *status))
#define clearStall      FN(0x0F3E4, int, (pipe_t))      /* waits, letting go of the big lock */

#define VAR_BIGLOCK     0x3EB94u    /* semaphore; 0 until the stack is up */
#define VAR_DRIVERS     0x3EBA8u    /* list of registered class drivers */
#define UMASS_METHODS   0x3E72Cu    /* the stack's own mass-storage driver must be in that list */

#define BUS_USB         1
#define PRIO_MINE       0x11        /* vendor + product match, the highest the stack uses */
#define XFER_SHORT_OK   4
#define R_OK            0
#define R_STARTED       2
#define R_NOMEM         7
#define R_UNSUITABLE    6
#define R_STALLED       0x11

#define XFER_MAX        16384       /* a multiple of every bulk packet size */
#define READ_WAIT       900         /* the contract says <= 1000 */
#define WRITE_WAIT      1400        /* and <= 1500 */

enum { STEP_NONE, STEP_REGISTER, STEP_ENDPOINTS, STEP_OPEN_OUT, STEP_OPEN_IN, STEP_ALLOC,
       STEP_START_IN, STEP_IN, STEP_START_OUT, STEP_OUT, STEP_CLEAR };

typedef struct {
    pipe_t        pipe;
    xfer_t        xfer;
    xbuf_t        desc;
    BYTE         *buf;              /* from the stack's heap, once, never freed */
    HANDLE        done;             /* auto-reset */
    volatile LONG busy;             /* with the controller */
    volatile DWORD got;
    volatile int  status;
} chan_t;

static HINSTANCE         g_inst;
static cpd_status_t      g_st;
static CRITICAL_SECTION  g_rd, g_wr, g_ctl;     /* taken before the big lock, never inside it */
static chan_t            g_in, g_out;
static dev_t             g_dev;                 /* the interface we hold; changes only under the big lock */
static volatile LONG     g_gen;                 /* odd while attached */
static volatile LONG     g_users;               /* one reader/writer program at a time */
static DWORD             g_inOff, g_inLen;      /* received, not yet handed out (under g_rd) */
static void             *g_handle;

#define H_STATUS  1u                            /* open handle that can only ask for the status */

static void failed(int step, int rc) { g_st.lastStep = step; g_st.lastError = (DWORD)rc; }

/* ---- called by the stack, big lock held ---- */
static void xferDone(xfer_t x, void *priv, int status)
{
    chan_t *c = (chan_t *)priv; DWORD n = 0;
    xferStatus(x, NULL, NULL, &n, NULL);
    c->got = n; c->status = status;
    if (status != R_OK) failed(c == &g_in ? STEP_IN : STEP_OUT, status);
    InterlockedExchange((LPLONG)&c->busy, 0);
    SetEvent(c->done);
}

static int isDongle(const attach_arg_t *a)
{
    const BYTE *d;
    if (!a || !a->iface || a->vendor != 0x1314 || (a->product != 0x1520 && a->product != 0x1521)) return 0;
    d = ifaceDesc(a->iface);
    return d && d[5] == 0xFF && d[4] >= 2;      /* vendor class, at least two endpoints */
}

static int cpdProbe(dev_t dev)
{
    const attach_arg_t *a = attachArgs(dev);
    if (a && a->iface) { g_st.probes++; g_st.lastId = (a->vendor << 16) | (a->product & 0xFFFF); }
    return !g_dev && isDongle(a) ? PRIO_MINE : 0;
}

static void dropChan(chan_t *c)
{
    if (c->pipe) abortPipe(c->pipe);            /* runs xferDone for whatever was under way */
    if (c->pipe) closePipe(c->pipe);
    if (c->xfer) freeXfer(c->xfer);
    c->pipe = NULL; c->xfer = NULL;
}

static int cpdDetach(dev_t dev)
{
    if (dev != g_dev) return R_OK;
    if (g_gen & 1) InterlockedIncrement((LPLONG)&g_gen);    /* from here on nobody starts a transfer */
    g_st.attached = 0;
    dropChan(&g_in); dropChan(&g_out);
    g_dev = NULL;
    SetEvent(g_in.done); SetEvent(g_out.done);
    return R_OK;
}

static int cpdAttach(dev_t dev)
{
    const attach_arg_t *a = attachArgs(dev);
    const BYTE *d; DWORD i, n; int rc = R_UNSUITABLE, step = STEP_ENDPOINTS;

    if (g_dev || !isDongle(a)) return R_UNSUITABLE;
    g_dev = dev;
    g_st.epIn = g_st.epOut = g_st.packet = 0;
    n = ifaceDesc(a->iface)[4];
    for (i = 0; i < n; i++) {
        d = endpointDesc(a->iface, i);
        if (!d || (d[3] & 3) != 2) continue;                /* bulk only */
        if (d[2] & 0x80) { if (!g_st.epIn) { g_st.epIn = d[2]; g_st.packet = (d[4] | (d[5] << 8)) & 0x7FF; } }
        else if (!g_st.epOut) g_st.epOut = d[2];
    }
    if (!g_st.epIn || !g_st.epOut || !g_st.packet || XFER_MAX % g_st.packet) goto bad;
    step = STEP_OPEN_OUT; if ((rc = openPipe(a->iface, g_st.epOut, 1, &g_out.pipe)) != R_OK) goto bad;
    step = STEP_OPEN_IN;  if ((rc = openPipe(a->iface, g_st.epIn, 1, &g_in.pipe)) != R_OK) goto bad;
    step = STEP_ALLOC; rc = R_NOMEM;
    if (!(g_in.xfer = allocXfer(a->dev)) || !(g_out.xfer = allocXfer(a->dev))) goto bad;
    g_in.busy = g_out.busy = 0;
    ResetEvent(g_in.done); ResetEvent(g_out.done);
    g_st.attached = 1; g_st.attaches++;
    InterlockedIncrement((LPLONG)&g_gen);
    return R_OK;
bad:
    failed(step, rc);
    cpdDetach(dev);
    return rc;
}

static const methods_t g_methods = { cpdProbe, cpdAttach, cpdDetach };

/* ---- is this the stack we know? ---- */
static DWORD crc32(const BYTE *p, DWORD n)
{
    DWORD c = 0xFFFFFFFF; int k;
    while (n--) { c ^= *p++; for (k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1))); }
    return ~c;
}

static DWORD verify(void)
{
    DWORD node, i;
    if ((DWORD)verify < KERNEL_SPACE) return CPD_NOT_KERNEL;
    __try {
        g_st.crc = crc32((const BYTE *)(STACK_BASE + STACK_CODE), STACK_CODE_LEN);
        if (g_st.crc != STACK_CRC) return CPD_OTHER_STACK;
        if (!VAR(VAR_BIGLOCK)) return CPD_STACK_NOT_READY;
        /* node: [0] methods, [1] bus, [4] next */
        for (node = VAR(VAR_DRIVERS), i = 0; node >= KERNEL_SPACE && !(node & 3) && i < 64; i++) {
            const DWORD *p = (const DWORD *)node;
            if (p[0] == STACK_BASE + UMASS_METHODS && p[1] == BUS_USB) return CPD_OK;
            node = p[4];
        }
        return CPD_STACK_NOT_READY;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return CPD_NO_STACK;
    }
}

/* The stack keeps pointers into this DLL from now on, so it must never be unloaded. */
static int pinned(void)
{
    WCHAR p[MAX_PATH];
    return GetModuleFileName(g_inst, p, MAX_PATH) > 0 && LoadLibrary(p) != NULL;
}

static void hook(void)
{
    int rc;
    if (g_st.hooked) return;
    if ((g_st.verdict = verify()) != CPD_OK) return;
    if (!g_in.done)  g_in.done  = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (!g_out.done) g_out.done = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (!g_in.done || !g_out.done || !pinned()) { g_st.verdict = CPD_NO_MEMORY; return; }

    stackEnter();
    if (!g_in.buf)  g_in.buf  = (BYTE *)stackAlloc(XFER_MAX, 1);
    if (!g_out.buf) g_out.buf = (BYTE *)stackAlloc(XFER_MAX, 1);
    if (!g_in.buf || !g_out.buf) { stackLeave(); g_st.verdict = CPD_NO_MEMORY; return; }
    g_in.desc.data = g_in.buf; g_out.desc.data = g_out.buf;
    topologyLock();
    /* also offers us every device nobody has claimed, so a dongle that is already in is found here */
    rc = registerDriver(BUS_USB, &g_methods, "cpusbd", 4, &g_handle);
    topologyUnlock();
    stackLeave();
    if (rc != R_OK) { failed(STEP_REGISTER, rc); g_st.verdict = CPD_REGISTER_FAILED; return; }
    g_st.hooked = 1;
}

/* ---- transfers, from the calling program's threads ---- */

/* big lock held */
static int start(chan_t *c, DWORD len, DWORD flags, DWORD ms)
{
    int rc;
    c->got = 0; c->status = R_OK;
    ResetEvent(c->done);
    InterlockedExchange((LPLONG)&c->busy, 1);
    setupXfer(c->xfer, c->pipe, c, &c->desc, len, flags, ms, xferDone);
    rc = startXfer(c->xfer);
    if (rc == R_OK || rc == R_STARTED) return 1;
    InterlockedExchange((LPLONG)&c->busy, 0);
    failed(c == &g_in ? STEP_START_IN : STEP_START_OUT, rc);
    return 0;
}

/* After an error: get the endpoint going again, for the next open. */
static void recover(chan_t *c, LONG gen)
{
    int rc;
    if (c->status != R_STALLED) return;
    stackEnter();
    if (g_gen == gen && (rc = clearStall(c->pipe)) != R_OK) failed(STEP_CLEAR, rc);
    stackLeave();
}

static DWORD readSome(LONG gen, BYTE *to, DWORD cap)
{
    DWORD n; int ok = 1;
    if (g_inOff == g_inLen) {
        /* Ask for no more than the caller wants, rounded up to whole packets. A message whose length is a
         * multiple of the packet size ends without a short packet; a bigger request would keep its last
         * part back until the next message. A request that is still out from last time is waited for. */
        if (!g_in.busy && g_in.got == 0) {
            n = cap >= XFER_MAX ? XFER_MAX : (cap + g_st.packet - 1) / g_st.packet * g_st.packet;
            stackEnter();
            ok = g_gen == gen && start(&g_in, n, XFER_SHORT_OK, 0);
            stackLeave();
            if (!ok) return (DWORD)-1;
        }
        if (g_in.busy) WaitForSingleObject(g_in.done, READ_WAIT);
        if (g_gen != gen) return (DWORD)-1;
        if (g_in.busy) return 0;
        if (g_in.status != R_OK) { recover(&g_in, gen); g_in.got = 0; return (DWORD)-1; }
        g_inOff = 0; g_inLen = g_in.got; g_in.got = 0;
        g_st.bytesIn += g_inLen;
    }
    n = g_inLen - g_inOff; if (n > cap) n = cap;
    memcpy(to, g_in.buf + g_inOff, n);
    g_inOff += n;
    return n;
}

static DWORD writeAll(LONG gen, const BYTE *from, DWORD len)
{
    DWORD sent = 0, n, left, t0 = GetTickCount(); int ok;
    while (sent < len) {
        left = GetTickCount() - t0; if (left >= WRITE_WAIT) return (DWORD)-1;
        left = WRITE_WAIT - left;
        if (g_out.busy) {                                   /* the buffer still belongs to a transfer that timed out */
            WaitForSingleObject(g_out.done, left);
            if (g_out.busy || g_gen != gen) return (DWORD)-1;
            continue;
        }
        n = len - sent; if (n > XFER_MAX) n = XFER_MAX;     /* whole packets, so still one transfer on the wire */
        memcpy(g_out.buf, from + sent, n);
        stackEnter();
        ok = g_gen == gen && start(&g_out, n, 0, left);
        stackLeave();
        if (!ok) return (DWORD)-1;
        WaitForSingleObject(g_out.done, left + 50);         /* the stack takes the transfer back after "left" */
        if (g_out.busy || g_gen != gen) return (DWORD)-1;
        if (g_out.status != R_OK || g_out.got != n) { recover(&g_out, gen); return (DWORD)-1; }
        sent += n; g_st.bytesOut += n;
    }
    return len;
}

/* ---- stream interface ---- */
DWORD CPD_Init(LPCWSTR key, LPVOID ctx) { return 1; }       /* does nothing on purpose: see IOCTL_CPD_HOOK */
BOOL  CPD_Deinit(DWORD h) { return TRUE; }                  /* the class driver stays (and is pinned) until power-off */

DWORD CPD_Open(DWORD h, DWORD access, DWORD share)
{
    LONG gen;
    if (!(access & (GENERIC_READ | GENERIC_WRITE))) return H_STATUS;
    gen = g_gen;
    if (!(gen & 1)) { SetLastError(ERROR_DEV_NOT_EXIST); return 0; }
    if (InterlockedIncrement((LPLONG)&g_users) != 1) {
        InterlockedDecrement((LPLONG)&g_users); SetLastError(ERROR_BUSY); return 0;
    }
    EnterCriticalSection(&g_rd);
    g_inOff = g_inLen = 0; if (!g_in.busy) g_in.got = 0;    /* leftovers of the last session */
    LeaveCriticalSection(&g_rd);
    return (DWORD)gen + 2;                                  /* odd, never 0 or H_STATUS */
}

BOOL CPD_Close(DWORD h)
{
    if (h != H_STATUS) InterlockedDecrement((LPLONG)&g_users);
    return TRUE;
}

DWORD CPD_Read(DWORD h, LPVOID buf, DWORD len)
{
    DWORD n = (DWORD)-1;
    if (h == H_STATUS || !buf) { SetLastError(ERROR_INVALID_PARAMETER); return n; }
    if (!len) return 0;
    EnterCriticalSection(&g_rd);
    __try { n = readSome((LONG)h - 2, (BYTE *)buf, len); }
    __finally { LeaveCriticalSection(&g_rd); }
    if (n == (DWORD)-1) SetLastError(g_gen == (LONG)h - 2 ? ERROR_GEN_FAILURE : ERROR_DEV_NOT_EXIST);
    return n;
}

DWORD CPD_Write(DWORD h, LPCVOID buf, DWORD len)
{
    DWORD n = (DWORD)-1;
    if (h == H_STATUS || !buf) { SetLastError(ERROR_INVALID_PARAMETER); return n; }
    if (!len) return 0;
    EnterCriticalSection(&g_wr);
    __try { n = writeAll((LONG)h - 2, (const BYTE *)buf, len); }
    __finally { LeaveCriticalSection(&g_wr); }
    if (n == (DWORD)-1) SetLastError(g_gen == (LONG)h - 2 ? ERROR_GEN_FAILURE : ERROR_DEV_NOT_EXIST);
    return n;
}

DWORD CPD_Seek(DWORD h, long pos, DWORD how) { return (DWORD)-1; }

BOOL CPD_IOControl(DWORD h, DWORD code, PBYTE in, DWORD inLen, PBYTE out, DWORD outLen, PDWORD got)
{
    if ((code != IOCTL_CPD_VERIFY && code != IOCTL_CPD_HOOK) || !out || outLen < sizeof(g_st)) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    EnterCriticalSection(&g_ctl);
    if (code == IOCTL_CPD_HOOK) hook();
    else if (!g_st.hooked) g_st.verdict = verify();
    g_st.size = sizeof(g_st);
    LeaveCriticalSection(&g_ctl);
    memcpy(out, &g_st, sizeof(g_st));
    if (got) *got = sizeof(g_st);
    return TRUE;
}

BOOL WINAPI DllMain(HANDLE inst, DWORD why, LPVOID resv)
{
    if (why == DLL_PROCESS_ATTACH) {
        g_inst = (HINSTANCE)inst;
        InitializeCriticalSection(&g_rd); InitializeCriticalSection(&g_wr); InitializeCriticalSection(&g_ctl);
        DisableThreadLibraryCalls((HMODULE)inst);
    }
    return TRUE;
}
