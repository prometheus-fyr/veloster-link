/*
 * cplink.c - CarlinKit dongle link: framing, greeting, heartbeat, dispatch, sends.
 *
 * Threads: the link thread calls cplink_open/pump/close. A heartbeat thread runs while the link is
 * open, because the pump blocks in USB reads and the dongle resets itself when heartbeats stop.
 * The UI thread sends touches and commands. Every message goes out as ONE transfer under txLock.
 */
#include "cplink.h"
#include "cplog.h"
#include <stdio.h>
#include <string.h>

#define CP_VIDEO_SUBHDR 20            /* width, height, flags, length, unknown - then H.264 */
#define CP_AUDIO_SUBHDR 12            /* format(u32), volume(float), stream(u32) - then PCM */
#define MAX_PAYLOAD     (1u << 20)    /* a longer length means the header is garbage */
#define TX_MAX          1536          /* the longest is a piece of microphone sound */

#define BEAT_MS         2000
#define CONNECT_MS      1000          /* after the greeting: connect to the known phone */
#define PAIR_MS         15000         /* still no phone: open for pairing */
#define KEYFRAME_MS     5000          /* bounds how long a damaged picture can stay */
#define PAYLOAD_IDLE    5             /* empty reads in a row inside a message before giving up */

static int g_ldbg = 0;

/* bytes, not DWORD casts: MIPS faults on unaligned words */
static int put32(unsigned char *p, DWORD v)
{ p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24); return 4; }
static DWORD get32(const unsigned char *p)
{ return (DWORD)p[0] | ((DWORD)p[1] << 8) | ((DWORD)p[2] << 16) | ((DWORD)p[3] << 24); }

/* ---- sending ---- */
static int sendMsg(cplink_t *lk, DWORD type, const void *payload, int len)
{
    unsigned char b[16 + TX_MAX]; int rc = -1;
    if (len < 0 || len > TX_MAX) return -1;
    put32(b, CPLINK_MAGIC); put32(b + 4, (DWORD)len); put32(b + 8, type); put32(b + 12, ~type);
    if (len) memcpy(b + 16, payload, len);
    EnterCriticalSection(&lk->txLock);
    if (lk->open) rc = cpusb_bulk_out(&lk->usb, b, 16 + len);
    LeaveCriticalSection(&lk->txLock);
    return rc < 0 ? -1 : 0;
}

int cplink_send_heartbeat(cplink_t *lk) { return sendMsg(lk, CP_HEARTBEAT, NULL, 0); }

int cplink_send_command(cplink_t *lk, DWORD value)
{
    unsigned char p[4];
    put32(p, value);
    return sendMsg(lk, CP_COMMAND, p, sizeof(p));
}

/* sends again if the other thread changed it meanwhile, so the dongle always ends up with the last value */
static void sendNight(cplink_t *lk)
{
    LONG n;
    do { n = lk->night; cplink_send_command(lk, n ? CPCMD_NIGHT_ON : CPCMD_NIGHT_OFF); } while (n != lk->night);
}

/* Outside a session it is only stored: greet() and PLUGGED send it. Stored before plugged is read, while PLUGGED sets
 * plugged before it reads this, so a change in between cannot get lost. */
void cplink_set_night(cplink_t *lk, int on)
{
    InterlockedExchange((LPLONG)&lk->night, on ? 1 : 0);
    if (lk->plugged) sendNight(lk);
}

/* format, volume (float 0), stream 3 = microphone, then the samples */
int cplink_send_mic(cplink_t *lk, const void *pcm, int len, int rate)
{
    unsigned char b[TX_MAX];
    if (!lk->plugged || len <= 0 || CP_AUDIO_SUBHDR + len > TX_MAX) return -1;
    put32(b, rate == 8000 ? 3 : 5); put32(b + 4, 0); put32(b + 8, 3);
    memcpy(b + CP_AUDIO_SUBHDR, pcm, len);
    return sendMsg(lk, CP_AUDIO, b, CP_AUDIO_SUBHDR + len);
}

