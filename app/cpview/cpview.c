/*
 * cpview.exe v22 - microphone for Siri and calls, the car icon opens the map, day/night, the car's position. The picture changes as a
 *   whole (chip's colour converter + a layer of the display, see cpvideo.c) instead of being drawn into what can be seen. Stays
 *   behind the launcher's full screen notices (the question about an update on the USB stick).
 *
 * --- v21 ---
 * cpview.exe v21 - boots straight into operation; the one switch left is \MD\cpview_off.txt (all stop, checked first).
 *   There are no arm files: with the dongle in the only USB port there is no stick to put them on. The exe carries
 *   cpdec.dll and cpusbd.dll and puts them on \Storage Card itself. The test tone is gone.
 *   Everything below is history: where it speaks of arm files or of staying inert by default, it is out of date.
 *
 * --- v6 ---
 * cpview.exe v6 - READY-only announce (the real fix) + typhon slot, NO kronos patch.
 *   Ghidra/EMU (kronos-patch session) corrected the handshake: 0x08 (INITIALIZE_OK) is the
 *   FACTORY-RESET ACK, not a boot message - one unsolicited 0x08 from ANY slot makes kronos
 *   wait 3s then AMICOM_RESET the unit (that was the v3/v4 boot loop, NOT an out-of-order deref).
 *   Correct boot announce = READY (0x06) ALONE; READY sets our g_tProcAlive bit, after which
 *   kronos drives SHOW(0x0b)/HIDE(0x0c)/DISPLAY_OFF(0x0f) via the 0x3a8ac wrapper. We send 0x08
 *   ONLY in reply to kronos' 0x08, answer SLEEP(0x24) with 0x1e, and yield (hide) on HIDE/
 *   DISPLAY_OFF. Slot stays typhon/5 (already launched on KOR) so NO kronos.exe patch is needed
 *   -> a bad arm is recoverable via the USB kill-switch. Everything else = v5 (fail-safe, USB-
 *   gated arm, kill-file first). Arm line for real takeover: "typhon 5".
 *
 * --- v5 ---
 * v5 - FAIL-SAFE citizen with a USB kill-switch (after v4 boot-looped the unit).
 *   WHY: v4 announced to kronos the instant it launched (~1s), BEFORE \MD (USB) could mount,
 *   so a bad slot (typhon/DMB) crash-looped the unit with no way to intervene in time.
 *   v5 fix - defer EVERY risky action until the USB has been read, kill-file first:
 *     1. At boot, citizen mode only registers a HIDDEN keep-alive window (class = slot name,
 *        so kronos' watchdog is satisfied) and sends NOTHING. Can't crash.
 *     2. A 500ms poll then waits for \MD to mount and decides:
 *          - \MD\cpview_off.txt present  -> stay INERT forever (behave like stock). KILL SWITCH.
 *          - \MD\cpview_slot.txt present -> ARM: announce + handle SHOW/HIDE/RGEAR (slot takeover).
 *          - neither within 20s          -> stay INERT (safe default).
 *     3. Unarmed, all kronos messages are logged but ignored (no replies, no announce).
 *   => The kill-switch is ALWAYS consulted before any takeover, so a bad experiment is stopped
 *      by dropping cpview_off.txt on the USB and rebooting - no hard brick. Booting with no USB
 *      config = inert = clean boot. cpview_slot.txt format: "typhon <idx>" (idx 5 = real takeover,
 *      e.g. 29 = benign empty slot). Build default (-D CPVIEW_DEFAULT_TYPHON) = citizen; plain
 *      build = DEV/PASSIVE (visible, Explorer-run, never touches kronos) for screen/UI work.
 *
 * --- v4 ---
 * v4 - v3 + two dongle-free diagnostics folded in:
 *   (a) KEY LOGGING: logs kronos-forwarded key cmds (already via the 0x8096 IPC rx line,
 *       keycode in data) AND any real WM_KEY / WM_CHAR / WM_HOTKEY -> capture SWC/knob/panel
 *       key codes on-unit (ground truth for g_tKeyMap / KEYMAP_T, no static trace needed).
 *   (b) AUDIO PATH TEST: on SHOW (we are the foreground source, so phoenix has switched the
 *       amp to our source) play an in-memory test tone via the SoC audio device; stop on
 *       HIDE/RGEAR. If audible -> the typhon/DMB source routes SoC PCM to the speakers (so the
 *       dongle's PCM will too). If silent -> DMB is a separate tuner audio line; reconsider the
 *       slot (take a media/AUX/iPod source whose audio IS the SoC internal path).
 *
 * --- v3 ---
 * v3 - slot citizen now DRIVES the boot handshake.
 * v2 (reactive-only) flashed as typhon: kronos launched us, our window came up hidden, but
 * kronos never sent INITIALIZE/SHOW (0x8096) - only periodic 0x8067 ticks - so DMB did nothing.
 * Cause: managed apps must announce themselves (InitializeOk 0x08 -> READY 0x06) AFTER launch;
 * kronos only folds a slot into AV/GUI ordering once it does (KRONOS_FINDINGS 2.2/10.2). v3
 * sends that announce on startup (slot mode) and re-announces every 2s until the first inbound
 * 0x8096, capped at 5 min. Safe here (we are the sole typhon window), unlike v1's class dup.
 *
 * --- v2 history ---
 * v2 - SAFE diagnostic. v1 (slot=pleiades, proactively announcing READY)
 * triggered a kronos watchdog reset ("system will initialize" dialog -> reboot) and
 * lost its log. v2 isolates the cause and makes the log survive a reboot.
 *
 * Changes vs v1:
 *  - PASSIVE by default: window class/caption = "CPVIEW" (NOT a real slot name) and
 *    it sends NOTHING to kronos. (The reset almost certainly came from impersonating
 *    the pleiades slot + an unsolicited READY.)
 *  - LOG IS FLUSHED after every line (write-through) -> survives a reboot.
 *  - At startup it ENUMERATES all top-level windows (class / title / pid / visible)
 *    -> the live slot census, i.e. whether "pleiades" (or any candidate) is actually
 *    running on this KOR unit.
 *  - Auto-exits after 45 s; double-tap exits; single tap re-raises.
 *  - Slot-citizen mode still exists but ONLY if cpview_slot.txt holds a valid
 *    "<name> <idx>"; even then it only REACTS to received kronos messages (never an
 *    unsolicited send). For the safe diagnostic run, leave cpview_slot.txt ABSENT.
 *
 * Build: build_evc4.bat. Run via CE Explorer (Test Mode <engineering-code> -> <explorer-code>).
 */
#include <windows.h>
#define COBJMACROS
#include <objbase.h>
#include <strmif.h>    /* DirectShow: IGraphBuilder / IFilterGraph (avoid <dshow.h> in C) */
#include <control.h>   /* IVideoWindow / IMediaControl */
#include "../cplink/cplink.h"   /* dongle transport (cpusb) + CarlinKit protocol, compiled INTO cpview */
#include "../cplink/cpaudio.h"  /* waveOut PCM sink */
#include "../cplink/cpmic.h"     /* microphone */
#include "../cplink/cpgps.h"     /* the car's position */
#include "../cplink/cpcap.h"     /* raw capture of the dongle's messages */
#include "ui.h"                 /* the app's own pages */
#include "../cplink/cpvideo.h"  /* dongle video: software decoder DLL or the Alchemy decoder */

#define IPC_MSG        0x8096
#define KRONOS_NAME    L"kronos"

