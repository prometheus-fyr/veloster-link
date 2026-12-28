/*
 * isv_install.exe - one-tap installer for the ISV hook (tiny-screen friendly).
 *
 * Run from the CE Explorer on \MD. It creates \Storage Card\ISV\ and copies, from the USB root:
 *   \MD\MatMessage.dll            -> \Storage Card\ISV\MatMessage.dll
 *   \MD\isvagent.exe (or
 *    \MD\ISVAgentKronos.exe)      -> \Storage Card\ISV\ISVAgentKronos.exe   (renamed)
 * and removes \Storage Card\ISV\nohook.txt so the hook is active. Then: Test Mode -> ISV On -> reboot.
 * Shows each result in large text; tap to exit. Log: \MD\isv_install_log.txt.
 * Build: clmips + link coredll.lib corelibc.lib.
 */
#include <windows.h>

#define ISV_DIR   L"\\Storage Card\\ISV"
#define DST_DLL   L"\\Storage Card\\ISV\\MatMessage.dll"
#define DST_AGENT L"\\Storage Card\\ISV\\ISVAgentKronos.exe"
#define DST_NOHK  L"\\Storage Card\\ISV\\nohook.txt"

static WCHAR g_msg[2048];
static HFONT g_font;

static void addln(const WCHAR *s) { lstrcat(g_msg, s); lstrcat(g_msg, L"\n"); }

static int copyOne(const WCHAR *src, const WCHAR *dst)
{
    BOOL ok;
    WCHAR b[300], e[40];
    if (GetFileAttributes(src) == 0xFFFFFFFF) {
        wsprintf(b, L"%s : NOT ON USB (skipped)", src);
        addln(b);
        return 0;
    }
    ok = CopyFile(src, dst, FALSE);
    wsprintf(b, L"%s -> OK", src);
    if (!ok) { wsprintf(e, L" -> FAIL err %u", GetLastError()); wsprintf(b, L"%s%s", src, e); }
    addln(b);
    return ok ? 1 : 0;
}

static void doInstall(void)
{
    int n = 0;
    lstrcpy(g_msg, L"ISV INSTALL\n\n");
    CreateDirectory(ISV_DIR, NULL);                       /* ok if it already exists */
    n += copyOne(L"\\MD\\MatMessage.dll", DST_DLL);
    if (GetFileAttributes(L"\\MD\\ISVAgentKronos.exe") != 0xFFFFFFFF)
        n += copyOne(L"\\MD\\ISVAgentKronos.exe", DST_AGENT);
    else
        n += copyOne(L"\\MD\\isvagent.exe", DST_AGENT);
    DeleteFile(DST_NOHK);                                 /* make sure the hook is enabled */
    addln(L"");
    if (n == 2) addln(L"DONE. Next: Test Mode -> ISV On -> reboot.");
    else        addln(L"SOME FILES MISSING - check the USB root.");
    addln(L"(tap to exit)");
}

static void writeLog(void)
{
    HANDLE f = CreateFile(L"\\MD\\isv_install_log.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, g_msg, lstrlen(g_msg) * sizeof(WCHAR), &w, NULL); CloseHandle(f); }
}

static LRESULT CALLBACK WP(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    (void)wp; (void)lp;
    if (m == WM_LBUTTONDOWN) { PostQuitMessage(0); return 0; }
    if (m == WM_TIMER) { PostQuitMessage(0); return 0; }
    if (m == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT rc; HBRUSH b; HFONT of;
        GetClientRect(h, &rc);
        b = CreateSolidBrush(RGB(0, 30, 70)); FillRect(dc, &rc, b); DeleteObject(b);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(255, 255, 255));
        of = g_font ? (HFONT)SelectObject(dc, g_font) : NULL;
        rc.left += 16; rc.top += 12; rc.right -= 16;
        DrawText(dc, g_msg, -1, &rc, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
        if (of) SelectObject(dc, of);
        EndPaint(h, &ps); return 0;
    }
    return DefWindowProc(h, m, wp, lp);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPWSTR cmd, int show)
{
    WNDCLASS wc; HWND h; MSG msg; int cx, cy; LOGFONT lf;
    (void)hp; (void)cmd; (void)show;

    doInstall();
    writeLog();

    memset(&lf, 0, sizeof(lf)); lf.lfHeight = 26; lf.lfWeight = FW_BOLD;
    g_font = CreateFontIndirect(&lf);

    memset(&wc, 0, sizeof(wc));
    wc.style = CS_HREDRAW | CS_VREDRAW; wc.lpfnWndProc = WP; wc.hInstance = hi;
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH); wc.lpszClassName = L"ISVINSTALL";
    RegisterClass(&wc);
    cx = GetSystemMetrics(SM_CXSCREEN); cy = GetSystemMetrics(SM_CYSCREEN);
    h = CreateWindowEx(WS_EX_TOPMOST, L"ISVINSTALL", L"ISVINSTALL", WS_POPUP | WS_VISIBLE, 0, 0, cx, cy, NULL, NULL, hi, NULL);
    ShowWindow(h, SW_SHOW); UpdateWindow(h); SetForegroundWindow(h);
    SetTimer(h, 1, 60000, NULL);
    while (GetMessage(&msg, NULL, 0, 0)) { TranslateMessage(&msg); DispatchMessage(&msg); }
    if (g_font) DeleteObject(g_font);
    return 0;
}
