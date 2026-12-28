/*
 * usbprobe.exe - ONE-SHOT read-only recon of the LG head unit (WinCE 6.0 / MIPS32 LE).
 *
 * Changes NO settings. Only reads state and writes a log, so it is safe to run.
 * It answers, in a single on-unit run, the Phase 1-2 "platform survey" questions from the
 * clean-room DESIGN.md, so one trip to the car verifies everything at once:
 *
 *   Q2  USBware vs Microsoft USB client layer -> can a vendor (0xFF bulk) dongle bind? (Route A vs B)
 *   Q1  on-unit H.264 / video decoder present & reachable?  (headline risk)
 *   Q4  DirectDraw hardware OVERLAY plane + YUV FOURCC support? (how we present video)
 *   Q6  app-launcher daemon cast, app-table registry, focus-IPC window classes
 *
 * Captured each run:
 *   - running PROCESSES (the Greek-myth daemon cast: kronos/phoenix/vulcan/...),
 *   - loaded MODULES (which decoder/usb/ddraw DLLs are live),
 *   - \Windows directory scan for decoder/video/ddraw/usb modules (incl. ones NOT loaded),
 *   - top-level WINDOWS (class + title + pid) -> focus/IPC targets,
 *   - DirectDraw caps: OVERLAY / OVERLAYSTRETCH / COLORKEY + video memory + YUV FOURCCs,
 *   - registry: Drivers\Active, Drivers\BuiltIn, Drivers\USB (+ClientDrivers/LoadClients),
 *               init (boot launch order), Software (vendor keys, Microsoft tree skipped),
 *               Software\Microsoft\DirectShow + DirectX (decoder filter registrations),
 *   - mounted volumes (\*)  -> \MD, \Storage Card, and what a dongle adds.
 *
 * Log is written NEXT TO THE EXE (whatever stick/volume you launched it from), e.g.
 *   \MD\usbprobe_log.txt  -- then just pull the stick and read it on a PC.
 * Fallbacks: \MD\, \Storage Card\, \ .
 *
 * BEST COVERAGE: run it TWICE if you can -
 *   (1) with ONLY the FAT stick in the USB port,
 *   (2) with the CarlinKit dongle in the port (stick can stay if there are two ports;
 *       if one port, run from the stick first, then re-plug the dongle and run again -
 *       the second run's log just overwrites, so rename log #1 first, OR run #2 writes a
 *       separate file because it cannot find the stick -> it lands in \ or \Storage Card).
 * The before/after diff of Drivers\Active, modules, and \* shows exactly what the dongle binds.
 *
 * Build: build.bat (extracted eVC4 CE 4.2 MIPSII toolchain). DirectDrawCreate is resolved
 * at run time, so no ddraw.lib dependency; toolhelp likewise. Everything degrades gracefully.
 */
#include <windows.h>
#include <tlhelp32.h>
#include <ddraw.h>
#include <stdio.h>

static HANDLE g_log = INVALID_HANDLE_VALUE;

static void L(const WCHAR *fmt, ...)
{
    WCHAR  b[1024];
    DWORD  n, w;
    va_list ap;
    va_start(ap, fmt);
    wvsprintf(b, fmt, ap);
    va_end(ap);
    n = lstrlen(b);
    if (g_log != INVALID_HANDLE_VALUE)
        WriteFile(g_log, b, n * sizeof(WCHAR), &w, NULL);   /* UTF-16LE */
}

/* case-insensitive ASCII "does name contain token" (token must be lowercase) */
static int ci_has(const WCHAR *name, const WCHAR *tok)
{
    WCHAR low[260];
    int i;
    for (i = 0; name[i] && i < 259; i++) {
        WCHAR c = name[i];
        if (c >= L'A' && c <= L'Z') c = (WCHAR)(c - L'A' + L'a');
        low[i] = c;
    }
    low[i] = 0;
    return wcsstr(low, tok) != NULL;
}

/* ---- running processes: the daemon cast (kronos/phoenix/vulcan/...) ---- */
typedef HANDLE (WINAPI *PFN_CTS)(DWORD, DWORD);
typedef BOOL   (WINAPI *PFN_P32)(HANDLE, LPPROCESSENTRY32);
typedef BOOL   (WINAPI *PFN_M32)(HANDLE, LPMODULEENTRY32);
typedef BOOL   (WINAPI *PFN_CLS)(HANDLE);

