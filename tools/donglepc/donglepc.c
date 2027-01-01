/*
 * donglepc.exe - the app's own dongle link (app/cplink/cplink.c) on a Windows PC, to look into connection trouble without the car.
 *
 * The dongle needs the WinUSB driver there (Zadig: 1314:1521 -> WinUSB). Everything but pictures and sound is shown as it comes.
 *   donglepc app    greets the dongle as the app does
 *   donglepc ref    greets it as mib1-high-carplay-androidauto does (wireless works there with the same dongle software)
 *   donglepc list   only says whether the dongle and its driver are there
 * Keys while it runs: c = connect the known phone, p = pair a new one, r = restart the dongle, d = disconnect the phone (0x0F),
 * s = stop the phone connection (0x15), u = reset its USB (0xCE), q = end.
 * With a time in seconds there are no keys, but the same letters can be given with their time after a wireless try begins:
 *   donglepc app 90 d@10      disconnects 10 s into each wireless try
 * The first 16 MB of pictures go to donglepc_video.h264. Log: donglepc_log.txt in the current folder. It holds the phone's name and addresses. Build: build.cmd (Visual Studio).
 */
#include <winsock2.h>
#include <windows.h>
#include <winusb.h>
#include <cfgmgr32.h>
#include <conio.h>
#include <stdio.h>
#include <stdarg.h>
#include <time.h>

static int greetPick(void *lk, const void *cfg);
#define GREET(lk, cfg) greetPick(lk, cfg)
#include "../../app/cplink/cplink.c"

static FILE *g_log; static CRITICAL_SECTION g_out; static DWORD g_t0; static int g_ref; static HANDLE g_file; static cplink_t g_lk;

static void say(const char *s)
{
    DWORD t = GetTickCount() - g_t0;
    EnterCriticalSection(&g_out);
    printf("%7.2f %s\n", t / 1000.0, s); fflush(stdout);
    if (g_log) { fprintf(g_log, "%7.2f %s\n", t / 1000.0, s); fflush(g_log); }
    LeaveCriticalSection(&g_out);
}
void cplog(const char *fmt, ...) { char b[400]; va_list a; va_start(a, fmt); _vsnprintf(b, sizeof(b) - 1, fmt, a); b[sizeof(b) - 1] = 0; va_end(a); say(b); }

/* what cpcap stores on the unit is shown here */
void cpcap_add(int kind, DWORD type, const void *d, int len, int keep)
{
    char b[1200]; const unsigned char *p = (const unsigned char *)d; int n, i;
    if (type == CP_VIDEO || type == CP_TOUCH || (type == CP_AUDIO && len > 16)) return;
    n = sprintf(b, "%s 0x%02X %5d ", kind == CAP_RX ? "  <-" : kind == CAP_TX ? "->  " : "-> FAILED", (unsigned)type, len);
    if (len == 4 && keep == 4) n += sprintf(b + n, "%u", (unsigned)get32(p));
    else for (i = 0; i < keep && i < 1000; i++) n += sprintf(b + n, "%c", p[i] >= 32 && p[i] < 127 ? p[i] : '.');
    say(b);
}
int cpcap_media(int video, int len) { (void)video; (void)len; return 0; }
void cpcap_session(void) {}

/* ---- the byte pipe, by WinUSB instead of CPD1: ---- */
static WINUSB_INTERFACE_HANDLE g_usb; static UCHAR g_in, g_outp;

static int findPath(WCHAR *path, DWORD cap, int tell)
{
    static const WCHAR *const id[] = { L"VID_1314&PID_1521", L"VID_1314&PID_1520" };
    WCHAR k[300], sub[200], v[400]; HKEY h, d; DWORD i, n, svc; int t, seen = 0; GUID g; DEVINST inst; ULONG st, pr;
    for (t = 0; t < 2; t++) {
        wsprintfW(k, L"SYSTEM\\CurrentControlSet\\Enum\\USB\\%s", id[t]);
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, k, 0, KEY_READ, &h)) continue;
        for (i = 0; n = 200, !RegEnumKeyExW(h, i, sub, &n, NULL, NULL, NULL, NULL); i++) {
            WCHAR dev[400]; wsprintfW(dev, L"USB\\%s\\%s", id[t], sub);
            if (CM_Locate_DevNodeW(&inst, dev, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) continue;      /* not plugged in now */
            seen = 1; pr = 0; CM_Get_DevNode_Status(&st, &pr, inst, 0);
            v[0] = 0; svc = sizeof(v); RegGetValueW(h, sub, L"Service", RRF_RT_REG_SZ, NULL, v, &svc);
            if (tell) cplog("dongle is plugged in (%ls), driver: %ls, problem %u", id[t], v[0] ? v : L"none", (unsigned)pr);
            wsprintfW(k, L"%s\\Device Parameters", sub);
            if (RegOpenKeyExW(h, k, 0, KEY_READ, &d)) continue;
            memset(v, 0, sizeof(v)); n = sizeof(v) - 4;
            if (RegQueryValueExW(d, L"DeviceInterfaceGUIDs", NULL, NULL, (BYTE *)v, &n)) { n = sizeof(v) - 4; if (RegQueryValueExW(d, L"DeviceInterfaceGUID", NULL, NULL, (BYTE *)v, &n)) v[0] = 0; }
            RegCloseKey(d);
            if (v[0] && CLSIDFromString(v, &g) == S_OK) {
                path[0] = 0;
                if (CM_Get_Device_Interface_ListW(&g, NULL, path, cap, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) == CR_SUCCESS && path[0]) { RegCloseKey(h); return 1; }
            }
        }
        RegCloseKey(h);
    }
    if (tell) cplog(seen ? "it does not have the WinUSB driver yet" : "no dongle is plugged in");
    return 0;
}