/* Android Auto gets none: the dongle is known to spoil the time stamps there */
int cplink_send_gnss(cplink_t *lk, const char *nmea, int len)
{
    unsigned char b[TX_MAX];
    if (!lk->plugged || lk->mode != CP_MODE_CARPLAY || len < 0 || 4 + len > 1024) return -1;
    if (!len) return InterlockedExchange((LPLONG)&lk->gnss, 0) ? cplink_send_command(lk, CPCMD_GNSS_STOP) : 0;
    if (!InterlockedExchange((LPLONG)&lk->gnss, 1)) cplink_send_command(lk, CPCMD_GNSS_START);
    put32(b, (DWORD)len); memcpy(b + 4, nmea, len);
    return sendMsg(lk, CP_GNSS, b, 4 + len);
}

static DWORD clamp10k(int v) { return (DWORD)(v < 0 ? 0 : v > 10000 ? 10000 : v); }

int cplink_send_touch(cplink_t *lk, int action, int x, int y)
{
    unsigned char p[16];
    put32(p, (DWORD)action); put32(p + 4, clamp10k(x)); put32(p + 8, clamp10k(y)); put32(p + 12, 0);
    return sendMsg(lk, CP_TOUCH, p, sizeof(p));
}

/* nameLen(u32) + name(incl NUL) + contentLen(u32) + content */
int cplink_send_file(cplink_t *lk, const char *name, const void *data, int len)
{
    unsigned char b[TX_MAX]; int nl = (int)strlen(name) + 1, off = 0;
    if (len < 0 || 8 + nl + len > (int)sizeof(b)) return -1;
    off += put32(b, (DWORD)nl);
    memcpy(b + off, name, nl); off += nl;
    off += put32(b + off, (DWORD)len);
    if (len) memcpy(b + off, data, len);
    return sendMsg(lk, CP_SENDFILE, b, off + len);
}

static int sendFileNum(cplink_t *lk, const char *name, DWORD v)
{
    unsigned char p[4];
    put32(p, v);
    return cplink_send_file(lk, name, p, 4);
}