/* COMMON_CMD_* (kronos->app) */
#define CMD_INITIALIZE            0x08
#define CMD_FIRST_GUI_READY       0x0a
#define CMD_SHOW                  0x0b
#define CMD_HIDE                  0x0c
#define CMD_DISPLAY_ON_SOUND_ON   0x0d
#define CMD_DISPLAY_OFF_SOUND_ON  0x0f
#define CMD_NOTICE_ON             0x12   /* a full screen notice comes up, such as the one about an update on the stick */
#define CMD_NOTICE_OFF            0x13
#define CMD_RGEAR_ON              0x1f
#define CMD_RGEAR_OFF             0x20
#define CMD_SLEEP_MODE            0x24
#define CMD_SELF_DESTROY          0x25
/* COMMON_CMD_* (app->kronos) */
#define ACK_READY                 0x06
#define ACK_INITIALIZE_OK         0x08   /* 0x08 = FACTORY-RESET ack. NEVER send unsolicited (resets the unit). Reply only. */
#define CMD_LANGUAGE              0x15     /* kronos -> app, one byte: 0 = Korean, 1 = English */
#define CMD_SKIN                  0x16     /* kronos -> app, one byte: 0 = A, 1 = B, 2 = C */
#define ACK_SHOW_OK               0x15
#define ACK_HIDE_OK               0x16
#define ACK_DISPLAY_ON_OK         0x17
#define ACK_DISPLAY_OFF_OK        0x19
#define ACK_SLEEP_MODE_CONFIRM    0x1e

static HANDLE g_log = INVALID_HANDLE_VALUE;
static int    g_passive = 1;         /* 1 = do not impersonate a slot / do not send */
static WCHAR  g_slotName[48];        /* "CPVIEW" in passive mode, else the slot name */
static int    g_slotIdx = 0;
static int    g_gotIpc = 0;          /* set once we receive any 0x8096 from kronos */
static int    g_killed = 0;          /* kill-file present -> force fully inert (master OFF switch) */
static int    g_announceTries = 0;   /* re-announce count (for the log) */
static DWORD  g_announceStart = 0;    /* GetTickCount at first announce; retry capped at 5 min */
#define ANNOUNCE_CAP_MS   (5u * 60u * 1000u)
#define ANNOUNCE_TIMER_ID 2
#define ANNOUNCE_PERIOD_MS 2000
static int    g_armed = 0;            /* citizen: 1 only after the USB-gated, kill-file-first arm check */
static DWORD  g_pollStart = 0;
#define POLL_TIMER_ID    3
#define POLL_PERIOD_MS   500

/* phoenix audio source-switch (RELEASE_SOUND): PostMessage(phoenix,0x8096,IPC_PHOENIX_WP,(type1<<8)|src).
 * On-unit (audiotest) the SoC waveOut reached the amp at sources 3/8/10; 3 = USB media (aaview). */
#define IPC_PHOENIX_WP 0x00020602
#define AUDIO_SRC      3
/* No stick: start this long after launch, dongle included (the owner wants both up within 5 s). A stick has been seen to
 * mount only 38 s after power-on: a kill file on one that slow stops the dongle link, but the USB driver is in by then. */
#define ARM_CAP_MS     4500u

/* ---- LOG. The dongle takes the only USB port, so the log starts on the internal flash, always, and is only ever added
 * to: a boot must not wipe what the boot before it left. Once a USB stick has been there for a while (LOG_TIMER, well
 * after start-up) the internal logs are moved to \MD\saved_*.txt - added to the end, read back, and only then deleted -
 * and logging goes on in \MD\cpview_log.txt until the stick is pulled. --- */
#define LOG_TIMER_ID   4
#define UI_TIMER_ID    5                  /* the sign on the page moves */
#define LOG_PERIOD_MS  2000
#define LOG_SETTLED    3                  /* periods in a row with \MD there */
#define LOG_MAX        (1024 * 1024)      /* the internal file starts over beyond this */
#define FLASH_LOG      L"\\Storage Card\\cpview_log.txt"
static CRITICAL_SECTION g_logLock;        /* LG is called from two threads */
static int g_logOnStick = 0;

static void LG(const WCHAR *fmt, ...)
{
    static LONG lines = 0;
    WCHAR b[512]; DWORD w; va_list ap;
    if (InterlockedIncrement(&lines) > 10000) return;       /* bound the file */
    va_start(ap, fmt); wvsprintf(b, fmt, ap); va_end(ap);
    EnterCriticalSection(&g_logLock);
    if (g_log != INVALID_HANDLE_VALUE) {
        WriteFile(g_log, b, lstrlen(b) * sizeof(WCHAR), &w, NULL);
        FlushFileBuffers(g_log);     /* write-through: survive a reboot */
    }
    LeaveCriticalSection(&g_logLock);
}

