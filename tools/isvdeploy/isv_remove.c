/*
 * isv_remove.exe - one-tap uninstaller for the ISV hook (tiny-screen friendly).
 *
 * Run from the CE Explorer. It deletes the deployed ISV files:
 *   \Storage Card\ISV\MatMessage.dll
 *   \Storage Card\ISV\ISVAgentKronos.exe
 *   \Storage Card\ISV\ISVAgent.exe       (vulcan's name, if present)
 * then tries to remove the \Storage Card\ISV folder (only if now empty). After this, set Test Mode
 * -> ISV Off and reboot to fully revert. Shows each result in large text; tap to exit.
 * Log: \MD\isv_remove_log.txt.  Build: clmips + link coredll.lib corelibc.lib.
 *
 * (Quick disable without deleting: an isv_install leaves no nohook.txt; to disable the hook but keep
 *  the files, just create \Storage Card\ISV\nohook.txt - but this tool removes the files outright.)
 */
#include <windows.h>

#define ISV_DIR L"\\Storage Card\\ISV"

static WCHAR g_msg[2048];
static HFONT g_font;

static void addln(const WCHAR *s) { lstrcat(g_msg, s); lstrcat(g_msg, L"\n"); }

static void delOne(const WCHAR *path)
{
    WCHAR b[300];
    if (GetFileAttributes(path) == 0xFFFFFFFF) { wsprintf(b, L"%s : (not present)", path); addln(b); return; }
    if (DeleteFile(path)) wsprintf(b, L"%s -> DELETED", path);
    else                  wsprintf(b, L"%s -> FAIL err %u", path, GetLastError());
    addln(b);
}

static void doRemove(void)
{
    lstrcpy(g_msg, L"ISV REMOVE\n\n");
    delOne(L"\\Storage Card\\ISV\\MatMessage.dll");
    delOne(L"\\Storage Card\\ISV\\ISVAgentKronos.exe");
    delOne(L"\\Storage Card\\ISV\\ISVAgent.exe");
    addln(L"");
    if (RemoveDirectory(ISV_DIR)) addln(L"ISV folder removed.");
    else                          addln(L"ISV folder kept (not empty or in use).");
    addln(L"Next: Test Mode -> ISV Off -> reboot.");
    addln(L"(tap to exit)");
}

static void writeLog(void)
{
    HANDLE f = CreateFile(L"\\MD\\isv_remove_log.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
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
        b = CreateSolidBrush(RGB(70, 20, 20)); FillRect(dc, &rc, b); DeleteObject(b);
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

    doRemove();
    writeLog();

    memset(&lf, 0, sizeof(lf)); lf.lfHeight = 26; lf.lfWeight = FW_BOLD;
    g_font = CreateFontIndirect(&lf);

    memset(&wc, 0, sizeof(wc));
    wc.style = CS_HREDRAW | CS_VREDRAW; wc.lpfnWndProc = WP; wc.hInstance = hi;
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH); wc.lpszClassName = L"ISVREMOVE";
    RegisterClass(&wc);
    cx = GetSystemMetrics(SM_CXSCREEN); cy = GetSystemMetrics(SM_CYSCREEN);
    h = CreateWindowEx(WS_EX_TOPMOST, L"ISVREMOVE", L"ISVREMOVE", WS_POPUP | WS_VISIBLE, 0, 0, cx, cy, NULL, NULL, hi, NULL);
    ShowWindow(h, SW_SHOW); UpdateWindow(h); SetForegroundWindow(h);
    SetTimer(h, 1, 60000, NULL);
    while (GetMessage(&msg, NULL, 0, 0)) { TranslateMessage(&msg); DispatchMessage(&msg); }
    if (g_font) DeleteObject(g_font);
    return 0;
}