static DWORD unixTime(void)
{
    SYSTEMTIME st; FILETIME ft; unsigned __int64 t;
    GetSystemTime(&st);
    if (!SystemTimeToFileTime(&st, &ft)) return 0;
    t = ((unsigned __int64)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    t /= 10000000;
    return (DWORD)(t - (((unsigned __int64)2 << 32) | 0xB6109100));      /* 11644473600 s: 1601 -> 1970 */
}

/* The greeting, in the order the dongle expects (DPI before OPEN), about 20 ms apart. Until it is
 * complete the dongle restarts itself every ~13 s. */
static int greet(cplink_t *lk, const cp_open_t *c)
{
    unsigned char p[28]; char js[220]; int n = 0, i, rc = 0;
    static const DWORD cmds[] = { CPCMD_WIFI_ON, CPCMD_WIFI_5G, CPCMD_MIC, CPCMD_AUDIO_OFF };
    /* AUDIO_OFF (23): the dongle must not play over its own radio; sound comes to us over USB */

    rc |= sendFileNum(lk, "/tmp/screen_dpi", 160); Sleep(20);
    n += put32(p + n, c->width);  n += put32(p + n, c->height);    n += put32(p + n, c->fps);
    n += put32(p + n, c->format); n += put32(p + n, c->packetMax); n += put32(p + n, c->iBoxVersion);
    n += put32(p + n, c->phoneWorkMode);
    rc |= sendMsg(lk, CP_OPEN, p, n); Sleep(20);
    rc |= sendFileNum(lk, "/tmp/night_mode", (DWORD)lk->night); Sleep(20);
    rc |= sendFileNum(lk, "/tmp/hand_drive_mode", 0); Sleep(20);
    rc |= sendFileNum(lk, "/tmp/charge_mode", 1); Sleep(20);
    rc |= cplink_send_file(lk, "/etc/box_name", "Veloster", 8); Sleep(20);
    sprintf(js, "{\"mediaDelay\":300,\"syncTime\":%lu,\"androidAutoSizeW\":%lu,\"androidAutoSizeH\":%lu,"
            "\"gps\":1,\"GNSSCapability\":3}",         /* the car's position: allowed, as GPGGA + GPRMC */
            (unsigned long)unixTime(), (unsigned long)c->width, (unsigned long)c->height);
    rc |= sendMsg(lk, CP_BOXSETTINGS, js, (int)strlen(js)); Sleep(20);
    for (i = 0; i < (int)(sizeof(cmds) / sizeof(cmds[0])); i++) { rc |= cplink_send_command(lk, cmds[i]); Sleep(20); }
    return rc ? -1 : 0;
}

/* ---- heartbeat and the timed commands ---- */
static DWORD WINAPI beatMain(LPVOID arg)
{
    cplink_t *lk = (cplink_t *)arg;
    DWORD t0 = GetTickCount(), beat = t0 - BEAT_MS, key = t0;
    int connected = 0, paired = 0;
    while (WaitForSingleObject(lk->beatStop, 100) == WAIT_TIMEOUT) {
        DWORD now = GetTickCount();
        if (now - beat >= BEAT_MS) { beat = now; cplink_send_heartbeat(lk); }
        if (lk->plugged) {
            connected = paired = 1;
            if (now - key >= KEYFRAME_MS) { key = now; cplink_send_command(lk, CPCMD_KEYFRAME); }
        } else {
            if (!connected && now - t0 >= CONNECT_MS) { connected = 1; cplink_send_command(lk, CPCMD_CONNECT); }
            if (!paired && now - t0 >= PAIR_MS) { paired = 1; cplog("cplink: no phone yet, opening for pairing"); cplink_send_command(lk, CPCMD_PAIR); }
        }
    }
    return 0;
}

/* ---- open / close ---- */
void cplink_init(cplink_t *lk)
{
    memset(lk, 0, sizeof(*lk));
    lk->usb.dev = INVALID_HANDLE_VALUE;
    InitializeCriticalSection(&lk->txLock);
}

int cplink_open(cplink_t *lk, const cplink_cb_t *cb, cp_mode_t mode, const cp_open_t *cfg,
                unsigned char *rxbuf, int rxcap)
{
    int rc;
    lk->cb = *cb; lk->mode = mode; lk->rxbuf = rxbuf; lk->rxcap = rxcap;
    lk->hdrGot = 0; lk->skipped = 0; lk->plugged = 0;
    rc = cpusb_open(&lk->usb);
    if (rc < 0) return rc;
    InterlockedExchange((LPLONG)&lk->open, 1);
    /* heartbeats first: the greeting alone takes a quarter of a second */
    lk->beatStop = CreateEvent(NULL, TRUE, FALSE, NULL);
    lk->beatThread = lk->beatStop ? CreateThread(NULL, 0, beatMain, lk, 0, NULL) : NULL;
    if (!lk->beatThread || greet(lk, cfg) < 0) {
        cplog("cplink: greeting failed");
        cplink_close(lk);
        return -1;
    }
    cplog("cplink: greeting sent (%ux%u@%u)", (unsigned)cfg->width, (unsigned)cfg->height, (unsigned)cfg->fps);
    return 0;
}

/* link thread only */
static void setMic(cplink_t *lk)
{
    int rate = lk->micSiri ? 16000 : !lk->micCall ? 0 : lk->micFormat == 3 ? 8000 : 16000;
    if (rate == lk->micRate) return;
    lk->micRate = rate;
    cplog("cplink: microphone %d Hz", rate);
    if (lk->cb.on_mic) lk->cb.on_mic(rate, lk->cb.ctx);
}

static void setPlugged(cplink_t *lk, int on)
{
    LONG was;
    if (!on || !lk->plugged) InterlockedExchange((LPLONG)&lk->gnss, 0);
    was = InterlockedExchange((LPLONG)&lk->plugged, on);
    if (was != on || !on) { lk->micSiri = lk->micCall = 0; lk->micFormat = 5; setMic(lk); }     /* nobody listens yet, or any more */
    if (was != on && lk->cb.on_plugged) lk->cb.on_plugged(on, lk->mode, lk->cb.ctx);
}

void cplink_close(cplink_t *lk)
{
    if (lk->beatThread) {
        SetEvent(lk->beatStop);
        WaitForSingleObject(lk->beatThread, INFINITE);     /* bounded by the driver's write timeout */
        CloseHandle(lk->beatThread); lk->beatThread = NULL;
    }
    if (lk->beatStop) { CloseHandle(lk->beatStop); lk->beatStop = NULL; }
    EnterCriticalSection(&lk->txLock);
    InterlockedExchange((LPLONG)&lk->open, 0);
    cpusb_close(&lk->usb);
    LeaveCriticalSection(&lk->txLock);
    setPlugged(lk, 0);          /* a dead cable must release the keys and the audio, like UNPLUGGED */
}

/* ---- receiving ---- */
/* 10/11 music, 6/7 directions, 8/9 Siri, 4/5 call: on/off; 3 = how the phone wants the microphone. A call that Siri
 * starts begins before Siri ends, so the two are kept apart. */
static void announcement(cplink_t *lk, int what, DWORD format)
{
    cplog("cplink: audio announcement %d (format %u)", what, (unsigned)format);
    if (!lk->plugged) return;
    switch (what) {
    case 3: if (format == 3 || format == 5) lk->micFormat = (int)format; break;
    case 4: lk->micCall = 1; break;
    case 5: lk->micCall = 0; lk->micFormat = 5; break;
    case 8: lk->micSiri = 1; break;
    case 9: lk->micSiri = 0; break;
    default: return;
    }
    setMic(lk);
}

static void audio(cplink_t *lk, unsigned char *p, int len)
{
    /* rate and channels by format number */
    static const struct { int rate, ch; } fmt[8] = {
        { 0, 0 }, { 44100, 2 }, { 44100, 2 }, { 8000, 1 }, { 48000, 2 }, { 16000, 1 }, { 24000, 1 }, { 16000, 2 } };
    DWORD f; int n = len - CP_AUDIO_SUBHDR;
    if (n <= 0) return;
    if (n == 1) { announcement(lk, p[CP_AUDIO_SUBHDR], get32(p)); return; }
    if (n == 4) return;                                                                   /* volume ramp, no samples */
    f = get32(p);
    if (f < 1 || f > 7) { cplog("cplink: unknown audio format %u", (unsigned)f); return; }
    if (lk->cb.on_audio) lk->cb.on_audio(p + CP_AUDIO_SUBHDR, n, fmt[f].rate, fmt[f].ch, lk->cb.ctx);
}

static void dispatch(cplink_t *lk, DWORD type, unsigned char *p, int len)
{
    switch (type) {
    case CP_VIDEO:
        if (len > CP_VIDEO_SUBHDR && lk->cb.on_video)
            lk->cb.on_video(p + CP_VIDEO_SUBHDR, len - CP_VIDEO_SUBHDR, lk->cb.ctx);
        break;
    case CP_AUDIO:
        audio(lk, p, len);
        break;
    case CP_PLUGGED: {
        DWORD phone = len >= 4 ? get32(p) : 0;             /* 3 = CarPlay, 5 = Android Auto */
        lk->mode = phone == 5 ? CP_MODE_ANDROIDAUTO : CP_MODE_CARPLAY;
        cplog("cplink: PLUGGED phone type %u", (unsigned)phone);
        setPlugged(lk, 1);
        sendNight(lk);
        cplink_send_command(lk, CPCMD_KEYFRAME);
        break; }
    case CP_UNPLUGGED:
        cplog("cplink: UNPLUGGED");
        setPlugged(lk, 0);
        break;
    case CP_PHASE:                                          /* 7 = connecting, 8 = running, 0 = over: the dongle has ended it */
        if (len < 4) break;
        cplog("cplink: phase %u", (unsigned)get32(p));
        if (get32(p) == 0) setPlugged(lk, 0);
        break;
    case CP_COMMAND: {
        DWORD cmd = len >= 4 ? get32(p) : 0;
        cplog("cplink: dongle command %u", (unsigned)cmd);
        if ((cmd == CPCMD_HOST_UI || cmd == CPCMD_HIDE) && lk->plugged && lk->cb.on_host_ui) lk->cb.on_host_ui(lk->cb.ctx);
        break; }
    default:
        break;                                              /* names, versions, now playing */
    }
}

static int goodHeader(const unsigned char *h)
{
    return get32(h) == CPLINK_MAGIC && get32(h + 12) == ~get32(h + 8) && get32(h + 4) <= MAX_PAYLOAD;
}

/* read exactly n payload bytes. 1 = done, <0 = dead or stuck in the middle of a message */
static int readPayload(cplink_t *lk, unsigned char *to, int n)
{
    int got = 0, idle = 0;
    while (got < n) {
        int r = cpusb_bulk_in(&lk->usb, to + got, n - got);
        if (r < 0) return r;
        if (r == 0) { if (++idle >= PAYLOAD_IDLE) { cplog("cplink: message broke off at %d of %d", got, n); return -1; } continue; }
        idle = 0; got += r;
    }
    return 1;
}

int cplink_pump(cplink_t *lk)
{
    DWORD type; int len, r;

    while (lk->hdrGot < 16) {
        r = cpusb_bulk_in(&lk->usb, lk->hdr + lk->hdrGot, 16 - lk->hdrGot);
        if (r < 0) return r;
        if (r == 0) return 0;                               /* what we have so far is kept */
        lk->hdrGot += r;
    }
    if (!goodHeader(lk->hdr)) {                             /* out of step: slide on byte by byte */
        if (lk->skipped++ == 0) cplog("cplink: bad header %08X %08X %08X %08X, looking for the next one", (unsigned)get32(lk->hdr), (unsigned)get32(lk->hdr + 4),
                                         (unsigned)get32(lk->hdr + 8), (unsigned)get32(lk->hdr + 12));
        memmove(lk->hdr, lk->hdr + 1, 15);
        lk->hdrGot = 15;
        return 1;
    }
    if (lk->skipped) {
        cplog("cplink: back in step after %d bytes", lk->skipped);
        lk->skipped = 0;
        if (lk->plugged) cplink_send_command(lk, CPCMD_KEYFRAME);
    }
    len = (int)get32(lk->hdr + 4); type = get32(lk->hdr + 8);
    lk->hdrGot = 0;
    if (g_ldbg < 60) { g_ldbg++; cplog("cplink: rx type=0x%02X len=%d", (unsigned)type, len); }

    if (len > lk->rxcap) {                                  /* must be read anyway, or we lose our place */
        int left = len;
        cplog("cplink: type 0x%02X is %d bytes, too big, dropped", (unsigned)type, len);
        while (left > 0) {
            int n = left < lk->rxcap ? left : lk->rxcap;
            r = readPayload(lk, lk->rxbuf, n);
            if (r < 0) return r;
            left -= n;
        }
        if (type == CP_VIDEO) cplink_send_command(lk, CPCMD_KEYFRAME);
        return 1;
    }
    if (len > 0) { r = readPayload(lk, lk->rxbuf, len); if (r < 0) return r; }
    dispatch(lk, type, lk->rxbuf, len);
    return 1;
}
