/*
 * cpusb.c - UWD user-mode USB transport implementation (scaffold).
 *
 * The request block is a flat buffer; fields are written at the offsets the UWD dispatcher reads
 * (see cpusb.h). DeviceIoControl(UWD1:, CPUSB_IOCTL, req, ...) submits it. The exact field layout is
 * from static RE and must be confirmed with the live dongle; the shape here is what we test first.
 */
#include "cpusb.h"
#include "cplog.h"

static int g_dbg = 0;   /* bound the per-transfer logging */

#define REQ_SZ   0x1008
#define OFF_TYPE 0x00
#define OFF_BUF  0x14
#define OFF_EP   0x18
#define OFF_LEN  0x1c
#define OFF_LEN2 0x20
#define OFF_RET  0x08      /* dispatcher return code (candidate offset; verify) */
#define OFF_ECHO 0x1000

static void put32(unsigned char *b, int off, DWORD v) { *(DWORD *)(b + off) = v; }
static DWORD get32(const unsigned char *b, int off)   { return *(const DWORD *)(b + off); }

/* submit one request block; returns the dispatcher return code (0 = OK) or CPUSB_ERR_IOCTL. */
static int submit(cpusb_t *u, unsigned char *req)
{
    DWORD ret = 0;
    put32(req, OFF_ECHO, CPUSB_IOCTL);
    if (!DeviceIoControl(u->dev, CPUSB_IOCTL, req, REQ_SZ, req, REQ_SZ, &ret, NULL))
        return CPUSB_ERR_IOCTL;
    return (int)get32(req, OFF_RET);
}

int cpusb_open(cpusb_t *u)
{
    unsigned char req[REQ_SZ];
    int rc = -1, tries;
    BYTE ver[32]; DWORD vret = 0; BOOL vok;

    g_dbg = 0;
    u->dev = CreateFile(CPUSB_DEVICE, GENERIC_READ | GENERIC_WRITE,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (u->dev == INVALID_HANDLE_VALUE) { cplog("cpusb: open UWD1: FAILED err=%u", GetLastError()); return CPUSB_ERR_OPEN; }

    /* known-good checkpoint (the call uwdprobe confirmed on-unit): GET_VERSION proves UWD is reachable
     * from user mode. If this succeeds but OPEN below fails, the issue is isolated to the 0x81002048
     * request-block field offsets (the one static-RE unknown) - NOT device access. */
    memset(ver, 0, sizeof(ver));
    vok = DeviceIoControl(u->dev, 0x81002050, NULL, 0, ver, sizeof(ver), &vret, NULL);
    cplog("cpusb: UWD1 h=0x%08X  GET_VERSION ok=%d ret=%u ver=%c%c%c%c%c%c%c%c%c",
          (unsigned)u->dev, vok, (unsigned)vret,
          ver[0] >= 32 ? ver[0] : '.', ver[1] >= 32 ? ver[1] : '.', ver[2] >= 32 ? ver[2] : '.',
          ver[3] >= 32 ? ver[3] : '.', ver[4] >= 32 ? ver[4] : '.', ver[5] >= 32 ? ver[5] : '.',
          ver[6] >= 32 ? ver[6] : '.', ver[7] >= 32 ? ver[7] : '.', ver[8] >= 32 ? ver[8] : '.');

    for (tries = 0; tries < 10; tries++) {
        memset(req, 0, REQ_SZ);
        put32(req, OFF_TYPE, CPUSB_REQ_OPEN);
        rc = submit(u, req);
        cplog("cpusb: OPEN(ioctl 0x81002048, type 0x04) try=%d rc=%d", tries, rc);
        if (rc == 0) { u->opened = 1; cplog("cpusb: dongle OPEN ok (state configured)"); return 0; }
        if (rc != 8) break;            /* 8 = busy: wait and retry; anything else = give up */
        Sleep(200);
    }
    cplog("cpusb: OPEN failed (last rc=%d). If GET_VERSION above was ok, adjust the request-block "
          "offsets (cpusb.c OFF_TYPE/OFF_BUF/OFF_EP/OFF_LEN/OFF_RET).", rc);
    CloseHandle(u->dev);
    u->dev = INVALID_HANDLE_VALUE;
    return CPUSB_ERR_STATE;
}

void cpusb_close(cpusb_t *u)
{
    if (u->dev != INVALID_HANDLE_VALUE) {
        if (u->opened) {
            unsigned char req[REQ_SZ];
            memset(req, 0, REQ_SZ);
            put32(req, OFF_TYPE, CPUSB_REQ_CLOSE);
            submit(u, req);
        }
        CloseHandle(u->dev);
    }
    u->dev = INVALID_HANDLE_VALUE;
    u->opened = 0;
}

int cpusb_bulk_out(cpusb_t *u, const void *buf, int len)
{
    unsigned char req[REQ_SZ];
    int rc;
    if (u->dev == INVALID_HANDLE_VALUE || !u->opened) return CPUSB_ERR_STATE;
    memset(req, 0, REQ_SZ);
    put32(req, OFF_TYPE, CPUSB_REQ_BULK_OUT);
    put32(req, OFF_BUF,  (DWORD)buf);
    put32(req, OFF_EP,   CPUSB_EP_OUT);
    put32(req, OFF_LEN,  (DWORD)len);
    put32(req, OFF_LEN2, (DWORD)len);
    rc = submit(u, req);
    if (g_dbg < 60) { cplog("cpusb: BULK_OUT ep=0x%02X len=%d rc=%d", CPUSB_EP_OUT, len, rc); g_dbg++; }
    if (rc != 0) return CPUSB_ERR_IOCTL;
    return len;                         /* TODO: read actual transferred count from the block (verify offset) */
}

int cpusb_bulk_in(cpusb_t *u, void *buf, int cap, int *got)
{
    unsigned char req[REQ_SZ];
    int rc;
    if (got) *got = 0;
    if (u->dev == INVALID_HANDLE_VALUE || !u->opened) return CPUSB_ERR_STATE;
    memset(req, 0, REQ_SZ);
    put32(req, OFF_TYPE, CPUSB_REQ_BULK_IN);
    put32(req, OFF_BUF,  (DWORD)buf);
    put32(req, OFF_EP,   CPUSB_EP_IN);
    put32(req, OFF_LEN,  (DWORD)cap);
    put32(req, OFF_LEN2, (DWORD)cap);
    rc = submit(u, req);
    if (rc == 0 && got) *got = (int)get32(req, OFF_LEN2);   /* transferred length echoed back (verify offset) */
    if (g_dbg < 60) { cplog("cpusb: BULK_IN ep=0x%02X cap=%d rc=%d got=%d", CPUSB_EP_IN, cap, rc, got ? *got : -1); g_dbg++; }
    if (rc != 0) return CPUSB_ERR_IOCTL;
    return 0;
}
