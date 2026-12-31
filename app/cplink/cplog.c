/* cplog - ASCII log: \MD\cplink_log.txt when a USB stick is in, else \Storage Card\cplink_log.txt (cpview moves
 * that one to the stick later). */
#include <windows.h>
#include <stdio.h>
#include "cplog.h"

static LONG g_n = 0;

void cplog(const char *fmt, ...)
{
    char b[320]; int len, n; DWORD w; HANDLE f; va_list ap; const WCHAR *path;
    if (InterlockedIncrement(&g_n) > 20000) return;          /* bound the file */
    /* USB (\MD) when a stick is in; otherwise the PERSISTENT internal flash (\Storage Card), so a
     * dongle session - which occupies the one USB port - still logs; cpview offloads it to USB on the
     * next boot. (\Temp is volatile RAM on WinCE and is lost on power-off, so it is NOT used.) */
    path = (GetFileAttributes(L"\\MD") != 0xFFFFFFFF) ? L"\\MD\\cplink_log.txt" : L"\\Storage Card\\cplink_log.txt";
    n = sprintf(b, "[+%7lums] ", GetTickCount());           /* since the unit started */
    va_start(ap, fmt); len = _vsnprintf(b + n, sizeof(b) - 3 - n, fmt, ap); va_end(ap);
    len = len < 0 || len > (int)sizeof(b) - 3 - n ? sizeof(b) - 3 : len + n;
    b[len++] = '\r'; b[len++] = '\n';
    f = CreateFile(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)                                       /* the stick is not ready yet, or just went */
        f = CreateFile(L"\\Storage Card\\cplink_log.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    if (SetFilePointer(f, 0, NULL, FILE_END) > 1024 * 1024) { SetFilePointer(f, 0, NULL, FILE_BEGIN); SetEndOfFile(f); }
    WriteFile(f, b, (DWORD)len, &w, NULL);
    CloseHandle(f);
}
