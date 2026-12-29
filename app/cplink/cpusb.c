/* cpusb.c - see cpusb.h for the driver contract and for why UWD1: is not used. */
#include "cpusb.h"
#include "cplog.h"

/* ---- the driver ---- */
static HANDLE statusHandle(void)
{
    return CreateFile(CPUSB_DEVICE, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
}

static int loadFrom(const WCHAR *path)
{
    if (GetFileAttributes(path) == 0xFFFFFFFF) return 0;
    if (RegisterDevice(CPD_PREFIX, CPD_INDEX, path, 0)) { cplog("cpusb: driver loaded from %ls", path); return 1; }
    cplog("cpusb: %ls is there but does not load, err=%u", path, (unsigned)GetLastError());
    return 0;
}

const char *cpusb_verdict(DWORD v)
{
    static const char *const t[] = { "unknown", "ok", "not in the kernel", "no host stack found", "a different host stack",
                                     "host stack not ready", "the stack refused the driver", "out of memory" };
    return v < sizeof(t) / sizeof(t[0]) ? t[v] : "?";
}

int cpusb_driver(int hook, cpd_status_t *st)
{
    WCHAR p[MAX_PATH + 16]; int i, cut = -1, ok = 0; DWORD n = 0; HANDLE h = statusHandle();
    memset(st, 0, sizeof(*st));
    if (h == INVALID_HANDLE_VALUE) {
        if (GetModuleFileName(NULL, p, MAX_PATH) > 0) {
            for (i = 0; p[i]; i++) if (p[i] == L'\\') cut = i;
            lstrcpy(p + cut + 1, L"cpusbd.dll");
            ok = loadFrom(p);
        }
        if (!ok) ok = loadFrom(L"\\Storage Card\\cpusbd.dll");
        if (!ok) return 0;
        h = statusHandle();
    }
    if (h == INVALID_HANDLE_VALUE) { cplog("cpusb: driver does not answer, err=%u", (unsigned)GetLastError()); return 0; }
    ok = DeviceIoControl(h, hook ? IOCTL_CPD_HOOK : IOCTL_CPD_VERIFY, NULL, 0, st, sizeof(*st), &n, NULL)
         && n == sizeof(*st) && st->size == sizeof(*st);
    CloseHandle(h);
    if (!ok) cplog("cpusb: driver status failed, err=%u", (unsigned)GetLastError());
    return ok;
}

/* One try per run: what refused once will refuse again. The mark is there only while joining: if the unit stopped in
 * that moment, the next boot finds it and goes without the driver once, so there is no boot loop. */
static int g_joined = 0;

/* what the driver sees, for the log: a line whenever it changes */
static void logStatus(void)
{
    static cpd_status_t old; cpd_status_t s;
    if (!g_joined || !cpusb_driver(0, &s)) return;
    if (s.probes == old.probes && s.lastId == old.lastId && s.attaches == old.attaches && s.attached == old.attached
        && s.lastError == old.lastError && s.lastStep == old.lastStep) return;
    old = s;
    cplog("cpusb: attached=%u (%u times), devices offered %u, last %04X:%04X, in %02X out %02X packet %u, rx %u tx %u, last error %u at step %u",
          (unsigned)s.attached, (unsigned)s.attaches, (unsigned)s.probes, (unsigned)(s.lastId >> 16), (unsigned)(s.lastId & 0xFFFF),
          (unsigned)s.epIn, (unsigned)s.epOut, (unsigned)s.packet, (unsigned)s.bytesIn, (unsigned)s.bytesOut,
          (unsigned)s.lastError, (unsigned)s.lastStep);
}

static void joinStack(void)
{
    static const WCHAR mark[] = L"\\Storage Card\\cpusb_joining.tmp";
    static int done = 0; cpd_status_t st; HANDLE f;
    if (done || GetFileAttributes(CPUSB_KILLFILE) != 0xFFFFFFFF) return;
    done = 1;
    if (GetFileAttributes(mark) != 0xFFFFFFFF) {
        DeleteFile(mark);
        cplog("cpusb: the unit stopped while joining last time. No driver this time, next boot tries again");
        return;
    }
    f = CreateFile(mark, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE) { DWORD n; WriteFile(f, "x", 1, &n, NULL); FlushFileBuffers(f); CloseHandle(f); }
    cplog("cpusb: joining the USB stack");
    if (cpusb_driver(1, &st)) {
        g_joined = st.hooked != 0;
        cplog("cpusb: %s, joined=%u, attached=%u, crc=%08X, last error %u at step %u", cpusb_verdict(st.verdict), (unsigned)st.hooked,
              (unsigned)st.attached, (unsigned)st.crc, (unsigned)st.lastError, (unsigned)st.lastStep);
    }
    DeleteFile(mark);
}

int cpusb_open(cpusb_t *u)
{
    static DWORD lastErr = 0xFFFFFFFF;       /* retried every few seconds: log only when the reason changes */
    joinStack();
    logStatus();
    u->dev = CreateFile(CPUSB_DEVICE, GENERIC_READ | GENERIC_WRITE,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (u->dev == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e != lastErr) { cplog("cpusb: CPD1: not available err=%u (no dongle, or the driver did not join)", (unsigned)e); lastErr = e; }
        return CPUSB_ERR_NODRIVER;
    }
    lastErr = 0xFFFFFFFF;
    cplog("cpusb: CPD1: open");
    return 0;
}

void cpusb_close(cpusb_t *u)
{
    if (u->dev != INVALID_HANDLE_VALUE) CloseHandle(u->dev);
    u->dev = INVALID_HANDLE_VALUE;
}

int cpusb_bulk_out(cpusb_t *u, const void *buf, int len)
{
    DWORD done = 0;
    if (u->dev == INVALID_HANDLE_VALUE) return CPUSB_ERR_STATE;
    if (!WriteFile(u->dev, buf, (DWORD)len, &done, NULL) || done != (DWORD)len) {
        cplog("cpusb: write %d failed, done=%u err=%u", len, (unsigned)done, (unsigned)GetLastError());
        return CPUSB_ERR_IO;
    }
    return 0;
}

int cpusb_bulk_in(cpusb_t *u, void *buf, int cap)
{
    DWORD got = 0;
    if (u->dev == INVALID_HANDLE_VALUE) return CPUSB_ERR_STATE;
    if (!ReadFile(u->dev, buf, (DWORD)cap, &got, NULL)) {
        cplog("cpusb: read failed err=%u", (unsigned)GetLastError());
        return CPUSB_ERR_IO;
    }
    return (int)got;
}