static HMODULE  g_th;
static PFN_CTS  g_cts;
static PFN_P32  g_p1, g_pN;
static PFN_M32  g_m1, g_mN;
static PFN_CLS  g_cls;

static int loadToolhelp(void)
{
    if (g_th) return 1;
    g_th = LoadLibrary(L"toolhelp.dll");
    if (!g_th) { L(L"  (toolhelp.dll absent: %u)\r\n", GetLastError()); return 0; }
    g_cts = (PFN_CTS)GetProcAddress(g_th, L"CreateToolhelp32Snapshot");
    g_p1  = (PFN_P32)GetProcAddress(g_th, L"Process32First");
    g_pN  = (PFN_P32)GetProcAddress(g_th, L"Process32Next");
    g_m1  = (PFN_M32)GetProcAddress(g_th, L"Module32First");
    g_mN  = (PFN_M32)GetProcAddress(g_th, L"Module32Next");
    g_cls = (PFN_CLS)GetProcAddress(g_th, L"CloseToolhelp32Snapshot");
    if (!g_cts || !g_cls) { L(L"  (toolhelp exports missing)\r\n"); return 0; }
    return 1;
}

static void dumpProcesses(void)
{
    HANDLE snap;
    PROCESSENTRY32 pe;
    L(L"\r\n== running processes (daemon cast) ==\r\n");
    if (!loadToolhelp() || !g_p1 || !g_pN) { L(L"  (process list unavailable)\r\n"); return; }
    snap = g_cts(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) { L(L"  (snapshot failed %u)\r\n", GetLastError()); return; }
    memset(&pe, 0, sizeof(pe)); pe.dwSize = sizeof(pe);
    if (g_p1(snap, &pe)) {
        do {
            L(L"  pid %5u  %s\r\n", pe.th32ProcessID, pe.szExeFile);
        } while (g_pN(snap, &pe));
    }
    g_cls(snap);
}

static void dumpModules(void)
{
    HANDLE snap;
    MODULEENTRY32 me;
    L(L"\r\n== loaded modules (all) ==\r\n");
    if (!loadToolhelp() || !g_m1 || !g_mN) { L(L"  (module list unavailable)\r\n"); return; }
    snap = g_cts(TH32CS_SNAPMODULE, 0);
    if (snap == INVALID_HANDLE_VALUE) { L(L"  (snapshot failed %u)\r\n", GetLastError()); return; }
    memset(&me, 0, sizeof(me)); me.dwSize = sizeof(me);
    if (g_m1(snap, &me)) {
        do {
            L(L"  %s  base 0x%08X\r\n", me.szModule, (DWORD)me.modBaseAddr);
        } while (g_mN(snap, &me));
    }
    g_cls(snap);
}

/* ---- top-level windows: class + title + owning pid (focus/IPC targets, §5 step 3) ---- */
static BOOL CALLBACK enumWndCb(HWND h, LPARAM lp)
{
    WCHAR cls[128], ttl[128];
    DWORD pid = 0;
    (void)lp;
    cls[0] = 0; ttl[0] = 0;
    GetClassName(h, cls, 128);
    GetWindowText(h, ttl, 128);
    GetWindowThreadProcessId(h, &pid);
    L(L"  hwnd 0x%08X pid %5u  class \"%s\"  title \"%s\"%s\r\n",
      (DWORD)h, pid, cls, ttl, IsWindowVisible(h) ? L"  [vis]" : L"");
    return TRUE;
}
static void dumpWindows(void)
{
    L(L"\r\n== top-level windows (class / title / pid) ==\r\n");
    EnumWindows(enumWndCb, 0);
}

