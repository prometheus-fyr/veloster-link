/*
 * cpusb - byte pipe to the CarlinKit dongle, through a small stream driver ("CPD1:").
 *
 * WHY NOT UWD1:/0x81002048 (what this file used to do): that IOCTL is NOT a generic USB request API.
 * Reading the handlers themselves shows it is USBware's iPod application interface: request 0x04
 * starts the "uw_iPod" session thread, and 0x38-0x3b (which we took for raw bulk) build iAP command
 * packets. Its status is also returned at offset 0 of the output, while the old code read offset 8 -
 * a field we had zeroed ourselves - so OPEN and every transfer always looked like rc=0. No vendor
 * bulk pipe can be reached that way, and we must not send those requests: they start an iPod session.
 *
 * WHAT IS USED INSTEAD: app/cpusbd, a small kernel driver that joins the USBware stack, claims the
 * dongle (1314:1520 / 1314:1521) and publishes the stream device below. cpusb_open()
 * loads it and lets it join the stack, unless the kill file is on the stick. Seen on the unit: it loads and knows the
 * stack; joining and talking to a dongle have only run in an emulator. Until a dongle is attached cpusb_open() returns
 * CPUSB_ERR_NODRIVER and the app stays on its standby page. Once joined, the driver stays until power-off.
 *
 * Contract of CPD1: (everything above this file relies on it):
 *   CreateFile  succeeds only while a dongle is attached.
 *   ReadFile    bulk IN. Returns 1..n bytes as soon as some are there; TRUE with 0 bytes = nothing
 *               within the driver's timeout (<= 1000 ms); FALSE = unplugged / transfer error. The driver
 *               buffers: a caller may ask for 16 bytes although the dongle sent a larger packet.
 *   WriteFile   bulk OUT, one USB transfer per call, all or nothing, timeout <= 1500 ms.
 *   Read and write may be called from two threads at once.
 */
#ifndef CPUSB_H
#define CPUSB_H
#include <windows.h>
#include "../cpusbd/cpusbd.h"

#define CPUSB_DEVICE       L"CPD1:"
#define CPUSB_KILLFILE     L"\\MD\\cpview_off.txt"      /* the same one as for cpview */

#define CPUSB_VID          0x1314    /* CarlinKit */
#define CPUSB_PID_A        0x1520
#define CPUSB_PID_B        0x1521

typedef struct {
    HANDLE dev;       /* CPD1: handle, or INVALID_HANDLE_VALUE */
} cpusb_t;

/* Load the driver if it is not loaded, then look at the host stack (hook = 0: reads memory only) or join
 * it (hook = 1). 1 = st is filled in, 0 = the driver cannot be loaded or reached. */
int  cpusb_driver(int hook, cpd_status_t *st);
const char *cpusb_verdict(DWORD v);

int  cpusb_open(cpusb_t *u);                                 /* 0 = ok, else CPUSB_ERR_* */
void cpusb_close(cpusb_t *u);
int  cpusb_bulk_out(cpusb_t *u, const void *buf, int len);   /* 0 = all sent, else CPUSB_ERR_* */
int  cpusb_bulk_in(cpusb_t *u, void *buf, int cap);          /* bytes read, 0 = timeout, else CPUSB_ERR_* */

#define CPUSB_ERR_NODRIVER (-1)      /* no CPD1: - driver not loaded or no dongle attached */
#define CPUSB_ERR_IO       (-2)
#define CPUSB_ERR_STATE    (-3)

#endif /* CPUSB_H */
