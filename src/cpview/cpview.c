/*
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
 * Build: build.bat. Run via CE Explorer (the unit engineering file-explorer).
 */
#include <windows.h>

#define IPC_MSG        0x8096
#define KRONOS_NAME    L"kronos"

/* COMMON_CMD_* (kronos->app) */
#define CMD_INITIALIZE            0x08
#define CMD_FIRST_GUI_READY       0x0a
#define CMD_SHOW                  0x0b
#define CMD_HIDE                  0x0c
#define CMD_DISPLAY_ON_SOUND_ON   0x0d
#define CMD_DISPLAY_OFF_SOUND_ON  0x0f
#define CMD_RGEAR_ON              0x1f
#define CMD_RGEAR_OFF             0x20
#define CMD_SLEEP_MODE            0x24
#define CMD_SELF_DESTROY          0x25
/* COMMON_CMD_* (app->kronos) */
#define ACK_READY                 0x06
#define ACK_INITIALIZE_OK         0x08   /* 0x08 = FACTORY-RESET ack. NEVER send unsolicited (resets the unit). Reply only. */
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
#define POLL_CAP_MS      (20u * 1000u) /* wait up to 20s for \MD + config, else stay inert */

/* --- audio-path diagnostic: play a test tone via the SoC audio device while SHOWn, to prove
 *     the typhon/DMB source actually routes SoC PCM to the amp/speakers (the hidden audio risk).
 *     PlaySoundW is resolved at runtime from coredll (CE import-lib presence is uncertain). --- */
typedef int (WINAPI *PLAYSOUNDW_T)(const WCHAR*, HMODULE, DWORD);
static PLAYSOUNDW_T g_playSound = NULL;
static unsigned char g_wav[18100];   /* in-memory WAV (22050Hz mono 16-bit square tone) */
static int    g_wavLen = 0;
static int    g_audioOn = 0;
#define SND_ASYNC_     0x0001
#define SND_NODEFAULT_ 0x0002
#define SND_MEMORY_    0x0004
#define SND_LOOP_      0x0008

