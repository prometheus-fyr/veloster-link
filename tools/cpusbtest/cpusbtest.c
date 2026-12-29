/*
 * cpusbtest - try the dongle driver (cpusbd.dll) in steps, from a USB stick, without flashing.
 *
 * Copy cpusbtest.exe and cpusbd.dll to the root of the stick and run the exe from the file explorer.
 *   1. Load the driver and let it LOOK at the USB host stack. Nothing is changed.
 *   2. Join the stack and watch it for a few seconds. Skipped when \MD\cpview_off.txt exists. No dongle needed:
 *      talking to one is cpview's job.
 * Log: \Storage Card\cpusbtest_log.txt, copied to \MD at the end; the last line stays on the screen.
 * Afterwards switch the unit off and on: that undoes step 2, nothing is stored except the log.
 */
#include <windows.h>
#include <stdio.h>
#include "../../app/cplink/cpusb.h"

#define LOGFILE  L"\\Storage Card\\cpusbtest_log.txt"
#define COPY     L"\\MD\\cpusbtest_log.txt"
#define WATCH_S  10

static HWND g_wnd;

/* open, write, flush, close for every line: the next step may be the one that stops the unit */
static void say(const char *fmt, ...)
{
    char b[300]; WCHAR w[300]; int n, i; DWORD d; HANDLE f; va_list ap;
    va_start(ap, fmt); n = _vsnprintf(b, sizeof(b) - 3, fmt, ap); va_end(ap);
    if (n < 0) n = sizeof(b) - 3;
    for (i = 0; i < n; i++) w[i] = (WCHAR)(unsigned char)b[i];
    w[n] = 0; b[n++] = '\r'; b[n++] = '\n';
    f = CreateFile(LOGFILE, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        SetFilePointer(f, 0, NULL, FILE_END); WriteFile(f, b, (DWORD)n, &d, NULL); FlushFileBuffers(f); CloseHandle(f);
    }
    if (g_wnd) { SetWindowText(g_wnd, w); UpdateWindow(g_wnd); }
}

static int have(const WCHAR *p) { return GetFileAttributes(p) != 0xFFFFFFFF; }

static void show(const char *what, const cpd_status_t *s)
{
    say("%s: %s. crc %08X joined %u attached %u (%u times) seen %u last %04X:%04X in %02X out %02X packet %u rx %u tx %u err %u step %u",
        what, cpusb_verdict(s->verdict), (unsigned)s->crc, (unsigned)s->hooked, (unsigned)s->attached, (unsigned)s->attaches,
        (unsigned)s->probes, (unsigned)(s->lastId >> 16), (unsigned)(s->lastId & 0xFFFF), (unsigned)s->epIn, (unsigned)s->epOut,
        (unsigned)s->packet, (unsigned)s->bytesIn, (unsigned)s->bytesOut, (unsigned)s->lastError, (unsigned)s->lastStep);
}

static void run(void)
{
    cpd_status_t st; int i;
    say("---- cpusbtest ----");
    say("step 1: look at the host stack");
    if (!cpusb_driver(0, &st)) { say("the driver does not load (see cplink_log.txt)"); return; }
    show("step 1", &st);
    if (st.verdict != CPD_OK) { say("this is not the stack the driver knows. stopped, nothing changed"); return; }
    if (have(CPUSB_KILLFILE)) { say("cpview_off.txt is there: stopped after looking"); return; }
    say("step 2: join the host stack");
    if (!cpusb_driver(1, &st)) { say("no answer"); return; }
    show("step 2", &st);
    if (!st.hooked) return;
    for (i = 0; i < WATCH_S; i++) Sleep(1000);
    if (!cpusb_driver(0, &st)) { say("driver stopped answering"); return; }
    show("after a while", &st);
    say(have(L"\\MD") ? "BOTH STEPS OK. Now switch the unit off and on" : "joined, but the USB stick is gone");
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cmd, int nshow)
{
    g_wnd = CreateWindow(L"STATIC", L"cpusbtest", WS_VISIBLE | WS_POPUP | WS_BORDER, 20, 180, 760, 60, NULL, NULL, inst, NULL);
    run();
    if (have(L"\\MD")) CopyFile(LOGFILE, COPY, FALSE);
    Sleep(5000);
    return 0;
}