static void closeLog(void)
{
    if (g_log != INVALID_HANDLE_VALUE) CloseHandle(g_log);
    g_log = INVALID_HANDLE_VALUE;
}
static void openLogAt(const WCHAR *path)
{
    closeLog();
    g_log = CreateFile(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (g_log != INVALID_HANDLE_VALUE && SetFilePointer(g_log, 0, NULL, FILE_END) > LOG_MAX) {
        SetFilePointer(g_log, 0, NULL, FILE_BEGIN); SetEndOfFile(g_log);
    }
}
static void openLog(void)
{
    InitializeCriticalSection(&g_logLock);
    openLogAt(FLASH_LOG);
}

/* add src to the end of dst, read it back, then delete src. 1 = moved, 0 = nothing there, -1 = failed (src is kept, dst as before) */
static int moveLog(const WCHAR *src, const WCHAR *dst)
{
    static BYTE a[4096], b[4096]; HANDLE s, d; DWORD n, m, end, left; int ok = 0;
    if (GetFileAttributes(src) == 0xFFFFFFFF) return 0;
    s = CreateFile(src, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (s == INVALID_HANDLE_VALUE) return -1;
    left = GetFileSize(s, NULL);
    if (!left) { CloseHandle(s); return 0; }
    d = CreateFile(dst, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (d != INVALID_HANDLE_VALUE) {
        end = SetFilePointer(d, 0, NULL, FILE_END);
        while (left && ReadFile(s, a, sizeof(a), &n, NULL) && n && WriteFile(d, a, n, &m, NULL) && m == n) left -= n;
        if (!left && FlushFileBuffers(d)) {
            SetFilePointer(s, 0, NULL, FILE_BEGIN); SetFilePointer(d, end, NULL, FILE_BEGIN);
            for (;;) {
                if (!ReadFile(s, a, sizeof(a), &n, NULL)) break;
                if (!n) { ok = 1; break; }
                if (!ReadFile(d, b, n, &m, NULL) || m != n || memcmp(a, b, n)) break;
            }
        }
        if (!ok) { SetFilePointer(d, end, NULL, FILE_BEGIN); SetEndOfFile(d); }
        CloseHandle(d);
    }
    CloseHandle(s);
    return ok && DeleteFile(src) ? 1 : -1;
}

/* every LOG_PERIOD_MS, for as long as we run: a stick may also come in later, in place of the dongle */
static void logTimer(void)
{
    static const WCHAR *const from[] = { FLASH_LOG, L"\\Storage Card\\cplink_log.txt",
        L"\\Storage Card\\System\\cpview_log.txt" };                          /* the last one: where builds up to v20 left it */
    static const WCHAR *const to[] = { L"\\MD\\saved_cpview_log.txt", L"\\MD\\saved_cplink_log.txt",
        L"\\MD\\saved_old_cpview_log.txt" };
    static int there = 0, tries = 0, seen = 0; int i, r[3], bad = 0;
    if (GetFileAttributes(L"\\MD") == 0xFFFFFFFF) {
        there = tries = seen = 0; cpcap_stick(0);
        if (g_logOnStick) {
            EnterCriticalSection(&g_logLock); openLogAt(FLASH_LOG); g_logOnStick = 0; LeaveCriticalSection(&g_logLock);
            LG(L"log: USB stick gone, back on the internal flash\r\n");
        }
        return;
    }
    if (seen < LOG_SETTLED && ++seen == LOG_SETTLED) { cpcap_want(GetFileAttributes(L"\\MD\\cpview_capture.txt") != 0xFFFFFFFF); cpcap_stick(1); }
    if (g_logOnStick || tries >= 10 || ++there < LOG_SETTLED) return;
    EnterCriticalSection(&g_logLock);
    closeLog();
    for (i = 0; i < 3; i++) { r[i] = moveLog(from[i], to[i]); if (r[i] < 0) bad = 1; }
    if (!bad) openLogAt(L"\\MD\\cpview_log.txt");
    if (g_log != INVALID_HANDLE_VALUE) g_logOnStick = 1; else { openLogAt(FLASH_LOG); tries++; }
    LeaveCriticalSection(&g_logLock);
    LG(L"log: moved to the stick (1 = yes, 0 = nothing there, -1 = failed, kept): app %d, link %d, old %d\r\n", r[0], r[1], r[2]);
}

static void sendToKronos(unsigned int cmd);   /* fwd decl (defined after the window helpers) */

/* MASTER OFF SWITCH, the only one: \MD\cpview_off.txt (root of the USB stick). With it cpview does nothing this
 * boot: no announce, no foreground, no audio, no USB driver, no dongle - only a hidden keep-alive window so
 * kronos' watchdog stays satisfied. */
static int killFilePresent(void) { return GetFileAttributes(L"\\MD\\cpview_off.txt") != 0xFFFFFFFF; }

/* boot announce (app->kronos, unsolicited): kronos launches us then waits for the app to
 * drive InitializeOk->Ready (KRONOS_FINDINGS 2.2). Without it kronos never folds typhon into
 * AV/GUI ordering, so selecting DMB never routes SHOW to us. Safe here because we ARE the real
 * typhon process (sole owner of the class), unlike the v1 pleiades impersonation. */
static void announceBoot(void)
{
    if (g_passive) return;
    /* READY (0x06) ONLY. 0x08 is the factory-reset ACK (Ghidra/EMU): one unsolicited 0x08 from
     * ANY slot -> kronos InitializeConfirm -> 3s -> phoenix AMICOM_RESET -> reboot. That was the
     * v3/v4 boot loop. READY sets our g_tProcAlive bit so kronos will then drive SHOW/HIDE. */
    LG(L"  tx announce: READY only (src=%d)\r\n", g_slotIdx);
    sendToKronos(ACK_READY);
}

static cplink_t g_lk;                 /* the dongle link; .plugged = a phone session is live */
/* Ask phoenix (the MICOM audio bridge) to make our SoC waveOut the active amp source so our PCM
 * (the dongle's audio) is audible. Screen and audio source are DECOUPLED,
 * so this - not window visibility - is what makes sound play. We assert it on SHOW/return only, and
 * never while hidden, so an app that legitimately takes audio (radio/USB/phone) is not fought. */
static HWND findPhoenix(void)
{
    HWND p = FindWindow(NULL, L"Phoenix");
    if (!p) p = FindWindow(NULL, L"PHOENIX");
    if (!p) p = FindWindow(NULL, L"phoenix");
    return p;
}
static void grabAudio(void)
{
    HWND p;
    if (g_passive) return;
    p = findPhoenix();
    if (p) {
        PostMessage(p, IPC_MSG, (WPARAM)IPC_PHOENIX_WP, (LPARAM)(0x0100 | (AUDIO_SRC & 0xFF)));
        LG(L"  audio: grab source %d (phoenix 0x%08X)\r\n", AUDIO_SRC, (DWORD)p);
    } else {
        LG(L"  audio: phoenix NOT found (grab skipped)\r\n");
    }
}

/* --- IN-SLOT VIDEO (req4): prove the Alchemy H.264 decode+render path shows INSIDE the foreground
 *     slot. cpvid as a standalone Explorer app rendered black (the HW overlay plane is composited
 *     only for the foreground slot); cpview IS that slot. GUARDED: only runs if a clip is on the USB,
 *     so with no clip cpview behaves exactly as before (no COM, no risk). Later the file source is
 *     replaced by the cplink push source fed from the dongle's H.264. --- */
static const GUID CLSID_FilterGraph_ = {0xe436ebb3,0x524f,0x11ce,{0x9f,0x53,0x00,0x20,0xaf,0x0b,0xa7,0x70}};
static const GUID IID_IGraphBuilder_ = {0x56a868a9,0x0ad4,0x11ce,{0xb0,0x3a,0x00,0x20,0xaf,0x0b,0xa7,0x70}};
static const GUID IID_IMediaControl_ = {0x56a868b1,0x0ad4,0x11ce,{0xb0,0x3a,0x00,0x20,0xaf,0x0b,0xa7,0x70}};
static const GUID IID_IVideoWindow_  = {0x56a868b4,0x0ad4,0x11ce,{0xb0,0x3a,0x00,0x20,0xaf,0x0b,0xa7,0x70}};
static int            g_comInit = 0;
static int            g_videoOn = 0;
static IGraphBuilder *g_graph = NULL;
static IMediaControl *g_mc = NULL;
static IVideoWindow  *g_vw = NULL;

static const WCHAR *videoClip(void)
{
    static const WCHAR *cand[] = { L"\\MD\\cpview_video.mp4", L"\\MD\\test.mp4", L"\\MD\\test.ts", NULL };
    int i;
    for (i = 0; cand[i]; i++)
        if (GetFileAttributes(cand[i]) != 0xFFFFFFFF) return cand[i];
    return NULL;
}
static void videoStart(HWND h)
{
    const WCHAR *clip; HRESULT hr; int cx, cy;
    if (g_passive || g_videoOn || g_lk.plugged) return;
    clip = videoClip();
    if (!clip) return;                        /* no clip on USB -> skip (default behaviour, no COM) */
    if (!g_comInit) { hr = CoInitializeEx(NULL, COINIT_MULTITHREADED); g_comInit = 1; LG(L"  video: CoInit hr=0x%08X\r\n", (DWORD)hr); }
    hr = CoCreateInstance(&CLSID_FilterGraph_, NULL, CLSCTX_INPROC_SERVER, &IID_IGraphBuilder_, (void **)&g_graph);
    if (FAILED(hr) || !g_graph) { LG(L"  video: FilterGraph hr=0x%08X\r\n", (DWORD)hr); return; }
    hr = IGraphBuilder_RenderFile(g_graph, clip, NULL);
    LG(L"  video: RenderFile %s hr=0x%08X\r\n", clip, (DWORD)hr);
    if (FAILED(hr)) { IGraphBuilder_Release(g_graph); g_graph = NULL; return; }
    cx = GetSystemMetrics(SM_CXSCREEN); cy = GetSystemMetrics(SM_CYSCREEN);
    if (SUCCEEDED(IGraphBuilder_QueryInterface(g_graph, &IID_IVideoWindow_, (void **)&g_vw)) && g_vw) {
        IVideoWindow_put_Owner(g_vw, (OAHWND)h);
        IVideoWindow_put_WindowStyle(g_vw, WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN);
        IVideoWindow_SetWindowPosition(g_vw, 0, 0, cx, cy);
        IVideoWindow_put_Visible(g_vw, -1);
    }
    if (SUCCEEDED(IGraphBuilder_QueryInterface(g_graph, &IID_IMediaControl_, (void **)&g_mc)) && g_mc) {
        hr = IMediaControl_Run(g_mc);
        LG(L"  video: Run hr=0x%08X (in-slot; if it shows, the foreground-slot overlay WORKS)\r\n", (DWORD)hr);
    }
    g_videoOn = 1;
}
static void videoStop(void)
{
    if (!g_videoOn) return;
    if (g_mc) { IMediaControl_Stop(g_mc); IMediaControl_Release(g_mc); g_mc = NULL; }
    if (g_vw) { IVideoWindow_put_Visible(g_vw, 0); IVideoWindow_put_Owner(g_vw, (OAHWND)NULL); IVideoWindow_Release(g_vw); g_vw = NULL; }
    if (g_graph) { IGraphBuilder_Release(g_graph); g_graph = NULL; }
    g_videoOn = 0;
    LG(L"  video: stopped\r\n");
}

/* --- DONGLE LINK (req5) integrated INTO cpview: a background thread opens the dongle and pumps its
 *     messages to these callbacks. It starts only after arming (kill-file checked first). As long as
 *     the USB driver (CPD1:, see cpusb.h) is missing it finds nothing and just tries again. --- */
static int           g_linkOn = 0;
static int           g_noVideo = 0;
static int           g_stopped = 0;     /* kill file seen while running */
static HWND          g_hwnd = NULL;       /* cpview main window; the dongle video is drawn on it */
static int           g_wasShown = 0;    /* was cpview foreground before reverse gear? (RGEAR restore) */
static HANDLE        g_cpEvt = NULL;     /* "cp_vlink" named event; the kronos ISV hook reads it to gate key interception */
static unsigned char g_rx[262144];        /* 256 KiB reassembly buffer */
/* our own messages, clear of the key hook's (WM_APP + 0x20..0x24, see tools/cphook) */
#define WM_SESSION   (WM_APP + 0x31)     /* link thread -> window: wp = 1 session live, 0 = over */
#define WM_HOSTUI    (WM_APP + 0x32)     /* link thread -> window: show the car's own screen */
#define WM_STATUS    (WM_APP + 0x33)     /* any thread -> window: the connection page has news */

/* Android Auto sets up its whole screen anew for a key picture: only when there is no picture otherwise */
static void needKey(int late) { if (!late || g_lk.mode != CP_MODE_ANDROIDAUTO) cplink_send_command(&g_lk, CPCMD_KEYFRAME); }
static void cb_video(const unsigned char *d, int n, void *c)
{
    (void)c;
    cpvideo_frame(d, n);                  /* queued; decoded and drawn on cpvideo's own thread */
}
static void cb_audio(const unsigned char *d, int n, int rate, int ch, int stream, void *c)
{
    (void)c;
    cpaudio_feed(d, n, rate, ch, 16, stream);     /* PCM -> waveOut (amp already on our source via grabAudio) */
}
static void micSink(const void *pcm, int len, int rate, void *c) { (void)c; cplink_send_mic(&g_lk, pcm, len, rate); }
static void cb_mic(int rate, void *c) { (void)c; cpmic_set(rate, micSink, NULL); }
static void gpsSink(const char *s, int n, void *c) { (void)c; cplink_send_gnss(&g_lk, s, n); }
static void cb_hostui(void *c)        { (void)c; PostMessage(g_hwnd, WM_HOSTUI, 0, 0); }
static void cb_prepare(void *c)       { (void)c; cpvideo_prepare(); }
static void cb_status(void *c)        { (void)c; PostMessage(g_hwnd, WM_STATUS, 0, 0); }
static void cb_plugged(int on, cp_mode_t m, void *c)
{
    (void)c;
    LG(L"  link: %s mode=%d\r\n", on ? L"PLUGGED" : L"UNPLUGGED", (int)m);
    if (g_cpEvt) { if (on) SetEvent(g_cpEvt); else ResetEvent(g_cpEvt); }   /* session live -> hook intercepts keys */
    if (!on) { cpvideo_reset(); cpaudio_close(); }
    cpgps_set(CPLINK_POSITION && on && m == CP_MODE_CARPLAY, gpsSink, NULL);
    PostMessage(g_hwnd, WM_SESSION, on, 0);       /* tone, amp and standby page belong to the window's thread */
}
static DWORD WINAPI linkThread(LPVOID p)
{
    cplink_cb_t cb; cp_open_t cfg;
    (void)p;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);    /* sound must not wait for the decoder; it only copies */
    cb.on_video = cb_video; cb.on_audio = cb_audio; cb.on_plugged = cb_plugged; cb.ctx = NULL;
    cb.on_mic = cb_mic; cb.on_host_ui = cb_hostui; cb.on_status = cb_status; cb.on_prepare = cb_prepare;
    memset(&cfg, 0, sizeof(cfg));
    cfg.width = 800; cfg.height = 480; cfg.fps = 30;
    cfg.format = 5; cfg.packetMax = 49152; cfg.iBoxVersion = 2; cfg.phoneWorkMode = 2;
    while (!killFilePresent()) {                  /* retry / hotplug: keep trying to open the dongle */
        if (cplink_open(&g_lk, &cb, CP_MODE_CARPLAY, &cfg, g_rx, sizeof(g_rx)) == 0) {
            LG(L"  link: dongle OPEN ok\r\n");
            for (;;) {
                int r = cplink_pump(&g_lk);
                if (r < 0) { LG(L"  link: pump err %d\r\n", r); break; }
            }
            cplink_close(&g_lk);                  /* reports UNPLUGGED if a session was live */
        }
        Sleep(200);
    }
    g_stopped = 1; LG(L"  link: KILL FILE appeared -> dongle link stopped until the next boot\r\n");
    InvalidateRect(g_hwnd, NULL, TRUE);
    return 0;
}
/* The dongle sits in the only USB port, so the decoder and the USB driver must live on the internal flash. This exe
 * carries both and brings the files there up to date. Written under another name first, so that pulling the power in
 * between cannot leave half a DLL behind. */
#ifdef CPVIEW_DEFAULT_TYPHON
extern const DWORD g_hookDll[], g_hookDll_len;
extern const DWORD g_cpdecDll[], g_cpdecDll_len, g_cpusbdDll[], g_cpusbdDll_len;       /* out\dlls.c */
static int sameAs(const WCHAR *path, const BYTE *d, DWORD len)
{
    static BYTE b[4096]; DWORD at = 0, n = 0; int same = 0;
    HANDLE f = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    if (GetFileSize(f, NULL) == len) {
        while (at < len && ReadFile(f, b, sizeof(b), &n, NULL) && n && n <= len - at && !memcmp(b, d + at, n)) at += n;
        same = at == len;
    }
    CloseHandle(f);
    return same;
}
static void install(const WCHAR *name, const DWORD *data, DWORD len)
{
    const BYTE *d = (const BYTE *)data; WCHAR dst[64], tmp[64]; HANDLE f; DWORD n = 0; BOOL ok;
    if (!len) { LG(L"  %s: not in this build\r\n", name); return; }
    lstrcpy(dst, L"\\Storage Card\\"); lstrcat(dst, name);
    lstrcpy(tmp, dst); lstrcat(tmp, L".new");
    if (sameAs(dst, d, len)) return;
    f = CreateFile(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    ok = f != INVALID_HANDLE_VALUE;
    if (ok) { ok = WriteFile(f, d, len, &n, NULL) && n == len && FlushFileBuffers(f); CloseHandle(f); }
    ok = ok && sameAs(tmp, d, len);
    if (ok) { DeleteFile(dst); ok = MoveFile(tmp, dst); }
    if (!ok) DeleteFile(tmp);
    LG(L"  %s -> \\Storage Card: %s\r\n", name, ok ? L"installed" : L"FAILED (in use?)");
}
static void installDlls(void)
{
    install(L"cpdec.dll", g_cpdecDll, g_cpdecDll_len);
    install(L"cpusbd.dll", g_cpusbdDll, g_cpusbdDll_len);
    /* The key hook runs inside kronos, which loads it at boot whenever it is there ("ISV On" only decides whether
     * ISVAgentKronos.exe is started). So an old one is in use now, and replacing it may fail: then it stays. */
    CreateDirectory(L"\\Storage Card\\ISV", NULL);
    install(L"ISV\\MatMessage.dll", g_hookDll, g_hookDll_len);
}
#else
static void installDlls(void) {}
#endif

static void startLink(void)
{
    HANDLE t;
    if (g_linkOn || g_passive || g_killed) return;
    cpcap_start();
    installDlls();
    if (cpvideo_init(g_hwnd, 800, 480, needKey) != 0) { g_noVideo = 1; LG(L"  link: NO VIDEO - cpdec.dll missing or no memory (see cplink_log.txt); sound still works\r\n"); }
    /* Plug-and-play: start the link thread always. It connects when a CarlinKit dongle is present and
     * idles (retry every 3 s) when it is not - no USB file, no reflash needed to use the dongle. */
    t = CreateThread(NULL, 0, linkThread, NULL, 0, NULL);
    if (t) { g_linkOn = 1; CloseHandle(t); LG(L"  link: dongle thread started (auto; connects when a dongle is plugged in)\r\n"); }
}

static void readSlotConfig(void)
{
    /* Only set the identity/mode defaults here. We do NOT read any config file at startup:
     * in citizen mode arming is deferred to the \MD poll (kill-file first), so the risky
     * announce can never fire before the USB kill-switch has been consulted. */
#ifdef CPVIEW_DEFAULT_TYPHON
    lstrcpy(g_slotName, L"typhon"); g_slotIdx = 5; g_passive = 0;   /* citizen: flashed as a slot */
#else
    lstrcpy(g_slotName, L"CPVIEW"); g_slotIdx = 0; g_passive = 1;   /* dev/Explorer diagnostic */
#endif
}

static BOOL CALLBACK enumCb(HWND h, LPARAM lp)
{
    WCHAR cls[80], ttl[80]; DWORD pid = 0;
    (void)lp; cls[0] = 0; ttl[0] = 0;
    GetClassName(h, cls, 80); GetWindowText(h, ttl, 80); GetWindowThreadProcessId(h, &pid);
    LG(L"  win cls=\"%s\" title=\"%s\" pid=%u%s\r\n", cls, ttl, pid, IsWindowVisible(h) ? L" [vis]" : L"");
    return TRUE;
}

/* The launcher locks all keys until its notice has been answered. With our window on top of it nobody could, and the unit seemed
 * stuck on our screen until the stick was pulled (v21 and before: when the notice came while we were taking the screen over). */
#define NOTICE_MS 10000                 /* the notice's program needs a few seconds until its window is there */
static DWORD g_noticeAt = 0;            /* when the launcher announced it, 0 = none */
static int   g_low = 0;                 /* our window is behind all others for it */
static int noticeUp(void)
{
    HWND a = FindWindow(L"abraham", NULL);                       /* the update program */
    if (a && IsWindowVisible(a)) return 1;
    if (g_noticeAt && GetTickCount() - g_noticeAt >= NOTICE_MS) g_noticeAt = 0;
    return g_noticeAt != 0;
}

/* to the front - or behind everything while there is a notice */
static void raiseSelf(HWND h)
{
    if (!g_passive && noticeUp()) {
        if (!g_low) LG(L"  notice of the launcher: staying behind it\r\n");
        g_low = 1;
        SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        return;
    }
    if (g_low) LG(L"  notice gone: back to the front\r\n");
    g_low = 0;
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetForegroundWindow(h);
}

/* now and then: the launcher may have told somebody else that a notice came or went */
static void noticeCheck(HWND h) { if (g_armed && !g_killed && !g_passive && IsWindowVisible(h) && noticeUp() != g_low) raiseSelf(h); }

/* send a cmd to kronos (slot mode only). wParam=(aux<<24)|(cmd<<16)|(src<<8)|len. */
static void sendToKronos(unsigned int cmd)
{
    HWND k; DWORD wp;
    if (g_passive) return;
    k = FindWindow(NULL, KRONOS_NAME);
    if (!k) { LG(L"  tx cmd=0x%02X FAILED: kronos not found\r\n", cmd); return; }
    wp = ((cmd & 0xFF) << 16) | (((DWORD)g_slotIdx & 0xFF) << 8);
    PostMessage(k, IPC_MSG, (WPARAM)wp, (LPARAM)0);
    LG(L"  tx cmd=0x%02X -> kronos\r\n", cmd);
}

/* The phone wants the car's own screen: the map, as if the MAP key had been pressed. This is the message kronos sends itself
 * for a key on the panel (command 0x33, two bytes: key, state), so everything it checks for a real key is checked here too
 * (power, reverse camera, lock). It answers with HIDE, the sound goes on, and DMB brings CarPlay back. */
#define KRONOS_KEY_WP  ((0x33 << 16) | (6 << 8) | 2)
#define KEY_MAP        10
static void showCarScreen(HWND h)
{
    static DWORD last = 0; DWORD now = GetTickCount(); HWND k;
    if (g_passive || !IsWindowVisible(h) || (last && now - last < 2000)) return;   /* both commands may come for one tap */
    k = FindWindow(NULL, KRONOS_NAME);
    if (!k) return;
    last = now;
    PostMessage(k, IPC_MSG, (WPARAM)KRONOS_KEY_WP, (LPARAM)KEY_MAP);
    LG(L"  phone asks for the car's screen -> MAP key\r\n");
}

/* --- v7 diagnostic decoders: name every kronos command + source index, timestamp every event,
 *     and track the data-hi "candidate source" so a remembered SWC/panel button-press ORDER can be
 *     lined up against the log 1:1. Names are best-effort (unknown -> "?"). --- */
static DWORD g_t0 = 0;        /* GetTickCount at startup; events are logged as [+<ms>] */
static int   g_lastHi = -1;   /* last data-hi byte, to flag source transitions */
static const WCHAR *cmdName(unsigned int c)
{
    switch (c) {
    case 0x06: return L"READY";        case 0x08: return L"INIT/RESET-ACK";
    case 0x0a: return L"FIRST_GUI";    case 0x0b: return L"SHOW";
    case 0x0c: return L"HIDE";         case 0x0d: return L"DISPLAY_ON";
    case 0x0f: return L"DISPLAY_OFF";  case 0x15: return L"SHOW_OK";
    case 0x12: return L"NOTICE_ON";    case 0x13: return L"NOTICE_OFF";
    case 0x16: return L"HIDE_OK";      case 0x17: return L"DISP_ON_OK";
    case 0x19: return L"DISP_OFF_OK";  case 0x1e: return L"SLEEP_OK";
    case 0x1f: return L"RGEAR_ON";     case 0x20: return L"RGEAR_OFF";
    case 0x24: return L"SLEEP";        case 0x25: return L"SELF_DESTROY";
    case 0x2a: return L"?0x2A";        case 0x43: return L"KEY?0x43";
    case 0x44: return L"KEY?0x44";     default:   return L"?";
    }
}
static const WCHAR *srcName(unsigned int s)
{
    switch (s) {
    case 0x05: return L"typhon/DMB";   case 0x10: return L"pandora";
    case 0x14: return L"LGENavi";      case 0x24: return L"pleiades";
    case 0x29: return L"abraham";      default:   return L"?";
    }
}

/* window first, then the picture: the reverse camera must not wait for a decoder */
static void screenOff(HWND h) { ShowWindow(h, SW_HIDE); cpvideo_show(0); videoStop(); }
static void screenOn(HWND h)
{
    if (!g_passive && noticeUp()) { ShowWindow(h, SW_SHOWNA); raiseSelf(h); } else ShowWindow(h, SW_SHOW);
    cpvideo_show(1);
}

/* finger on the window -> dongle. 1 = the session took it */
static int touch(HWND h, int action, LPARAM lp)
{
    static int down = 0; static DWORD last = 0;
    RECT rc; int x = (short)LOWORD(lp), y = (short)HIWORD(lp); DWORD now = GetTickCount();
    if (!g_lk.running) { down = 0; return 0; }          /* before the picture there is nothing on the phone's side to touch */
    if (action == CP_TOUCH_DOWN) { down = 1; SetCapture(h); }
    else if (!down) return 1;
    else if (action == CP_TOUCH_UP) { down = 0; ReleaseCapture(); }
    else if (now - last < 15) return 1;          /* no more than the dongle can use */
    last = now;
    GetClientRect(h, &rc);
    if (rc.right > 0 && rc.bottom > 0)
        cplink_send_touch(&g_lk, action, x * 10000 / rc.right, y * 10000 / rc.bottom);
    return 1;
}

static void onKronosCmd(HWND h, unsigned int cmd)
{
    if (g_passive) return;             /* passive: never act, only the log above */
    switch (cmd) {
    case CMD_INITIALIZE:           sendToKronos(ACK_INITIALIZE_OK); break;   /* reply only; 0x08 = reset ACK */
    /* BACKGROUND AUDIO (v8): audio is NOT tied to screen visibility. Own/assert it on SHOW and keep
     * it playing across HIDE/DISPLAY_OFF/RGEAR (nav, settings, reverse) so CarPlay/AA music does not
     * stop. Do NOT re-grab while hidden -> a source that legitimately takes audio (radio/USB/phone)
     * is not fought; returning to our screen (SHOW) re-grabs. Only SLEEP/DESTROY stop the audio. */
    case CMD_SHOW:                 screenOn(h); raiseSelf(h); grabAudio(); sendToKronos(ACK_SHOW_OK); videoStart(h); break;
    case CMD_HIDE:                 g_wasShown = 0; screenOff(h); sendToKronos(ACK_HIDE_OK); break;          /* keep audio playing */
    case CMD_DISPLAY_ON_SOUND_ON:  screenOn(h); grabAudio(); sendToKronos(ACK_DISPLAY_ON_OK); videoStart(h); break;
    case CMD_DISPLAY_OFF_SOUND_ON: screenOff(h); sendToKronos(ACK_DISPLAY_OFF_OK); break;                   /* keep audio playing */
    case CMD_NOTICE_ON:            g_noticeAt = GetTickCount() | 1; if (IsWindowVisible(h)) raiseSelf(h); break;
    case CMD_NOTICE_OFF:           g_noticeAt = 0; if (IsWindowVisible(h)) raiseSelf(h); break;
    case CMD_RGEAR_ON:             if (IsWindowVisible(h)) g_wasShown = 1; screenOff(h); break;             /* remember foreground state; keep audio */
    case CMD_RGEAR_OFF:            if (g_wasShown) { g_wasShown = 0; screenOn(h); raiseSelf(h); grabAudio(); videoStart(h); } break;  /* restore ONLY if we owned the screen before reverse */
    case CMD_SLEEP_MODE:           screenOff(h); sendToKronos(ACK_SLEEP_MODE_CONFIRM); break;
    case CMD_SELF_DESTROY:         PostQuitMessage(0); break;
    default:                       break;
    }
}


/* The connection page, up while the dongle is there and no phone is. The first wireless connection is made on the phone:
 * its owner must know which name to look for, and that is the dongle's, not ours. */
static int buttons(void)                        /* 0 = none, 1 = connect and pair, 2 = the wide one: cable, or wireless again */
{
    LONG st = g_lk.status;
    if (g_stopped || g_noVideo || g_lk.running) return 0;
    if (g_lk.wiredAt) return 2;
    if (!g_lk.open || g_lk.rebootAt) return 0;
    if (g_lk.plugged) return g_lk.wireless ? 2 : 0;
    return st >= CP_ST_FOUND && st != CP_ST_PAIRING ? 2 : 1;        /* a phone is on its way over the air */
}

static int g_pressed = -1;                      /* button under the finger */

static void redraw(HWND h) { RECT r, s; ui_buttonRect(0, &r); ui_buttonRect(1, &s); r.right = s.right; InvalidateRect(h, &r, FALSE); }

/* finger on the page. A button acts when it is let go, like the stock ones. 1 = taken */
static int pressButton(HWND h, UINT m, LPARAM lp)
{
    static int kind; int was = g_pressed, now;
    if (m == WM_LBUTTONDOWN) { if ((kind = buttons()) == 0 || (g_pressed = ui_hit((short)LOWORD(lp), (short)HIWORD(lp))) < 0) return 0; SetCapture(h); redraw(h); return 1; }
    if (was < 0) return 0;
    now = ui_hit((short)LOWORD(lp), (short)HIWORD(lp));
    if (m == WM_LBUTTONUP || (kind == 2 ? now < 0 : now != was)) { g_pressed = -1; ReleaseCapture(); redraw(h); }
    if (m == WM_LBUTTONUP && (kind == 2 ? now >= 0 : now == was) && buttons() == kind) {      /* not if the page has changed under the finger */
        if (kind == 2) { LG(L"tap -> %s\r\n", g_lk.wiredAt ? L"wireless again" : L"cable"); cplink_wired(&g_lk, !g_lk.wiredAt); }
        else {
            LG(L"tap -> %s\r\n", was ? L"pair a new phone" : L"connect the known phone");
            g_lk.pairAt = was ? GetTickCount() | 1 : 0;
            cplink_connect(&g_lk, was);
        }
    }
    return 1;
}

static void widen(WCHAR *to, const char *s) { while ((*to++ = (WCHAR)(unsigned char)*s++) != 0) ; }

static void paintPage(HWND h, HDC dc, const RECT *dirty)
{
    static const BYTE what[][3] = {              /* by cp_status_t: text, what to do, still going on */
        { S_READY, T_WAIT, 0 }, { S_SEARCHING, T_WAIT, 1 }, { S_NOT_FOUND, T_BT_ON, 0 }, { S_FAILED, T_RETRY, 0 }, { S_OPEN, T_CHOOSE, 1 },
        { S_FOUND, T_CONNECTING, 1 }, { S_PAIRING, T_CONFIRM, 1 }, { S_BLUETOOTH, T_CONFIRM, 1 }, { S_WIFI, T_STARTING, 1 } };
    ui_page_t p; WCHAR name[32], pin[16]; LONG st = g_lk.status; int m, t;
    memset(&p, 0, sizeof(p)); p.pressed = g_pressed;
    if (st < 0 || st >= (LONG)(sizeof(what) / sizeof(what[0]))) st = 0;
    if (g_stopped)       { m = S_STOPPED; t = T_STOPPED; }
    else if (g_noVideo)  { m = S_NO_VIDEO; t = T_NO_VIDEO; }
    else if (g_lk.wiredAt) { m = S_WIRED; t = T_WIRED; p.busy = 1; }
    else if (g_lk.plugged) { p.busy = 1; m = g_lk.wireless && !g_lk.running ? S_BLUETOOTH : S_PHONE; t = m == S_PHONE ? T_STARTING : T_WIFI_WAIT; }
    else if (g_lk.rebootAt && GetTickCount() - g_lk.rebootAt < 60000) { m = S_REBOOT; t = T_REBOOT; p.busy = 1; }
    else if (!g_lk.open) { m = S_NO_DONGLE; t = T_PLUG; }
    else {
        m = what[st][0]; t = what[st][1]; p.busy = what[st][2];
        if (g_lk.wifiFails && st < CP_ST_FOUND) t = T_WIFI_FAILED;      /* Bluetooth worked, but no picture came over Wi-Fi */
        widen(name, g_lk.btName); widen(pin, g_lk.pin);
        p.label = ui_s(L_NAME); p.value = name; p.pin = pin;
    }
    p.main = ui_s(m); p.sub = ui_s(t);
    p.buttons = buttons(); p.wide = ui_s(g_lk.wiredAt ? B_WIRELESS : B_WIRED);
    m = cpcap_state();
    if (m != CAP_IDLE) p.note = ui_s(m == CAP_MOVING ? N_COPYING : m == CAP_MOVED ? N_COPIED : N_COPY_FAILED);
    ui_paint(dc, dirty, &p);
    if (p.busy) SetTimer(h, UI_TIMER_ID, UI_STEP_MS, NULL); else KillTimer(h, UI_TIMER_ID);
}

static void paint(HWND h)
{
    PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
    if (cpvideo_paint(dc)) { KillTimer(h, UI_TIMER_ID); ui_free(); }
    else paintPage(h, dc, &ps.rcPaint);
    EndPaint(h, &ps);
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == IPC_MSG) {
        DWORD w = (DWORD)wp;
        unsigned int aux = (w >> 24) & 0xFF, cmd = (w >> 16) & 0xFF, src = (w >> 8) & 0xFF, len = w & 0xFF;
        g_gotIpc = 1;    /* kronos is talking to us -> stop the boot re-announce */
        {
            unsigned int hi = (((DWORD)lp) >> 8) & 0xFF, lo = ((DWORD)lp) & 0xFF;
            LG(L"[+%6ums] IPC rx cmd=0x%02X(%s) src=%u(%s) aux=%u len=%u data=0x%08X [hi=0x%02X(%s) lo=0x%02X]%s\r\n",
               GetTickCount() - g_t0, cmd, cmdName(cmd), src, srcName(src), aux, len, (DWORD)lp,
               hi, srcName(hi), lo, (g_armed && !g_killed) ? L"" : L" [UNARMED: ignored]");
            if ((int)hi != g_lastHi) {
                LG(L"           ^ data-hi (candidate source) 0x%02X -> 0x%02X(%s)\r\n",
                   g_lastHi < 0 ? 0u : (unsigned)g_lastHi, hi, srcName(hi));
                g_lastHi = (int)hi;
            }
        }
        if (len == 1 && (cmd == CMD_LANGUAGE || cmd == CMD_SKIN)) {       /* changed in the unit's settings; the file is written later */
            if (cmd == CMD_LANGUAGE) ui_language((int)(lp & 0xFF)); else ui_skin((int)(lp & 0xFF));
            if (!g_lk.running) InvalidateRect(h, NULL, FALSE);
        }
        if (g_armed && !g_killed) onKronosCmd(h, cmd);   /* never act before the USB arm/kill check */
        return 0;
    }
    switch (m) {
    case WM_PAINT:              paint(h); return 0;
    case WM_TIMER:
        if (wp == 1) { LG(L"auto-exit timer\r\n"); PostQuitMessage(0); return 0; }
        if (wp == UI_TIMER_ID) {
            RECT r;
            if (!IsWindowVisible(h)) KillTimer(h, UI_TIMER_ID);      /* the next paint starts it again */
            else { ui_iconRect(&r); InvalidateRect(h, &r, FALSE); }
            return 0;
        }
        if (wp == LOG_TIMER_ID) {
            static int note = CAP_IDLE;
            logTimer(); noticeCheck(h);
            if (!g_lk.running && IsWindowVisible(h) && ui_barChanged()) { RECT r; ui_barRect(&r); InvalidateRect(h, &r, FALSE); }
            if (note != cpcap_state()) { note = cpcap_state(); if (!g_lk.running) InvalidateRect(h, NULL, FALSE); }
            return 0;
        }
        if (wp == POLL_TIMER_ID) {
            /* AUTO-ARM by default, kill-file FIRST (v8: no arm file - boot straight into operation).
             * A \MD\cpview_off.txt still forces inert. Wait for \MD to mount (so the kill file is
             * really checkable) or a short cap, then announce. Window is up (hidden keep-alive). */
            static int seen = 0;            /* \MD has been there for a whole period: its files can be trusted */
            int md = GetFileAttributes(L"\\MD") != 0xFFFFFFFF;
            if (killFilePresent()) {
                g_killed = 1; KillTimer(h, POLL_TIMER_ID);
                LG(L"KILL FILE (\\MD\\cpview_off.txt) present -> staying INERT (behave like stock).\r\n");
                return 0;
            }
            if ((md && seen++) || GetTickCount() - g_pollStart >= ARM_CAP_MS) {
                KillTimer(h, POLL_TIMER_ID);
                g_armed = 1;
                LG(L"ARMED (auto; kill-file absent) -> slot \"%s\" idx=%d. announcing READY.\r\n", g_slotName, g_slotIdx);
                announceBoot();
                startLink();
                g_announceStart = GetTickCount();
                SetTimer(h, ANNOUNCE_TIMER_ID, ANNOUNCE_PERIOD_MS, NULL);
            }
            return 0;
        }
        if (wp == ANNOUNCE_TIMER_ID) {
            if (g_gotIpc) { KillTimer(h, ANNOUNCE_TIMER_ID); LG(L"announce: kronos replied, retry off\r\n"); return 0; }
            if (GetTickCount() - g_announceStart >= ANNOUNCE_CAP_MS) {
                KillTimer(h, ANNOUNCE_TIMER_ID);
                LG(L"announce: 5min cap reached, retry off (still alive, keep-alive only)\r\n");
                return 0;
            }
            g_announceTries++;
            LG(L"announce retry #%d (no IPC yet)\r\n", g_announceTries);
            announceBoot();
            return 0;
        }
        return 0;
    case WM_LBUTTONDOWN:        if (touch(h, CP_TOUCH_DOWN, lp) || pressButton(h, m, lp)) return 0; LG(L"tap -> re-raise\r\n"); raiseSelf(h); return 0;
    case WM_MOUSEMOVE:          if (!pressButton(h, m, lp)) touch(h, CP_TOUCH_MOVE, lp); return 0;
    case WM_LBUTTONUP:          if (!pressButton(h, m, lp)) touch(h, CP_TOUCH_UP, lp); return 0;
    case WM_LBUTTONDBLCLK:      /* a slot app must not end itself: only the Explorer-run variant does */
        if (g_passive) { LG(L"double-tap -> exit\r\n"); PostQuitMessage(0); }
        else if (!touch(h, CP_TOUCH_DOWN, lp)) pressButton(h, WM_LBUTTONDOWN, lp);
        return 0;
    case WM_SESSION:
        SetThreadPriority(GetCurrentThread(), wp ? THREAD_PRIORITY_ABOVE_NORMAL : THREAD_PRIORITY_NORMAL);     /* touches must not wait for the decoder */
        if (wp) { videoStop(); if (IsWindowVisible(h)) grabAudio(); }
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_HOSTUI:             showCarScreen(h); return 0;
    case WM_STATUS:             if (!g_lk.running) InvalidateRect(h, NULL, FALSE); return 0;
    case WM_ACTIVATE:           LG(L"WM_ACTIVATE active=0x%04X\r\n", (DWORD)(wp & 0xFFFF)); break;
    case WM_KILLFOCUS:          LG(L"WM_KILLFOCUS\r\n"); break;
    /* capture any hard-key / SWC / rotary that arrives as a real Windows key message (the other
     * delivery path besides kronos' 0x8096 forward). vk=wParam, repeat/flags=lParam. */
    case WM_KEYDOWN:            LG(L"[+%6ums] *** WM_KEYDOWN vk=0x%02X (%u) lp=0x%08X\r\n", GetTickCount()-g_t0, (DWORD)wp, (DWORD)wp, (DWORD)lp); return 0;
    case WM_KEYUP:              LG(L"[+%6ums] *** WM_KEYUP   vk=0x%02X (%u)\r\n", GetTickCount()-g_t0, (DWORD)wp, (DWORD)wp); return 0;
    case WM_SYSKEYDOWN:         LG(L"[+%6ums] *** WM_SYSKEYDOWN vk=0x%02X (%u)\r\n", GetTickCount()-g_t0, (DWORD)wp, (DWORD)wp); break;
    case WM_SYSKEYUP:           LG(L"[+%6ums] *** WM_SYSKEYUP vk=0x%02X (%u)\r\n", GetTickCount()-g_t0, (DWORD)wp, (DWORD)wp); break;
    case WM_CHAR:               LG(L"[+%6ums] *** WM_CHAR 0x%04X\r\n", GetTickCount()-g_t0, (DWORD)wp); return 0;
    case WM_HOTKEY:             LG(L"[+%6ums] *** WM_HOTKEY id=%u lp=0x%08X\r\n", GetTickCount()-g_t0, (DWORD)wp, (DWORD)lp); return 0;
    case WM_COPYDATA: {
        COPYDATASTRUCT *c = (COPYDATASTRUCT *)lp;
        LG(L"WM_COPYDATA from=0x%08X dwData=0x%08X cb=%u\r\n", (DWORD)wp, c ? (DWORD)c->dwData : 0, c ? c->cbData : 0);
        return 1; }
    case (WM_APP + 0x20): {   /* ISV hook (MatMessage.dll) forwarded a hard key; wp = remocon code (raw+300) */
        DWORD cpcmd = 0;
        switch ((DWORD)wp) {
        case 307: cpcmd = CPCMD_SIRI;        break;   /* voice assistant trigger (CONFIRMED on-unit) */
        case 323: case 332: cpcmd = CPCMD_SIRI; break;/* voice end / long-press variant -> Siri toggle (verify) */
        case 309: cpcmd = CPCMD_KEY_CALL;    break;   /* call       (order-matched; verify on the live CarPlay run) */
        case 308: cpcmd = CPCMD_KEY_ENDCALL; break;   /* call end   */
        case 301: cpcmd = CPCMD_KEY_NEXT;    break;   /* SWC track next (the other way round it skipped backwards, tried on the unit) */
        case 302: cpcmd = CPCMD_KEY_PREV;    break;   /* SWC track prev */
        default:  break;                              /* volume/other = not forwarded (MICOM handles volume) */
        }
        LG(L"[+%6ums] hardkey code=%u -> cpcmd=%u%s\r\n", GetTickCount() - g_t0, (DWORD)wp, cpcmd, (cpcmd && g_lk.plugged) ? L" sent" : L"");
        if (cpcmd && g_lk.plugged) cplink_send_command(&g_lk, cpcmd);
        return 0; }
    case (WM_APP + 0x24):       /* ISV hook: day or night, decided like the unit's own screens; wp = 1 night */
        LG(L"[+%6ums] %s%s\r\n", GetTickCount() - g_t0, wp ? L"night" : L"day", g_lk.plugged ? L" sent" : L"");
        cplink_set_night(&g_lk, wp != 0);
        return 0;
    default:
        /* log EVERY other message (a hard key might arrive as a custom/standard window message,
         * not only WM_KEYDOWN) minus high-frequency noise, so the button-press census is complete. */
        switch (m) {
        case WM_SETCURSOR: case WM_ERASEBKGND:
            break;
        default:
            LG(L"[+%6ums] msg 0x%04X wp=0x%08X lp=0x%08X\r\n", GetTickCount()-g_t0, m, (DWORD)wp, (DWORD)lp);
            break;
        }
        break;
    }
    return DefWindowProc(h, m, wp, lp);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPWSTR cmd, int show)
{
    WNDCLASS wc; HWND h; MSG msg; int cx, cy; SYSTEMTIME st;
    (void)hp; (void)cmd; (void)show;

    cplink_init(&g_lk);      /* the window's thread may ask it things from the first message on */
    openLog();
    g_t0 = GetTickCount();
    readSlotConfig();
    GetLocalTime(&st);
    LG(L"\r\n======== cpview v31 (auto-arm, kill file only, dongle link + usb driver, sw decoder) %04u-%02u-%02u %02u:%02u:%02u  mode=%s class=\"%s\" idx=%d\r\n",
       st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
       g_passive ? L"DEV/PASSIVE(no kronos)" : L"CITIZEN(auto-arm, kill-file first)", g_slotName, g_slotIdx);

    /* live slot census FIRST (flushed), before we create any window */
    LG(L"== top-level windows (what is running now) ==\r\n");
    EnumWindows(enumCb, 0);
    LG(L"== end window list ==\r\n");

    memset(&wc, 0, sizeof(wc));
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hi;
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = g_slotName;
    RegisterClass(&wc);

    cx = GetSystemMetrics(SM_CXSCREEN);
    cy = GetSystemMetrics(SM_CYSCREEN);
    LG(L"screen %dx%d, creating window...\r\n", cx, cy);

    h = CreateWindowEx(WS_EX_TOPMOST, g_slotName, g_slotName,
                       WS_POPUP | (g_passive ? WS_VISIBLE : 0), 0, 0, cx, cy, NULL, NULL, hi, NULL);
    if (!h) { LG(L"CreateWindow failed %u\r\n", GetLastError()); if (g_log != INVALID_HANDLE_VALUE) CloseHandle(g_log); return 1; }
    SetTimer(h, LOG_TIMER_ID, LOG_PERIOD_MS, NULL);
    g_hwnd = h;                            /* dongle video renders as a child of this window */
    g_cpEvt = CreateEvent(NULL, TRUE, FALSE, L"cp_vlink");   /* manual-reset; signalled while a CarPlay/AA session is live */

    if (g_passive) {
        /* diagnostic: visible, topmost, auto-exit after 45s */
        ShowWindow(h, SW_SHOW); UpdateWindow(h); raiseSelf(h);
        SetTimer(h, 1, 45000, NULL);
        LG(L"window up (PASSIVE, visible, topmost, 45s auto-exit). not talking to kronos.\r\n");
    } else {
        /* slot citizen (e.g. flashed as typhon.exe): start HIDDEN, keep-alive, no auto-exit;
         * kronos drives visibility via SHOW/HIDE/RGEAR. */
        ShowWindow(h, SW_HIDE);
        LG(L"window up (CITIZEN \"%s\", hidden keep-alive). auto-arm unless \\MD\\cpview_off.txt "
           L"(kill-switch) is present.\r\n", g_slotName);
        /* Do NOT announce yet. Defer every risky action to the \MD poll, which checks the
         * kill-file FIRST -> the USB kill-switch is always consulted before any takeover. */
        g_pollStart = GetTickCount();
        SetTimer(h, POLL_TIMER_ID, POLL_PERIOD_MS, NULL);
    }

    while (GetMessage(&msg, NULL, 0, 0)) { TranslateMessage(&msg); DispatchMessage(&msg); }

    LG(L"exit\r\n");
    if (g_log != INVALID_HANDLE_VALUE) { FlushFileBuffers(g_log); CloseHandle(g_log); }
    return 0;
}
