/*
 * audiotest.exe - dongle-free, NO-REFLASH audio-source FINDER (run from USB via CE Explorer:
 *   the unit engineering file-explorer -> \MD\audiotest.exe).
 *
 * The head unit amp plays ONE audio source at a time, chosen by phoenix/CAudioMicom. Our app writes
 * PCM to the SoC waveOut; that is only audible when the active source = the waveOut path (aaview
 * found "USB media" = source 3 on SW 5.2.07, but the index may differ on this firmware). So this
 * tool lets you FIND it by EAR: it plays a continuous 735 Hz tone and, on each screen TAP, switches
 * phoenix to the NEXT source index (0..15) and shows that number BIG on screen. When you HEAR the
 * beep, the SOURCE number on screen is our waveOut->amp path -> that's the index cpview must send on
 * SHOW for CarPlay/AA audio (screen stays typhon; audio source is set independently).
 *
 * Switch = aaview's confirmed protocol (phoenix.map / memory aaview-audio-grab):
 *   PostMessage(FindWindow(NULL,"Phoenix"), 0x8096, 0x00020602, (type<<8)|source)
 *   wParam 0x00020602 = cmd0|fnc2(RELEASE_SOUND)|src6(kronos)|len2 ; type=1.
 * The phoenix window title is a resource string "Phoenix"/"PHOENIX" (WinCE FindWindow is
 * case-sensitive) so all three casings are tried.
 *
 * Standalone (NOT a kronos slot, NOT flashed): only posts to phoenix + plays a tone -> safe from the
 * Explorer, fully reversible (pick a source again / reboot). Tap = next source, double-tap = exit.
 * Log: \MD\audiotest_log.txt.  Build: clmips + link coredll.lib corelibc.lib.
 */
#include <windows.h>

#define IPC_MSG   0x8096
#define PNX_WP    0x00020602   /* fnc2 RELEASE_SOUND, src6 kronos, len2 */
#define SRC_START 3            /* aaview's "USB media" - start here, tap to explore others */
#define SRC_MAX   15

#define SND_ASYNC_     0x0001
#define SND_NODEFAULT_ 0x0002
#define SND_MEMORY_    0x0004
#define SND_LOOP_      0x0008

#define REASSERT_TIMER_ID 1
#define REASSERT_MS       2000   /* re-post the current source so phoenix doesn't drift back */

static HANDLE g_log = INVALID_HANDLE_VALUE;
static DWORD  g_t0 = 0;
static int    g_src = SRC_START;
static HFONT  g_bigFont = NULL;

typedef int (WINAPI *PLAYSOUNDW_T)(const WCHAR *, HMODULE, DWORD);
static PLAYSOUNDW_T g_playSound = NULL;
static unsigned char g_wav[18100];
static int    g_wavLen = 0;
static int    g_audioOn = 0;

