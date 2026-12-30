/* cpscreen.c - see cpscreen.h. DirectDraw, shared (not exclusive) mode.
 * Windows CE 6 has fewer methods in its DirectDraw interfaces than eVC4's ddraw.h, so that header does not fit. The places
 * below were read from this unit's own ddraw.dll and libEGL.dll and checked on the unit. */
#include "cpscreen.h"
#include "cplog.h"

typedef struct {
    DWORD size, flags, height, width; LONG pitch, xpitch; DWORD backs, hz; void *mem; DWORD keys[8];
    struct { DWORD size, flags, fourcc, bits, r, g, b, a; } pf;
    DWORD caps, bytes;
} ddesc_t;                                                              /* 0x6c bytes */
typedef struct { void **vt; } com_t;
#define VT(o, off) ((o)->vt[(off) / 4])
typedef HRESULT (WINAPI *ddcreate_t)(void *, com_t **, void *);
typedef HRESULT (WINAPI *ddlevel_t)(com_t *, HWND, DWORD);              /* 0x44 */
typedef HRESULT (WINAPI *ddsurf_t)(com_t *, ddesc_t *, com_t **, void *);       /* 0x14 */
typedef HRESULT (WINAPI *ddslock_t)(com_t *, RECT *, ddesc_t *, DWORD, HANDLE); /* 0x4c */
typedef HRESULT (WINAPI *ddsunlock_t)(com_t *, RECT *);                 /* 0x68 */
typedef ULONG   (WINAPI *release_t)(com_t *);                           /* 0x08 */

static com_t *g_dd, *g_prim;
static int g_sw, g_sh, g_told;

void cpscreen_close(void)
{
    if (g_prim) { ((release_t)VT(g_prim, 8))(g_prim); g_prim = NULL; }
    if (g_dd)   { ((release_t)VT(g_dd, 8))(g_dd); g_dd = NULL; }
}

void cpscreen_unlock(void) { ((ddsunlock_t)VT(g_prim, 0x68))(g_prim, NULL); }

void *cpscreen_lock(LONG *pitch)
{
    ddesc_t d; HRESULT hr;
    if (!g_prim) return NULL;
    memset(&d, 0, sizeof(d)); d.size = sizeof(d);
    hr = ((ddslock_t)VT(g_prim, 0x4c))(g_prim, NULL, &d, 0, NULL);
    if (hr) { if (g_told++ < 5) cplog("cpscreen: Lock -> %08x", (unsigned)hr); return NULL; }
    if ((int)d.width != g_sw || (int)d.height != g_sh || !d.mem || d.pitch < g_sw * 2 || d.pitch > 8192 || (d.pitch & 3)
        || ((DWORD)d.mem & 3) || d.pf.bits != 16 || d.pf.r != 0xF800 || d.pf.g != 0x07E0 || d.pf.b != 0x001F) {
        if (g_told++ < 5)
            cplog("cpscreen: not usable: %ux%u pitch %d mem %08x bits %u masks %x %x %x", (unsigned)d.width, (unsigned)d.height,
                  (int)d.pitch, (unsigned)d.mem, (unsigned)d.pf.bits, (unsigned)d.pf.r, (unsigned)d.pf.g, (unsigned)d.pf.b);
        cpscreen_unlock();
        return NULL;
    }
    *pitch = d.pitch;
    return d.mem;
}

int cpscreen_open(int w, int h)
{
    HMODULE m = LoadLibrary(L"ddraw.dll"); ddcreate_t create; ddesc_t d; HRESULT hr; void *p; LONG pitch;
    g_sw = w; g_sh = h;
    if (sizeof(ddesc_t) != 0x6c) return 0;
    create = m ? (ddcreate_t)GetProcAddress(m, L"DirectDrawCreate") : NULL;
    if (!create) { cplog("cpscreen: no DirectDraw"); return 0; }
    hr = create(NULL, &g_dd, NULL);
    if (hr || !g_dd) { cplog("cpscreen: DirectDrawCreate -> %08x", (unsigned)hr); g_dd = NULL; return 0; }
    hr = ((ddlevel_t)VT(g_dd, 0x44))(g_dd, NULL, 0);                    /* share the screen */
    if (!hr) {
        memset(&d, 0, sizeof(d)); d.size = sizeof(d); d.flags = 1; d.caps = 0x40;       /* caps: the visible surface */
        hr = ((ddsurf_t)VT(g_dd, 0x14))(g_dd, &d, &g_prim, NULL);
    }
    if (hr || !g_prim) { cplog("cpscreen: no surface -> %08x", (unsigned)hr); g_prim = NULL; cpscreen_close(); return 0; }
    p = cpscreen_lock(&pitch);
    if (!p) { cpscreen_close(); return 0; }
    cpscreen_unlock();
    cplog("cpscreen: ok, pitch %d, memory %08x", (int)pitch, (unsigned)p);
    return 1;
}