int cpusb_open(cpusb_t *u)
{
    WCHAR p[1000]; USB_INTERFACE_DESCRIPTOR d; WINUSB_PIPE_INFORMATION pi; ULONG ms; UCHAR i;
    if (!findPath(p, 1000, 0)) return CPUSB_ERR_NODRIVER;
    g_file = CreateFileW(p, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    if (g_file == INVALID_HANDLE_VALUE) return CPUSB_ERR_NODRIVER;
    if (!WinUsb_Initialize(g_file, &g_usb)) { cplog("WinUsb_Initialize: error %u", (unsigned)GetLastError()); CloseHandle(g_file); return CPUSB_ERR_NODRIVER; }
    g_in = g_outp = 0;
    if (WinUsb_QueryInterfaceSettings(g_usb, 0, &d))
        for (i = 0; i < d.bNumEndpoints; i++) if (WinUsb_QueryPipe(g_usb, 0, i, &pi) && pi.PipeType == UsbdPipeTypeBulk) { if (pi.PipeId & 0x80) g_in = pi.PipeId; else g_outp = pi.PipeId; }
    ms = 1000; WinUsb_SetPipePolicy(g_usb, g_in, PIPE_TRANSFER_TIMEOUT, sizeof(ms), &ms);
    ms = 1500; WinUsb_SetPipePolicy(g_usb, g_outp, PIPE_TRANSFER_TIMEOUT, sizeof(ms), &ms);
    cplog("USB open, in %02X out %02X", g_in, g_outp);
    u->dev = g_file;
    return g_in && g_outp ? 0 : CPUSB_ERR_NODRIVER;
}
void cpusb_close(cpusb_t *u) { if (u->dev != INVALID_HANDLE_VALUE) { WinUsb_Free(g_usb); CloseHandle(g_file); } u->dev = INVALID_HANDLE_VALUE; }
int cpusb_bulk_out(cpusb_t *u, const void *b, int n)
{
    ULONG d = 0;
    if (u->dev == INVALID_HANDLE_VALUE) return CPUSB_ERR_STATE;
    return WinUsb_WritePipe(g_usb, g_outp, (PUCHAR)b, n, &d, NULL) && d == (ULONG)n ? 0 : CPUSB_ERR_IO;
}
int cpusb_bulk_in(cpusb_t *u, void *b, int cap)
{
    ULONG d = 0;
    if (u->dev == INVALID_HANDLE_VALUE) return CPUSB_ERR_STATE;
    if (WinUsb_ReadPipe(g_usb, g_in, (PUCHAR)b, cap, &d, NULL)) return (int)d;
    return GetLastError() == ERROR_SEM_TIMEOUT ? 0 : CPUSB_ERR_IO;
}

/* ---- greetings ---- */
static int greetPick(void *l, const void *c)
{
    cplink_t *lk = (cplink_t *)l; char js[384]; unsigned char p[28]; int n = 0, i, rc = 0; const cp_open_t *o = (const cp_open_t *)c;
    static const DWORD cmds[] = { CPCMD_WIFI_ON, CPCMD_WIFI_5G, CPCMD_MIC, CPCMD_AUDIO_OFF };
    if (!g_ref) return greet(lk, o);
    rc |= sendFileNum(lk, "/tmp/screen_dpi", 160);
    rc |= sendFileNum(lk, "/etc/android_work_mode", 1);
    n += put32(p + n, o->width);  n += put32(p + n, o->height);    n += put32(p + n, o->fps);
    n += put32(p + n, o->format); n += put32(p + n, o->packetMax); n += put32(p + n, o->iBoxVersion);
    n += put32(p + n, o->phoneWorkMode);
    rc |= sendMsg(lk, CP_OPEN, p, n);
    rc |= sendFileNum(lk, "/tmp/night_mode", 0);
    rc |= sendFileNum(lk, "/tmp/hand_drive_mode", 0);
    rc |= sendFileNum(lk, "/tmp/charge_mode", 0);
    rc |= cplink_send_file(lk, "/etc/box_name", "MIB", 3);
    sprintf(js, "{\"mediaDelay\":300,\"syncTime\":%lu,\"androidAutoSizeW\":800,\"androidAutoSizeH\":480,\"mediaSound\":1,\"mediaVol\":1.0,\"navVol\":1.0,"
                "\"callVol\":1.0,\"DayNightMode\":0,\"DashboardInfo\":5,\"androidWorkMode\":1}", (unsigned long)time(NULL));
    rc |= sendMsg(lk, CP_BOXSETTINGS, js, (int)strlen(js));
    rc |= sendFileNum(lk, "/etc/android_work_mode", 1);
    for (i = 0; i < 4; i++) rc |= cplink_send_command(lk, cmds[i]);
    return rc ? -1 : 0;
}

static int g_pics; static volatile LONG g_quit; static FILE *g_video; static int g_room = 16 << 20;
static void onVideo(const unsigned char *d, int n, void *c)
{
    (void)c;
    if (g_video && n <= g_room) { fwrite(d, 1, n, g_video); g_room -= n; }
    if (!g_pics++) cplog("*** PICTURE ***%s", g_lk.wireless ? "  over Wi-Fi" : "  over the cable");
}
static void onAudio(const unsigned char *d, int n, int r, int ch, int s, void *c) { (void)d; (void)n; (void)r; (void)ch; (void)s; (void)c; }
static void onPlugged(int on, cp_mode_t m, void *c) { (void)m; (void)c; if (!on) { cplog("session over, %d pictures", g_pics); g_pics = 0; } }

static void press(int k)
{
    switch (k) {
    case 'c': cplink_connect(&g_lk, 0); break;
    case 'p': cplink_connect(&g_lk, 1); break;
    case 'r': cplog("restarting the dongle"); sendMsg(&g_lk, CP_REBOOT, NULL, 0); break;
    case 'd': cplog("disconnect the phone"); sendMsg(&g_lk, CP_DISCONNECT, NULL, 0); break;
    case 's': cplog("stop the phone connection"); sendMsg(&g_lk, CP_CLOSEDONGLE, NULL, 0); break;
    case 'u': cplog("reset the dongle's USB"); sendMsg(&g_lk, 0xCE, NULL, 0); break;
    case 'q': case 3: g_quit = 1; break;
    }
}
static DWORD WINAPI keys(LPVOID x) { (void)x; while (!g_quit) press(_getch()); return 0; }

/* the letters with a time: counted from PLUGGED (wireless), once in each try, and only while there is no picture */
static int g_n; static struct { int key, sec, done; } g_plan[8];
static DWORD WINAPI timed(LPVOID x)
{
    DWORD t0 = 0; int i;
    (void)x;
    for (;; Sleep(50)) {
        if (!g_lk.plugged || !g_lk.wireless || g_lk.running) { if (!g_lk.plugged) { t0 = 0; for (i = 0; i < g_n; i++) g_plan[i].done = 0; } continue; }
        if (!t0) t0 = GetTickCount();
        for (i = 0; i < g_n; i++) if (!g_plan[i].done && GetTickCount() - t0 >= (DWORD)g_plan[i].sec * 1000) { g_plan[i].done = 1; press(g_plan[i].key); }
    }
}

int main(int argc, char **argv)
{
    static unsigned char rx[1 << 18]; WCHAR p[1000]; cplink_cb_t cb; cp_open_t cfg = { 800, 480, 30, 5, 49152, 2, 2 }; int secs = 0, was = 1;
    InitializeCriticalSection(&g_out); g_t0 = GetTickCount(); memset(&cb, 0, sizeof(cb));
    if (argc < 2) { puts("donglepc app|ref|list [seconds]"); return 2; }
    if (!strcmp(argv[1], "list")) return !findPath(p, 1000, 1);
    g_ref = !strcmp(argv[1], "ref"); if (argc > 2) secs = atoi(argv[2]);
    for (; g_n < 8 && g_n + 3 < argc; g_n++) if (sscanf(argv[g_n + 3], "%c@%d", (char *)&g_plan[g_n].key, &g_plan[g_n].sec) != 2) { puts("not understood"); return 2; }
    g_log = fopen("donglepc_log.txt", "a"); g_video = fopen("donglepc_video.h264", "wb");
    cplog("======== donglepc %s", g_ref ? "ref" : "app");
    cb.on_video = onVideo; cb.on_audio = onAudio; cb.on_plugged = onPlugged;
    cplink_init(&g_lk);
    if (!secs) CreateThread(NULL, 0, keys, NULL, 0, NULL); else if (g_n) CreateThread(NULL, 0, timed, NULL, 0, NULL);
    while (!g_quit && (!secs || GetTickCount() - g_t0 < (DWORD)secs * 1000)) {
        if (cplink_open(&g_lk, &cb, CP_MODE_CARPLAY, &cfg, rx, sizeof(rx)) == 0) {
            was = 1;
            while (!g_quit && (!secs || GetTickCount() - g_t0 < (DWORD)secs * 1000)) if (cplink_pump(&g_lk) < 0) { cplog("the dongle is gone (unplugged, or starting again)"); break; }
            cplink_close(&g_lk);
        } else if (was) { was = 0; findPath(p, 1000, 1); cplog("waiting for the dongle"); }
        Sleep(300);
    }
    return 0;
}