/* ---- \Windows scan for decoder / video / ddraw / usb modules (incl. not-loaded) ---- */
static const WCHAR *g_toks[] = {
    L"h264", L"avc", L"vdec", L"venc", L"mpeg", L"mpg", L"divx", L"xvid", L"wmv",
    L"dshow", L"quartz", L"dmo", L"mft", L"omx", L"codec", L"video", L"movie",
    L"ddraw", L"ddhal", L"overlay", L"gpe", L"disp", L"dvd", L"mediaplayer",
    L"usb", L"ohci", L"ehci", L"hcd", L"ware", L"mass", L"scsi", L"serial",
    0
};
static void dumpWindowsDir(void)
{
    WIN32_FIND_DATA fd;
    HANDLE h;
    L(L"\r\n== \\Windows scan (decoder/video/ddraw/usb/storage names) ==\r\n");
    h = FindFirstFile(L"\\Windows\\*", &fd);
    if (h == INVALID_HANDLE_VALUE) { L(L"  (open \\Windows failed %u)\r\n", GetLastError()); return; }
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        {
            int i;
            for (i = 0; g_toks[i]; i++) {
                if (ci_has(fd.cFileName, g_toks[i])) {
                    L(L"  %s\r\n", fd.cFileName);
                    break;
                }
            }
        }
    } while (FindNextFile(h, &fd));
    FindClose(h);
}

/* ---- DirectDraw: overlay plane + YUV FOURCC (Q4, how we present video) ---- */
typedef HRESULT (WINAPI *PFN_DDC)(GUID FAR *, LPDIRECTDRAW FAR *, IUnknown FAR *);
static void dumpDDraw(void)
{
    HMODULE     dd;
    PFN_DDC     pCreate;
    LPDIRECTDRAW lpDD = NULL;
    DDCAPS      caps;
    HRESULT     hr;

    L(L"\r\n== DirectDraw caps (overlay plane / YUV) ==\r\n");
    dd = LoadLibrary(L"ddraw.dll");
    if (!dd) { L(L"  ddraw.dll absent (%u) -> no DirectDraw; GDI blit only\r\n", GetLastError()); return; }
    pCreate = (PFN_DDC)GetProcAddress(dd, L"DirectDrawCreate");
    if (!pCreate) { L(L"  DirectDrawCreate missing\r\n"); FreeLibrary(dd); return; }
    hr = pCreate(NULL, &lpDD, NULL);
    if (FAILED(hr) || !lpDD) { L(L"  DirectDrawCreate failed hr=0x%08X\r\n", (DWORD)hr); FreeLibrary(dd); return; }

    memset(&caps, 0, sizeof(caps));
    caps.dwSize = sizeof(caps);
    hr = IDirectDraw_GetCaps(lpDD, &caps, NULL);
    if (SUCCEEDED(hr)) {
        L(L"  dwCaps      = 0x%08X\r\n", caps.dwCaps);
        L(L"  OVERLAY        : %s\r\n", (caps.dwCaps & DDCAPS_OVERLAY)        ? L"YES" : L"no");
        L(L"  OVERLAYSTRETCH : %s\r\n", (caps.dwCaps & DDCAPS_OVERLAYSTRETCH) ? L"YES" : L"no");
        L(L"  OVERLAYFOURCC  : %s\r\n", (caps.dwCaps & DDCAPS_OVERLAYFOURCC)  ? L"YES" : L"no");
        L(L"  COLORKEY       : %s\r\n", (caps.dwCaps & DDCAPS_COLORKEY)       ? L"YES" : L"no");
        L(L"  BLTSTRETCH     : %s\r\n", (caps.dwCaps & DDCAPS_BLTSTRETCH)     ? L"YES" : L"no");
        L(L"  dwVidMemTotal = %u  dwVidMemFree = %u\r\n", caps.dwVidMemTotal, caps.dwVidMemFree);
    } else {
        L(L"  GetCaps failed hr=0x%08X\r\n", (DWORD)hr);
    }

    /* YUV FOURCCs the overlay accepts (YUY2/UYVY/YV12/NV12...) */
    {
        DWORD num = 0;
        hr = IDirectDraw_GetFourCCCodes(lpDD, &num, NULL);
        L(L"  FOURCC count = %u (hr=0x%08X)\r\n", num, (DWORD)hr);
        if (SUCCEEDED(hr) && num > 0 && num < 256) {
            DWORD *arr = (DWORD *)LocalAlloc(LPTR, num * sizeof(DWORD));
            if (arr) {
                DWORD got = num, j;
                if (SUCCEEDED(IDirectDraw_GetFourCCCodes(lpDD, &got, arr))) {
                    for (j = 0; j < got; j++) {
                        WCHAR fc[8];
                        DWORD v = arr[j];
                        fc[0] = (WCHAR)( v        & 0xFF);
                        fc[1] = (WCHAR)((v >> 8)  & 0xFF);
                        fc[2] = (WCHAR)((v >> 16) & 0xFF);
                        fc[3] = (WCHAR)((v >> 24) & 0xFF);
                        fc[4] = 0;
                        L(L"    FOURCC %s (0x%08X)\r\n", fc, v);
                    }
                }
                LocalFree(arr);
            }
        }
    }
    IDirectDraw_Release(lpDD);
    FreeLibrary(dd);
}

