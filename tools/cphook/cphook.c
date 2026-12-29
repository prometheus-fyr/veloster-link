/*
 * MatMessage.dll (cpview build) - kronos ISV hook that gives the hard keys + phone events to cpview.
 *
 * This is the CarPlay/AA counterpart of apps/matmsg (which targets aaview). Build output MUST be named
 * MatMessage.dll and export MatM_CopyData, because kronos' CtrlISV::ISVInit loads
 * \Storage Card\ISV\MatMessage.dll by that name (when the Test Mode "ISV On" flag is set) and calls
 * MatM_CopyData(0x805a, code, data) for every steering-wheel / remote / dash key (PNX_Remocon,
 * code = key + 300), power, AV-off, eject and AUX. Those calls are notifications; kronos still handles
 * the key itself.
 *
 * To TAKE the keys for cpview, a load-time thread subclasses kronos' own IPC window (the window titled
 * "kronos" that apps post 0x8096 to - we run INSIDE kronos, so we can). Then:
 *   - phoenix REMOCON (0x6e): logged ALWAYS (keymap capture). When a CarPlay/AA SESSION is live
 *     (dongle+phone; cpview signals the named event "cp_carplay") the key is taken REGARDLESS of
 *     whether cpview is on screen: phone/voice keys always go to CarPlay (forward + swallow so LG
 *     voice-reco / MODE / native phone never fire); media (track) keys go to CarPlay too UNLESS the
 *     car Bluetooth is actively playing (hyperion 0x50-0x53) - then they fall through so BT keeps its
 *     track control. No session, or BT-playing media key -> passes through to kronos (stock behaviour).
 *   - hyperion (src 24) phone/BT events (HFP/AVRCP connect, call states, BT-audio) -> forwarded to
 *     cpview so CarPlay/AA can mirror call state (kronos still gets them too).
 *   - phoenix lights (ILL/NIGHT) -> forwarded for night mode.
 * Kill switch: \Storage Card\ISV\nohook.txt at load -> leave kronos alone. Everything is wrapped in
 * __try/__except so a fault here cannot take kronos down. Log: \MD\cphook_log.txt (USB only; if no
 * \MD stick is mounted, nothing is logged).
 *
 * Deploy: copy to \Storage Card\ISV\MatMessage.dll (+ ISVAgentKronos.exe as the ISV payload), set
 * Test Mode "ISV On", restart. Undo: ISV Off / delete, or drop \Storage Card\ISV\nohook.txt.
 */
#include <windows.h>
#include <stdio.h>

#define WM_CP_HARDKEY  (WM_APP + 0x20)   /* wParam = code (remocon key + 300), lParam = data */
#define WM_CP_ISVMSG   (WM_APP + 0x21)   /* wParam = msg, lParam = code */
#define WM_CP_LIGHTS   (WM_APP + 0x22)   /* wParam = phoenix cmd, lParam = data */
#define WM_CP_PHONE    (WM_APP + 0x23)   /* wParam = function, lParam = data */

#define CP_CLASS       L"typhon"         /* cpview's window class (the slot it takes over) */

#define IPC_MSG        0x8096
#define SRC_PHOENIX    2
#define SRC_HYPERION   24
#define PNX_REMOCON    0x6e
#define PNX_ILL_ON     0x77
#define PNX_ILL_OFF    0x78
#define PNX_NIGHT_MODE 0x7c

static LONG    g_lines;
static WNDPROC g_kronosProc;
static HWND    g_lastCp;
static WPARAM  g_lightCmd;
static LPARAM  g_lightData;

