/* cprear.c - see cprear.h. Addresses read from kronos.exe and layer_control.exe of this unit's firmware; both are always loaded
 * where they were linked. */
#include "cprear.h"
#include "cplog.h"

#define KRS_GEAR   0x000a9bf0   /* 1 while in reverse. Set before the timer that leads to the camera, cleared when out of reverse */
#define KRS_CODE   0x0005c064   /* PNX_RearGearOn, which sets it */
#define KRS_BYTES  0x110
#define KRS_SUM    0xafa1625a
#define LAY_THREAD 0x000155c4   /* 1 = the camera's threads exist (they start taking pictures at once) */
#define LAY_PAUSE  0x000155d4   /* 1 = they rest */
#define LAY_DST    0x00015594   /* its request to the converter: where the picture goes, one of four places in turn */
#define LAY_CODE   0x00011ecc   /* LC_OverlayStart, which clears LAY_PAUSE */
#define LAY_BYTES  0xcc
#define LAY_SUM    0xbf3a753f

static HANDLE g_krs, g_lay;
static int    g_lost;

static int rd(HANDLE h, DWORD at, void *to, DWORD n)
{
    DWORD got = 0;
    return h && ReadProcessMemory(h, (LPCVOID)at, to, n, &got) && got == n;
}

static HANDLE find(const WCHAR *name, DWORD code, DWORD bytes, DWORD want)
{
    static BYTE b[KRS_BYTES]; DWORD pid = 0, sum = 2166136261u, i; HANDLE h; HWND w = FindWindow(NULL, name);
    if (w) GetWindowThreadProcessId(w, &pid);
    h = pid ? OpenProcess(0, FALSE, pid) : NULL;
    if (!h && pid) h = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!h) { cplog("cprear: %ls: window %x, process %x, err=%u", name, (unsigned)w, (unsigned)pid, (unsigned)GetLastError()); return NULL; }
    if (!rd(h, code, b, bytes)) { cplog("cprear: %ls cannot be read, err=%u", name, (unsigned)GetLastError()); CloseHandle(h); return NULL; }
    for (i = 0; i < bytes; i++) sum = (sum ^ b[i]) * 16777619u;
    if (sum != want) { cplog("cprear: %ls is another version (%08x)", name, (unsigned)sum); CloseHandle(h); return NULL; }
    return h;
}

int cprear_open(void)
{
    if (g_krs && g_lay) return !g_lost;
    g_lost = 0;
    g_krs = find(L"kronos", KRS_CODE, KRS_BYTES, KRS_SUM);
    g_lay = find(L"layer_control", LAY_CODE, LAY_BYTES, LAY_SUM);
    if (!g_krs || !g_lay) { cprear_close(); return 0; }
    cplog("cprear: ok, state %d", cprear_state());
    return !g_lost;
}

void cprear_close(void)
{
    if (g_krs) { CloseHandle(g_krs); g_krs = NULL; }
    if (g_lay) { CloseHandle(g_lay); g_lay = NULL; }
}

int cprear_state(void)
{
    DWORD gear, on[(LAY_PAUSE - LAY_THREAD) / 4 + 1];
    if (g_lost || !rd(g_krs, KRS_GEAR, &gear, 4) || !rd(g_lay, LAY_THREAD, on, sizeof(on))) {
        if (!g_lost) cplog("cprear: cannot read any more, err=%u", (unsigned)GetLastError());
        g_lost = 1;
        return CPREAR_LOST;
    }
    return (gear ? CPREAR_GEAR : 0) | (on[0] && !on[(LAY_PAUSE - LAY_THREAD) / 4] ? CPREAR_CAMERA : 0);
}

DWORD cprear_picture(void)
{
    DWORD d = 0;
    rd(g_lay, LAY_DST, &d, 4);
    return d;
}