/* ---- registry dump ---- */
static void dumpKey(HKEY root, const WCHAR *path, int depth, int maxdepth)
{
    HKEY  k;
    DWORD i, type, nlen, dlen;
    WCHAR name[256];
    BYTE  data[512];
    WCHAR ind[20]; int d;
    for (d = 0; d < depth && d < 9; d++) { ind[d*2]=L' '; ind[d*2+1]=L' '; }
    ind[(depth<9?depth:9)*2] = 0;

    if (RegOpenKeyEx(root, path, 0, KEY_READ, &k) != ERROR_SUCCESS) {
        L(L"%s[%s] (open failed)\r\n", ind, path); return;
    }
    for (i = 0; ; i++) {
        nlen = 256; dlen = sizeof(data);
        if (RegEnumValue(k, i, name, &nlen, NULL, &type, data, &dlen) != ERROR_SUCCESS) break;
        if (type == REG_SZ || type == REG_MULTI_SZ) {
            ((WCHAR *)data)[(sizeof(data)/sizeof(WCHAR))-1] = 0;
            L(L"%s  %s = \"%s\"\r\n", ind, name, (WCHAR *)data);
        } else if (type == REG_DWORD) {
            L(L"%s  %s = 0x%08X\r\n", ind, name, *(DWORD *)data);
        } else {
            L(L"%s  %s = (type %u, %u bytes)\r\n", ind, name, type, dlen);
        }
    }
    for (i = 0; ; i++) {
        WCHAR sub[256], full[700];
        nlen = 256;
        if (RegEnumKeyEx(k, i, sub, &nlen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        L(L"%s  <%s>\r\n", ind, sub);
        /* never recurse the giant Microsoft tree under Software */
        if (depth < maxdepth && lstrcmpi(sub, L"Microsoft") != 0) {
            wsprintf(full, L"%s\\%s", path, sub);
            dumpKey(root, full, depth + 1, maxdepth);
        }
    }
    RegCloseKey(k);
}

/* ---- Microsoft USBD client layer present? (Q2) ---- */
static void checkUsbd(void)
{
    HMODULE u;
    L(L"\r\n== Microsoft USBD client layer (Q2: Route A feasibility) ==\r\n");
    u = LoadLibrary(L"usbd.dll");
    if (!u) { L(L"  usbd.dll: LoadLibrary failed %u -> MS client stack likely ABSENT (USBware-only -> Route B)\r\n", GetLastError()); return; }
    L(L"  usbd.dll loaded 0x%08X\r\n", (DWORD)u);
    L(L"  RegisterClientDriverID : %s\r\n", GetProcAddress(u, L"RegisterClientDriverID") ? L"present" : L"MISSING");
    L(L"  RegisterClientSettings : %s\r\n", GetProcAddress(u, L"RegisterClientSettings") ? L"present" : L"MISSING");
    L(L"  OpenClientRegistryKey  : %s\r\n", GetProcAddress(u, L"OpenClientRegistryKey")  ? L"present" : L"MISSING");
    L(L"  GetUSBDVersion         : %s\r\n", GetProcAddress(u, L"GetUSBDVersion")         ? L"present" : L"MISSING");
    FreeLibrary(u);
}

/* ---- mounted volumes (\*) ---- */
static void dumpVolumes(void)
{
    WIN32_FIND_DATA fd;
    HANDLE h;
    L(L"\r\n== mounted volumes (\\*) ==\r\n");
    h = FindFirstFile(L"\\*", &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                L(L"  \\%s%s\r\n", fd.cFileName,
                  (fd.dwFileAttributes & FILE_ATTRIBUTE_TEMPORARY) ? L"  (TEMPORARY/mount)" : L"");
        } while (FindNextFile(h, &fd));
        FindClose(h);
    }
}

/* ---- open the log next to the running EXE, with fallbacks ---- */
static void openLog(void)
{
    WCHAR exe[MAX_PATH], path[MAX_PATH];
    int i, j, cut = -1;
    DWORD n = GetModuleFileName(NULL, exe, MAX_PATH);
    if (n > 0) {
        for (i = 0; exe[i]; i++) if (exe[i] == L'\\') cut = i;
        if (cut >= 0 && cut + 20 < MAX_PATH) {
            for (j = 0; j <= cut; j++) path[j] = exe[j];   /* dir incl. trailing backslash */
            path[cut + 1] = 0;
            lstrcat(path, L"usbprobe_log.txt");
            g_log = CreateFile(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (g_log != INVALID_HANDLE_VALUE) return;
        }
    }
    g_log = CreateFile(L"\\MD\\usbprobe_log.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (g_log != INVALID_HANDLE_VALUE) return;
    g_log = CreateFile(L"\\Storage Card\\usbprobe_log.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (g_log != INVALID_HANDLE_VALUE) return;
    g_log = CreateFile(L"\\usbprobe_log.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPWSTR cmd, int show)
{
    SYSTEMTIME st;
    (void)hi; (void)hp; (void)cmd; (void)show;

    openLog();
    GetLocalTime(&st);
    L(L"usbprobe (one-shot recon) %04u-%02u-%02u %02u:%02u:%02u\r\n",
      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    L(L"Covers DESIGN.md Phase 1-2: Q1 decoder, Q2 USBware/Route-A, Q4 overlay, Q6 launcher/app-table.\r\n");

    /* Q6 - who is running, what is loaded, what windows exist */
    dumpProcesses();
    dumpWindows();
    dumpModules();

    /* Q1/Q4 - decoder & presentation capability */
    dumpWindowsDir();
    dumpDDraw();

    /* Q2 + Q6 - USB stack & app-table registry */
    checkUsbd();
    L(L"\r\n== HKLM\\Drivers\\Active ==\r\n");               dumpKey(HKEY_LOCAL_MACHINE, L"Drivers\\Active", 1, 4);
    L(L"\r\n== HKLM\\Drivers\\BuiltIn ==\r\n");              dumpKey(HKEY_LOCAL_MACHINE, L"Drivers\\BuiltIn", 1, 4);
    L(L"\r\n== HKLM\\Drivers\\USB ==\r\n");                  dumpKey(HKEY_LOCAL_MACHINE, L"Drivers\\USB", 1, 5);
    L(L"\r\n== HKLM\\init (boot launch order) ==\r\n");      dumpKey(HKEY_LOCAL_MACHINE, L"init", 1, 2);
    L(L"\r\n== HKLM\\Software (vendor keys; Microsoft tree skipped) ==\r\n");
                                                            dumpKey(HKEY_LOCAL_MACHINE, L"Software", 1, 3);
    L(L"\r\n== HKLM\\Software\\Microsoft\\DirectShow ==\r\n"); dumpKey(HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\DirectShow", 1, 4);
    L(L"\r\n== HKLM\\Software\\Microsoft\\DirectX ==\r\n");   dumpKey(HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\DirectX", 1, 3);

    dumpVolumes();

    L(L"\r\n== how to read this ==\r\n");
    L(L"  Q2 Route A: usbd.dll loaded + RegisterClientDriverID present + an HCD under Drivers that uses usbd\r\n");
    L(L"             -> a vendor client driver can likely bind the dongle (Route A). If usbd is absent/MISSING\r\n");
    L(L"             or only 'USBware'-style entries appear, it is USBware-only -> Route B (bridge).\r\n");
    L(L"  Q1 decoder: look in loaded modules + \\Windows scan + Drivers\\BuiltIn + DirectShow for h264/avc/\r\n");
    L(L"             mpeg/dmo/quartz. If the unit plays USB video, the decoder exists and is reachable.\r\n");
    L(L"  Q4 overlay: OVERLAY=YES with a YUV FOURCC (YUY2/UYVY/YV12) -> we present video on a HW plane.\r\n");
    L(L"  Q6 app-table: Software vendor keys + init + the daemon/process list + window classes define how\r\n");
    L(L"             to register as a native app slot.\r\n");
    L(L"  Re-run with the dongle plugged; diff Drivers\\Active, modules and \\* to see what it binds.\r\n");

    if (g_log != INVALID_HANDLE_VALUE) { FlushFileBuffers(g_log); CloseHandle(g_log); }
    return 0;
}