static void mlog(UINT msg, WPARAM w, LPARAM l)
{
    char   b[112];
    DWORD  n;
    HANDLE f;

    if (InterlockedIncrement(&g_lines) > 4000)
        return;
    if (GetFileAttributes(L"\\MD") == 0xFFFFFFFF)     /* no USB stick mounted -> do not log at all */
        return;
    f = CreateFile(L"\\MD\\cphook_log.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    SetFilePointer(f, 0, NULL, FILE_END);
    n = (DWORD)_snprintf(b, sizeof(b) - 1, "%u msg %04X code %d (0x%X) data 0x%X\r\n", GetTickCount(), msg, (int)w,
                         (DWORD)w, (DWORD)l);
    if ((int)n < 0)
        n = sizeof(b) - 1;
    WriteFile(f, b, n, &n, NULL);
    CloseHandle(f);
}

/* cpview's window, and a fresh copy of the lights state for each new cpview window. */
static HWND cpview(void)
{
    HWND cp = FindWindow(CP_CLASS, NULL);

    if (cp && cp != g_lastCp && g_lightCmd)
        PostMessage(cp, WM_CP_LIGHTS, g_lightCmd, g_lightData);
    g_lastCp = cp;
    return cp;
}

static int    g_btPlaying = 0;   /* car Bluetooth A2DP currently playing (from hyperion 0x50-0x53) */
static HANDLE g_cpEvt = NULL;    /* "cp_carplay": cpview sets it while a CarPlay/AA session is live */

/* a CarPlay/AA session is live (dongle + phone connected) - cpview signals this named event. */
static int cpSessionActive(void)
{
    if (!g_cpEvt) g_cpEvt = OpenEvent(EVENT_ALL_ACCESS, FALSE, L"cp_carplay");
    if (!g_cpEvt) return 0;
    return WaitForSingleObject(g_cpEvt, 0) == WAIT_OBJECT_0;
}

static LRESULT CALLBACK kronosHook(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    __try {
        if (msg == IPC_MSG && ((wp >> 8) & 0xff) == SRC_HYPERION) {
            /* the car's phone app (hyperion): HFP/AVRCP conn 0x3c-0x3f, call 0x46-0x4d, BT-audio
             * 0x50-0x53. Copied to cpview so CarPlay can mirror call state; kronos still gets them. */
            UINT fnc = (UINT)(wp >> 16) & 0xff;
            if ((fnc >= 0x3c && fnc <= 0x3f) || (fnc >= 0x46 && fnc <= 0x4d) || (fnc >= 0x50 && fnc <= 0x53)) {
                HWND cp = cpview();
                mlog(0x4000 | fnc, fnc, lp);
                if (fnc == 0x50 || fnc == 0x52) g_btPlaying = 1;   /* BT audio start / play */
                if (fnc == 0x51 || fnc == 0x53) g_btPlaying = 0;   /* BT audio stop / pause */
                if (cp)
                    PostMessage(cp, WM_CP_PHONE, fnc, lp);
            }
        } else if (msg == IPC_MSG && ((wp >> 8) & 0xff) == SRC_PHOENIX) {
            UINT fnc = (UINT)(wp >> 16) & 0xff;
            HWND cp = cpview();

            if (fnc == PNX_ILL_ON || fnc == PNX_ILL_OFF || fnc == PNX_NIGHT_MODE) {
                mlog(0x1000 | fnc, fnc, lp);
                g_lightCmd = fnc;
                g_lightData = lp;
                if (cp)
                    PostMessage(cp, WM_CP_LIGHTS, fnc, lp);
            } else if (fnc == PNX_REMOCON) {
                unsigned raw = (unsigned)(lp & 0xff);
                mlog(0x2000 | fnc, raw + 300, lp);     /* always log (keymap capture) */
                /* INTERCEPT when a CarPlay/AA session is live (dongle+phone), REGARDLESS of whether
                 * cpview is on screen. Phone/voice keys always go to CarPlay. Media (track) keys go to
                 * CarPlay UNLESS the car Bluetooth is actively playing - then leave them to BT so the
                 * existing playback keeps its track control (don't break stock behaviour). */
                if (cp && cpSessionActive()) {
                    int phoneVoice = (raw == 0x07 || raw == 0x08 || raw == 0x09 || raw == 0x17 || raw == 0x20);
                    int track      = (raw == 0x01 || raw == 0x02);   /* SWC track prev/next (panel codes TBD) */
                    if (phoneVoice || (track && !g_btPlaying)) {
                        PostMessage(cp, WM_CP_HARDKEY, raw + 300, 0);
                        return 0;        /* CarPlay takes it; kronos (LG voice/MODE/native phone) does NOT */
                    }
                    /* track while BT is playing -> fall through, BT/LG keeps it */
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return CallWindowProc(g_kronosProc, hwnd, msg, wp, lp);
}

static DWORD WINAPI hookThread(LPVOID unused)
{
    int i;

    (void)unused;
    __try {
        if (GetFileAttributes(L"\\Storage Card\\ISV\\nohook.txt") != 0xFFFFFFFF) {
            mlog(0x3000, 0, 0);         /* kill switch present */
            return 0;
        }
        for (i = 0; i < 300; i++) {     /* kronos creates its window after loading us; wait up to 5 min */
            HWND  k = FindWindow(NULL, L"kronos");
            DWORD pid = 0;
            if (k) {
                GetWindowThreadProcessId(k, &pid);
                if (pid == GetCurrentProcessId()) {
                    g_kronosProc = (WNDPROC)GetWindowLong(k, GWL_WNDPROC);
                    if (g_kronosProc) {
                        SetWindowLong(k, GWL_WNDPROC, (LONG)kronosHook);
                        mlog(0x3001, (WPARAM)k, (LPARAM)g_kronosProc);   /* hooked */
                        for (;;) {
                            Sleep(2000);
                            cpview();   /* refresh lights state for any new cpview window */
                        }
                    }
                    return 0;
                }
                mlog(0x3002, (WPARAM)k, (LPARAM)pid);                   /* "kronos" window in another process */
                return 0;
            }
            Sleep(1000);
        }
        mlog(0x3003, 0, 0);             /* no kronos window */
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return 0;
}

int MatM_CopyData(UINT msg, WPARAM w, LPARAM l)    /* exported undecorated by the linker */
{
    __try {
        HWND cp = cpview();
        mlog(msg, w, l);               /* logs EVERY ISV key notification -> keymap capture */
        if (cp) {
            if (msg == 0x805a)
                PostMessage(cp, WM_CP_HARDKEY, w, l);
            else
                PostMessage(cp, WM_CP_ISVMSG, msg, (LPARAM)w);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return 0;
}

BOOL WINAPI DllMain(HANDLE h, DWORD reason, LPVOID reserved)
{
    (void)h;
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        HANDLE t;
        mlog(0, 1, 0);                  /* "loaded" marker (cpview build v1) */
        t = CreateThread(NULL, 0, hookThread, NULL, 0, NULL);
        if (t)
            CloseHandle(t);
    }
    return TRUE;
}
