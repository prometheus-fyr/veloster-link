/*
 * cpusbd - kernel stream driver "CPD1:" for the CarlinKit dongle (1314:1520, 1314:1521).
 *
 * The unit has no Microsoft USB client stack; its host stack is a third-party one (USBware), and that
 * stack has no loader for other people's drivers. So this driver registers itself with the running stack
 * the way the stack's own mass-storage driver does, and then offers the dongle's two bulk pipes as a
 * stream device. The byte-pipe contract is in app/cplink/cpusb.h.
 *
 * SAFETY. This is kernel code: a fault here takes the whole unit down until the next power cycle.
 *   - Loading it does nothing. IOCTL_CPD_VERIFY only reads memory. Only IOCTL_CPD_HOOK joins the stack.
 *   - Before anything is called, the stack's whole code section must have the checksum of the one build
 *     this was written against, and its driver list must look as expected. Otherwise: refuse.
 *   - Nothing is written to flash or to the registry, so a power cycle undoes everything.
 *   - It claims nothing but the dongle.
 */
#ifndef CPUSBD_H
#define CPUSBD_H

#define CPD_PREFIX   L"CPD"
#define CPD_INDEX    1

/* Open CPD1: with access 0 for these two; that works without a dongle. Out: cpd_status_t. */
#define CPD_CTL(n)          ((0x8000u << 16) | ((0x800u + (n)) << 2))
#define IOCTL_CPD_VERIFY    CPD_CTL(1)      /* look at the stack, touch nothing */
#define IOCTL_CPD_HOOK      CPD_CTL(2)      /* VERIFY, then join the stack (once; again = no-op) */

enum {                       /* cpd_status_t.verdict */
    CPD_UNKNOWN = 0,
    CPD_OK,                  /* the stack is the known one and is running */
    CPD_NOT_KERNEL,          /* loaded in user mode, cannot work */
    CPD_NO_STACK,            /* nothing readable where the stack should be */
    CPD_OTHER_STACK,         /* different code: see crc */
    CPD_STACK_NOT_READY,     /* right code, but not initialised */
    CPD_REGISTER_FAILED,     /* see lastError */
    CPD_NO_MEMORY
};

typedef struct {
    DWORD size;              /* sizeof(cpd_status_t) */
    DWORD verdict;
    DWORD crc;               /* checksum of the stack's code as found */
    DWORD hooked;
    DWORD attached;          /* dongle there and both pipes open */
    DWORD attaches;          /* how often it has been attached */
    DWORD probes;            /* how many interfaces the stack has shown us */
    DWORD lastId;            /* vendor << 16 | product of the last one shown */
    DWORD epIn, epOut, packet;
    DWORD bytesIn, bytesOut;
    DWORD lastError;         /* last result code of the stack that was not a success */
    DWORD lastStep;          /* where that was, see cpusbd.c STEP_* */
} cpd_status_t;

#endif