static void LG(const WCHAR *fmt, ...)
{
    WCHAR b[512]; DWORD n, w; va_list ap;
    va_start(ap, fmt); wvsprintf(b, fmt, ap); va_end(ap);
    n = lstrlen(b);
    if (g_log != INVALID_HANDLE_VALUE) { WriteFile(g_log, b, n * sizeof(WCHAR), &w, NULL); FlushFileBuffers(g_log); }
}
static void openLog(void)
{
    g_log = CreateFile(L"\\MD\\audiotest_log.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (g_log == INVALID_HANDLE_VALUE)
        g_log = CreateFile(L"\\Storage Card\\audiotest_log.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

/* in-memory WAV: 22050 Hz mono 16-bit square wave, 735 Hz, ~0.4 s (same tone as cpview). */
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
    LG(L"audio: PlaySound %s, wav=%d bytes\r\n", g_playSound ? L"resolved" : L"NOT FOUND", g_wavLen);
}
static void audioStart(void)
{
    if (!g_playSound || g_audioOn) return;
    g_playSound((const WCHAR *)g_wav, NULL, SND_MEMORY_|SND_ASYNC_|SND_LOOP_|SND_NODEFAULT_);
    g_audioOn = 1;
    LG(L"[+%6ums] tone STARTED (looping)\r\n", GetTickCount()-g_t0);
}
static void audioStop(void)
{
    if (!g_playSound || !g_audioOn) return;
    g_playSound(NULL, NULL, 0);
    g_audioOn = 0;
}

static HWND findPhoenix(void)
{
    HWND p = FindWindow(NULL, L"Phoenix");
    if (!p) p = FindWindow(NULL, L"PHOENIX");
    if (!p) p = FindWindow(NULL, L"phoenix");
    return p;
}
/* post RELEASE_SOUND {source=g_src, type=1} to phoenix. logIt=0 for the silent periodic re-assert. */
static void switchSource(int logIt)
{
    HWND p = findPhoenix();
    DWORD lp = 0x0100 | ((DWORD)g_src & 0xFF);     /* {source=g_src, type=1} */
    int r = p ? PostMessage(p, IPC_MSG, (WPARAM)PNX_WP, (LPARAM)lp) : 0;
    if (logIt)
        LG(L"[+%6ums] >>> SOURCE=%d  phoenix=0x%08X posted=%d%s\r\n",
           GetTickCount()-g_t0, g_src, (DWORD)p, r, p ? L"" : L"  <- phoenix NOT found");
}

static void paint(HWND h)
{
    PAINTSTRUCT ps; HDC dc; RECT rc, r; HBRUSH b; WCHAR t[48]; HFONT of = NULL;
    dc = BeginPaint(h, &ps);
    GetClientRect(h, &rc);
    b = CreateSolidBrush(RGB(0, 40, 80)); FillRect(dc, &rc, b); DeleteObject(b);
    SetBkMode(dc, TRANSPARENT);
    /* BIG source number (fills the upper 2/3) */
    SetTextColor(dc, RGB(255, 240, 120));
    if (g_bigFont) of = (HFONT)SelectObject(dc, g_bigFont);
    wsprintf(t, L"SOURCE %d", g_src);
    r = rc; r.bottom = rc.bottom * 2 / 3;
    DrawText(dc, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (of) SelectObject(dc, of);
    /* instructions */
    SetTextColor(dc, RGB(255, 255, 255));
    r = rc; r.top = rc.bottom * 2 / 3;
    DrawText(dc, L"TAP = next source     double-tap = exit", -1, &r, DT_CENTER | DT_TOP | DT_SINGLELINE);
    SetTextColor(dc, RGB(160, 200, 255));
    r = rc; r.top = rc.bottom * 2 / 3 + 24;
    DrawText(dc, L"hear a beep?  ->  note THIS source number", -1, &r, DT_CENTER | DT_TOP | DT_SINGLELINE);
    EndPaint(h, &ps);
}

static LRESULT CALLBACK WP(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_PAINT:          paint(h); return 0;
    case WM_LBUTTONDOWN:    g_src = (g_src + 1); if (g_src > SRC_MAX) g_src = 0;
                            switchSource(1); InvalidateRect(h, NULL, TRUE); return 0;
    case WM_LBUTTONDBLCLK:  LG(L"[+%6ums] double-tap -> exit (last source=%d)\r\n", GetTickCount()-g_t0, g_src);
                            audioStop(); PostQuitMessage(0); return 0;
    case WM_TIMER:
        if (wp == REASSERT_TIMER_ID) { switchSource(0); }   /* keep the current source sticky, no log */
        return 0;
    case WM_KEYDOWN:        LG(L"[+%6ums] WM_KEYDOWN vk=0x%02X\r\n", GetTickCount()-g_t0, (DWORD)wp); return 0;
    default:               break;
    }
    return DefWindowProc(h, m, wp, lp);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPWSTR cmd, int show)
{
    WNDCLASS wc; HWND h; MSG msg; int cx, cy; SYSTEMTIME st; LOGFONT lf;
    (void)hp; (void)cmd; (void)show;

    openLog();
    g_t0 = GetTickCount();
    buildTone();
    loadAudio();
    GetLocalTime(&st);
    LG(L"audiotest %04u-%02u-%02u %02u:%02u:%02u  (source finder: tap=next, start=%d)\r\n",
       st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, SRC_START);

    memset(&lf, 0, sizeof(lf)); lf.lfHeight = 140; lf.lfWeight = FW_BOLD;   /* CE has CreateFontIndirect, not CreateFont */
    g_bigFont = CreateFontIndirect(&lf);

    memset(&wc, 0, sizeof(wc));
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WP;
    wc.hInstance = hi;
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = L"AUDIOTEST";
    RegisterClass(&wc);
    cx = GetSystemMetrics(SM_CXSCREEN); cy = GetSystemMetrics(SM_CYSCREEN);
    h = CreateWindowEx(WS_EX_TOPMOST, L"AUDIOTEST", L"AUDIOTEST", WS_POPUP | WS_VISIBLE, 0, 0, cx, cy, NULL, NULL, hi, NULL);
    ShowWindow(h, SW_SHOW); UpdateWindow(h);
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);

    switchSource(1);                /* start on SRC_START (= USB media on 5.2.07) */
    audioStart();                   /* tone loops the whole time */
    SetTimer(h, REASSERT_TIMER_ID, REASSERT_MS, NULL);

    while (GetMessage(&msg, NULL, 0, 0)) { TranslateMessage(&msg); DispatchMessage(&msg); }

    audioStop();
    if (g_bigFont) DeleteObject(g_bigFont);
    LG(L"exit\r\n");
    if (g_log != INVALID_HANDLE_VALUE) { FlushFileBuffers(g_log); CloseHandle(g_log); }
    return 0;
}
