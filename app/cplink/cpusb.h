/*
 * cpusb - user-mode USB transport to the CarlinKit dongle over USBware's UWD request API.
 *
 * No kernel driver, no USBware patch: the head unit's USBware stack exposes a user-mode USB request
 * API through the UWD stream device. We open "UWD1:" and drive the dongle's bulk pipes directly.
 *
 * Opcode map (reverse-engineered, see the project's USBware findings): one IOCTL carries a request
 * block whose type byte selects the operation:
 *   0x04 OPEN device, 0x06 close, 0x0f SET_INTERFACE, 0x38-0x3b RAW BULK/INTR transfer (no setup).
 * Request block fields: type@+0x00, buffer/URB@+0x14, endpoint@+0x18 (MSB = IN), len@+0x1c (and echo
 * @+0x20), IOCTL echo@+0x1000. Return codes: 0 OK, 7 nomem, 8 busy, 9 fail, 0xA badhandle, 0xB len,
 * 0xD not-configured.  >>> Exact field semantics to be confirmed against the live dongle. <<<
 */
#ifndef CPUSB_H
#define CPUSB_H
#include <windows.h>

#define CPUSB_DEVICE       L"UWD1:"
#define CPUSB_IOCTL        0x81002048

#define CPUSB_REQ_OPEN     0x04
#define CPUSB_REQ_CLOSE    0x06
#define CPUSB_REQ_SETIF    0x0f
#define CPUSB_REQ_BULK_OUT 0x38      /* host -> device bulk (0x38-0x3b cover dir/variants; verify live) */
#define CPUSB_REQ_BULK_IN  0x39      /* device -> host bulk */

#define CPUSB_EP_OUT       0x02      /* CarlinKit bulk OUT endpoint address */
#define CPUSB_EP_IN        0x81      /* CarlinKit bulk IN endpoint address (0x80 | 1) */

#define CPUSB_VID          0x1314    /* CarlinKit */
#define CPUSB_PID_A        0x1520
#define CPUSB_PID_B        0x1521

typedef struct {
    HANDLE dev;       /* UWD1: handle, or INVALID_HANDLE_VALUE */
    int    opened;    /* dongle reached configured state */
} cpusb_t;

/* open UWD1: and OPEN (type 0x04) the dongle; returns 0 on success, negative CPUSB_ERR_* on failure */
int  cpusb_open(cpusb_t *u);
void cpusb_close(cpusb_t *u);

/* raw bulk transfers; return bytes transferred (>=0) or a negative error. bulk_in fills *got. */
int  cpusb_bulk_out(cpusb_t *u, const void *buf, int len);
int  cpusb_bulk_in(cpusb_t *u, void *buf, int cap, int *got);

#define CPUSB_ERR_OPEN   (-1)
#define CPUSB_ERR_IOCTL  (-2)
#define CPUSB_ERR_STATE  (-3)

#endif /* CPUSB_H */
