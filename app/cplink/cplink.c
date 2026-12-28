/*
 * cplink.c - CarlinKit dongle link framing / pump / send (scaffold).
 *
 * Reads 16-byte header then payload from the dongle's bulk IN pipe, validates the magic + type-check,
 * and dispatches to the integrator callbacks. Sends OPEN / TOUCH / COMMAND / HEARTBEAT on bulk OUT.
 * Sub-header sizes marked TODO are confirmed against the live dongle.
 */
#include "cplink.h"
#include "cplog.h"

static int g_ldbg = 0;

#define CP_VIDEO_SUBHDR 20   /* TODO: width,height,flags,... before the H.264 ES (verify live) */
#define CP_AUDIO_SUBHDR 12   /* TODO: decodeType,volume,audioType before PCM (verify live) */
#define HEARTBEAT_MS    2000

static int sendMsg(cplink_t *lk, DWORD type, const void *payload, int len)
{
    cp_hdr_t h;
    h.magic = CPLINK_MAGIC;
    h.length = (DWORD)len;
    h.type = type;
    h.type_chk = ~type;
    if (cpusb_bulk_out(&lk->usb, &h, sizeof(h)) < 0) return -1;
    if (len > 0 && payload) {
        if (cpusb_bulk_out(&lk->usb, payload, len) < 0) return -1;
    }
    return 0;
}

int cplink_send_heartbeat(cplink_t *lk)
{
    lk->lastBeat = GetTickCount();
    return sendMsg(lk, CP_HEARTBEAT, NULL, 0);
}

int cplink_send_command(cplink_t *lk, DWORD value)
{
    DWORD v = value;
    return sendMsg(lk, CP_COMMAND, &v, sizeof(v));
}

int cplink_send_touch(cplink_t *lk, int action, int x, int y)
{
    DWORD p[4];
    p[0] = (DWORD)action;
    p[1] = (DWORD)x;         /* normalized 0..10000 (TODO: confirm scale) */
    p[2] = (DWORD)y;
    p[3] = 0;
    return sendMsg(lk, CP_TOUCH, p, sizeof(p));
}

/* CP_SENDFILE: nameLen(u32) + name(incl NUL) + contentLen(u32) + content. Used for /tmp/screen_dpi etc. */
int cplink_send_file(cplink_t *lk, const char *name, const void *data, int len)
{
    unsigned char buf[320]; int nl = 0, off = 0;
    while (name[nl]) nl++; nl++;                       /* include the NUL terminator */
    if (8 + nl + (len > 0 ? len : 0) > (int)sizeof(buf)) return -1;
    *(DWORD *)(buf + off) = (DWORD)nl; off += 4;
    memcpy(buf + off, name, nl); off += nl;
    *(DWORD *)(buf + off) = (DWORD)len; off += 4;
    if (len > 0 && data) { memcpy(buf + off, data, len); off += len; }
    return sendMsg(lk, CP_SENDFILE, buf, off);
}

int cplink_open(cplink_t *lk, const cplink_cb_t *cb, cp_mode_t mode, const cp_open_t *cfg,
                unsigned char *rxbuf, int rxcap)
{
    int rc;
    memset(lk, 0, sizeof(*lk));
    lk->cb = *cb;
    lk->mode = mode;
    lk->rxbuf = rxbuf;
    lk->rxcap = rxcap;
    rc = cpusb_open(&lk->usb);
    if (rc < 0) return rc;
    if (cfg) sendMsg(lk, CP_OPEN, cfg, sizeof(*cfg));
    { DWORD dpi = 160; cplink_send_file(lk, "/tmp/screen_dpi", &dpi, sizeof(dpi)); }   /* CarlinKit expects DPI after OPEN */
    cplink_send_heartbeat(lk);
    cplog("cplink: session opened (mode=%d, OPEN %dx%d + heartbeat sent)", (int)mode, cfg ? (int)cfg->width : 0, cfg ? (int)cfg->height : 0);
    return 0;
}

void cplink_close(cplink_t *lk)
{
    cpusb_close(&lk->usb);
}

static void dispatch(cplink_t *lk, DWORD type, unsigned char *p, int len)
{
    switch (type) {
    case CP_VIDEO:
        if (len > CP_VIDEO_SUBHDR && lk->cb.on_video)
            lk->cb.on_video(p + CP_VIDEO_SUBHDR, len - CP_VIDEO_SUBHDR, lk->cb.ctx);
        break;
    case CP_AUDIO:
        /* audio sub-header = decodeType(u32), volume(float), audioType(u32); map decodeType -> rate/ch.
         * len == CP_AUDIO_SUBHDR (no PCM) is an audio-control message (start/stop) - no samples. */
        if (len > CP_AUDIO_SUBHDR && lk->cb.on_audio) {
            DWORD dt = *(DWORD *)p; int rate = 44100, ch = 2;
            switch (dt) {
            case 3: rate = 8000;  ch = 1; break;
            case 4: rate = 48000; ch = 2; break;
            case 5: rate = 16000; ch = 1; break;
            case 6: rate = 24000; ch = 1; break;
            case 7: rate = 16000; ch = 2; break;
            default: rate = 44100; ch = 2; break;    /* 1,2 = 44100/2; verify the table live */
            }
            lk->cb.on_audio(p + CP_AUDIO_SUBHDR, len - CP_AUDIO_SUBHDR, rate, ch, lk->cb.ctx);
        }
        break;
    case CP_PLUGGED:
        if (lk->cb.on_plugged) lk->cb.on_plugged(1, lk->mode, lk->cb.ctx);
        break;
    case CP_UNPLUGGED:
        if (lk->cb.on_plugged) lk->cb.on_plugged(0, lk->mode, lk->cb.ctx);
        break;
    case CP_HEARTBEAT:
    case CP_BOXSETTINGS:
    case CP_PHASE:
    default:
        break;   /* TODO: box settings JSON, phase, etc. */
    }
}

int cplink_pump(cplink_t *lk)
{
    unsigned char hdrb[16];
    cp_hdr_t h;
    int got = 0, rc, plen, p;

    if (GetTickCount() - lk->lastBeat >= HEARTBEAT_MS)
        cplink_send_heartbeat(lk);

    rc = cpusb_bulk_in(&lk->usb, hdrb, sizeof(hdrb), &got);
    if (rc < 0) return rc;
    if (got < (int)sizeof(hdrb)) return 0;                 /* nothing / partial */

    memcpy(&h, hdrb, sizeof(h));
    if (g_ldbg < 60) { cplog("cplink: rx magic=0x%08X type=0x%02X len=%u chkOK=%d", (unsigned)h.magic, (unsigned)h.type, (unsigned)h.length, h.type_chk == (DWORD)~h.type); g_ldbg++; }
    if (h.magic != CPLINK_MAGIC || h.type_chk != (DWORD)~h.type)
        return 0;                                          /* TODO: byte-stream resync */

    plen = (int)h.length;
    if (plen < 0) return 0;
    if (plen > lk->rxcap) plen = lk->rxcap;                /* clamp to the reassembly buffer */

    p = 0;
    while (p < plen) {
        int g = 0;
        rc = cpusb_bulk_in(&lk->usb, lk->rxbuf + p, plen - p, &g);
        if (rc < 0) return rc;
        if (g <= 0) break;
        p += g;
    }
    dispatch(lk, h.type, lk->rxbuf, p);
    return 1;
}