static void LG(const WCHAR *fmt, ...)
{
    WCHAR b[512]; DWORD n, w; va_list ap;
    va_start(ap, fmt); wvsprintf(b, fmt, ap); va_end(ap);
    n = lstrlen(b);
    if (g_log != INVALID_HANDLE_VALUE) {
        WriteFile(g_log, b, n * sizeof(WCHAR), &w, NULL);
        FlushFileBuffers(g_log);     /* write-through: survive a reboot */
    }
}
static void openLog(void)
{
    WCHAR exe[MAX_PATH], path[MAX_PATH]; int i, j, cut = -1;
    /* prefer the USB stick (\MD) so a boot-time log survives a revert-reflash of the internal FS */
    g_log = CreateFile(L"\\MD\\cpview_log.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (g_log != INVALID_HANDLE_VALUE) return;
    if (GetModuleFileName(NULL, exe, MAX_PATH) > 0) {
        for (i = 0; exe[i]; i++) if (exe[i] == L'\\') cut = i;
        if (cut >= 0 && cut + 20 < MAX_PATH) {
            for (j = 0; j <= cut; j++) path[j] = exe[j];
            path[cut + 1] = 0; lstrcat(path, L"cpview_log.txt");
            g_log = CreateFile(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (g_log != INVALID_HANDLE_VALUE) return;
        }
    }
    g_log = CreateFile(L"\\Storage Card\\cpview_log.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

static void sendToKronos(unsigned int cmd);   /* fwd decl (defined after the window helpers) */

/* MASTER OFF SWITCH: if \MD\cpview_off.txt (USB root) or a cpview_off.txt beside the exe exists,
 * cpview does NOTHING risky this boot (no announce, no foreground, no audio) — only a hidden
 * keep-alive window so kronos' watchdog stays satisfied. Drop this file on the USB to instantly
 * neutralize whatever we're testing. (Same timing caveat as any USB read: works once \MD is
 * mounted; the real anti-brick is the safe default below, this is the explicit kill on top.) */
static int killFilePresent(void)
{
    WCHAR exe[MAX_PATH], path[MAX_PATH]; int i, j, cut = -1;
    if (GetFileAttributes(L"\\MD\\cpview_off.txt") != 0xFFFFFFFF) return 1;
    if (GetModuleFileName(NULL, exe, MAX_PATH) > 0) {
        for (i = 0; exe[i]; i++) if (exe[i] == L'\\') cut = i;
        if (cut >= 0 && cut + 20 < MAX_PATH) {
            for (j = 0; j <= cut; j++) path[j] = exe[j];
            path[cut + 1] = 0; lstrcat(path, L"cpview_off.txt");
            if (GetFileAttributes(path) != 0xFFFFFFFF) return 1;
        }
    }
    return 0;
}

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

/* build an in-memory WAV: 22050 Hz mono 16-bit square wave, 735 Hz (30 samples/period -> clean
 * loop), ~0.4 s. No float/math lib needed. All header offsets are naturally aligned (MIPS-safe). */
static void buildTone(void)
{
    const int sr = 22050, samples = 9000, data = samples * 2;
    const short amp = 8000;
    unsigned char *b = g_wav; int i;
    b[0]='R';b[1]='I';b[2]='F';b[3]='F';           *(DWORD*)(b+4)  = (DWORD)(36 + data);
    b[8]='W';b[9]='A';b[10]='V';b[11]='E';
    b[12]='f';b[13]='m';b[14]='t';b[15]=' ';       *(DWORD*)(b+16) = 16;
    *(WORD*)(b+20)=1; *(WORD*)(b+22)=1;            *(DWORD*)(b+24) = (DWORD)sr;
    *(DWORD*)(b+28)=(DWORD)(sr*2); *(WORD*)(b+32)=2; *(WORD*)(b+34)=16;
    b[36]='d';b[37]='a';b[38]='t';b[39]='a';       *(DWORD*)(b+40) = (DWORD)data;
    for (i = 0; i < samples; i++)
        *(short*)(b + 44 + i*2) = ((i % 30) < 15) ? amp : (short)-amp;
    g_wavLen = 44 + data;
}
static void loadAudio(void)
{
    HMODULE c = GetModuleHandle(L"coredll.dll");
    if (!c) c = LoadLibrary(L"coredll.dll");
    if (c) {
        g_playSound = (PLAYSOUNDW_T)GetProcAddress(c, L"PlaySoundW");
        if (!g_playSound) g_playSound = (PLAYSOUNDW_T)GetProcAddress(c, L"PlaySound");
    }
    LG(L"  audio: PlaySound %s, wav=%d bytes\r\n", g_playSound ? L"resolved" : L"NOT FOUND", g_wavLen);
}
static void audioStart(void)
{
    if (g_passive || !g_playSound || g_audioOn) return;
    g_playSound((const WCHAR*)g_wav, NULL, SND_MEMORY_|SND_ASYNC_|SND_LOOP_|SND_NODEFAULT_);
    g_audioOn = 1;
    LG(L"  audio: test tone STARTED (SoC out; audible only if amp is on our source)\r\n");
}
static void audioStop(void)
{
    if (!g_playSound || !g_audioOn) return;
    g_playSound(NULL, NULL, 0);
    g_audioOn = 0;
    LG(L"  audio: test tone stopped\r\n");
}

/* read "<name> <idx>" from cpview_slot.txt -> slot-citizen mode. absent/invalid = passive. */
static int readCfgFrom(const WCHAR *path)
{
    HANDLE f; char buf[128]; DWORD rd = 0; int i, k, idx; WCHAR nm[48];
    f = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    if (!ReadFile(f, buf, sizeof(buf) - 1, &rd, NULL)) { CloseHandle(f); return 0; }
    CloseHandle(f);
    buf[rd] = 0;
    i = 0; while (buf[i] == ' ' || buf[i] == '\t' || buf[i] == '\r' || buf[i] == '\n') i++;
    k = 0; while (buf[i] && buf[i] != ' ' && buf[i] != '\t' && buf[i] != '\r' && buf[i] != '\n' && k < 47) nm[k++] = (WCHAR)(unsigned char)buf[i++];
    nm[k] = 0;
    if (k == 0) return 0;
    while (buf[i] == ' ' || buf[i] == '\t') i++;
    if (buf[i] < '0' || buf[i] > '9') return 0;
    idx = 0; while (buf[i] >= '0' && buf[i] <= '9') { idx = idx * 10 + (buf[i] - '0'); i++; }
    lstrcpy(g_slotName, nm); g_slotIdx = idx; g_passive = 0;
    return 1;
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

static void raiseSelf(HWND h)
{
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetForegroundWindow(h);
}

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

static void onKronosCmd(HWND h, unsigned int cmd)
{
    if (g_passive) return;             /* passive: never act, only the log above */
    switch (cmd) {
    case CMD_INITIALIZE:           sendToKronos(ACK_INITIALIZE_OK); break;   /* reply only; 0x08 = reset ACK */
    case CMD_SHOW:                 ShowWindow(h, SW_SHOW); raiseSelf(h); audioStart(); sendToKronos(ACK_SHOW_OK); break;
    case CMD_HIDE:                 audioStop(); ShowWindow(h, SW_HIDE); sendToKronos(ACK_HIDE_OK); break;
    case CMD_DISPLAY_ON_SOUND_ON:  ShowWindow(h, SW_SHOW); audioStart(); sendToKronos(ACK_DISPLAY_ON_OK); break;
    case CMD_DISPLAY_OFF_SOUND_ON: audioStop(); ShowWindow(h, SW_HIDE); sendToKronos(ACK_DISPLAY_OFF_OK); break;
    case CMD_RGEAR_ON:             audioStop(); ShowWindow(h, SW_HIDE); break;
    case CMD_RGEAR_OFF:            ShowWindow(h, SW_SHOW); raiseSelf(h); audioStart(); break;
    case CMD_SLEEP_MODE:           sendToKronos(ACK_SLEEP_MODE_CONFIRM); break;
    case CMD_SELF_DESTROY:         audioStop(); PostQuitMessage(0); break;
    default:                       break;
    }
}

static void paint(HWND h)
{
    PAINTSTRUCT ps; HDC dc; RECT rc, r; HBRUSH b;
    dc = BeginPaint(h, &ps);
    GetClientRect(h, &rc);
    b = CreateSolidBrush(RGB(0, 0, 0)); FillRect(dc, &rc, b); DeleteObject(b);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    r = rc; r.bottom = rc.bottom / 2;
    DrawText(dc, L"CarPlay / Android Auto", -1, &r, DT_CENTER | DT_BOTTOM | DT_SINGLELINE);
    SetTextColor(dc, RGB(160, 200, 255));
    r = rc; r.top = rc.bottom / 2 + 20;
    DrawText(dc, L"Connect the dongle - waiting...", -1, &r, DT_CENTER | DT_TOP | DT_SINGLELINE);
    if (!g_passive) {
        SetTextColor(dc, RGB(120, 160, 120));
        r = rc; r.top = rc.bottom - 40; r.bottom = rc.bottom - 10;
        DrawText(dc, L"[diag] key-log on - audio tone on SHOW", -1, &r, DT_CENTER | DT_TOP | DT_SINGLELINE);
    }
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
        if (g_armed && !g_killed) onKronosCmd(h, cmd);   /* never act before the USB arm/kill check */
        return 0;
    }
    switch (m) {
    case WM_PAINT:              paint(h); return 0;
    case WM_TIMER:
        if (wp == 1) { LG(L"auto-exit timer\r\n"); PostQuitMessage(0); return 0; }
        if (wp == POLL_TIMER_ID) {
            /* USB-gated arm, kill-file first. Runs until \MD gives us an answer or we time out.
             * The window is already up (hidden keep-alive) so the watchdog is happy meanwhile. */
            if (killFilePresent()) {
                g_killed = 1; KillTimer(h, POLL_TIMER_ID);
                LG(L"KILL FILE (\\MD\\cpview_off.txt) present -> staying INERT (behave like stock).\r\n");
                return 0;
            }
            if (readCfgFrom(L"\\MD\\cpview_slot.txt")) {   /* arm only when \MD is mounted AND kill absent */
                KillTimer(h, POLL_TIMER_ID);
                g_armed = 1;
                LG(L"ARMED by \\MD\\cpview_slot.txt (kill-file absent) -> slot idx=%d. announcing.\r\n", g_slotIdx);
                announceBoot();
                g_announceStart = GetTickCount();
                SetTimer(h, ANNOUNCE_TIMER_ID, ANNOUNCE_PERIOD_MS, NULL);
                return 0;
            }
            if (GetTickCount() - g_pollStart >= POLL_CAP_MS) {
                KillTimer(h, POLL_TIMER_ID);
                LG(L"no \\MD config within %us -> staying INERT (safe default).\r\n", POLL_CAP_MS / 1000);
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
    case WM_LBUTTONDOWN:        LG(L"tap -> re-raise\r\n"); raiseSelf(h); return 0;
    case WM_LBUTTONDBLCLK:      LG(L"double-tap -> exit\r\n"); PostQuitMessage(0); return 0;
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
    default:
        /* log EVERY other message (a hard key might arrive as a custom/standard window message,
         * not only WM_KEYDOWN) minus high-frequency noise, so the button-press census is complete. */
        switch (m) {
        case WM_SETCURSOR: case WM_MOUSEMOVE: case WM_ERASEBKGND:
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

    openLog();
    g_t0 = GetTickCount();
    readSlotConfig();
    buildTone();
    loadAudio();
    GetLocalTime(&st);
    LG(L"cpview v7 (full key+source logging) %04u-%02u-%02u %02u:%02u:%02u  mode=%s class=\"%s\" idx=%d\r\n",
       st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
       g_passive ? L"DEV/PASSIVE(no kronos)" : L"CITIZEN(USB-gated arm, kill-file first)", g_slotName, g_slotIdx);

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

    if (g_passive) {
        /* diagnostic: visible, topmost, auto-exit after 45s */
        ShowWindow(h, SW_SHOW); UpdateWindow(h); raiseSelf(h);
        SetTimer(h, 1, 45000, NULL);
        LG(L"window up (PASSIVE, visible, topmost, 45s auto-exit). not talking to kronos.\r\n");
    } else {
        /* slot citizen (e.g. flashed as typhon.exe): start HIDDEN, keep-alive, no auto-exit;
         * kronos drives visibility via SHOW/HIDE/RGEAR. */
        ShowWindow(h, SW_HIDE);
        LG(L"window up (CITIZEN \"%s\", hidden keep-alive, UNARMED). waiting for \\MD: "
           L"cpview_off.txt=stay stock, cpview_slot.txt=arm & take the slot.\r\n", g_slotName);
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
