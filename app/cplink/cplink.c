/*
 * cplink.c - CarlinKit dongle link: framing, greeting, heartbeat, dispatch, sends.
 *
 * Threads: the link thread calls cplink_open/pump/close. A heartbeat thread runs while the link is
 * open, because the pump blocks in USB reads and the dongle resets itself when heartbeats stop.
 * The UI thread sends touches and commands. Every message goes out as ONE transfer under txLock.
 */
#include "cplink.h"
#include "cplog.h"
#include "cpcap.h"
#include <stdio.h>
#include <string.h>

#define CP_VIDEO_SUBHDR 20            /* width, height, flags, length, unknown - then H.264 */
#define CP_AUDIO_SUBHDR 12            /* format(u32), volume(float), stream(u32) - then PCM */
#define MAX_PAYLOAD     (1u << 20)    /* a longer length means the header is garbage */
#define KEEP            4096          /* of any other message; album art is long */
#define TX_MAX          1536          /* the longest is a piece of microphone sound */

#define BEAT_MS         2000
#define GAP_MS          5             /* between the messages of the greeting */
#define CONNECT_MS      500           /* after the greeting: connect to the known phone */
#define AGAIN_MS        1000          /* not found: look again. The phone may still be waking up, or on its way to the car */
#define UNHEARD_MS      8000          /* the dongle has not said anything about it: ask again */
#define LATER_MS        15000         /* the same after LONG_MS without a phone */
#define LONG_MS         180000
#define PAIR_MS         3000          /* it knows no phone: open for pairing */
#define PAIR_HOLD_MS    120000        /* opened by the user: that long */
#define WIRED_STEP_MS   4000          /* the wireless connection is broken off: a cable that is in shows by then, else the dongle starts again */
#define WIRED_MS        60000         /* no cable by then: wireless again */
#define BUSY_MS         120000        /* a first pairing waits for answers on the phone; longer than this it is stuck */
/* A key picture now and then bounds how long a damaged area can stay. It takes several times as long to decode as others, so it
 * is asked for while nothing moves, where the delay is not seen; if something always moves, much later all the same. */
#define KEYFRAME_MS     30000
#define STILL_MS        700
#define KEYFRAME_MAX    120000
#define STAT_MS         10000         /* processor and memory, for the log */
#define PAYLOAD_IDLE    5             /* empty reads in a row inside a message before giving up */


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
    if (lk->open) {
        rc = cpusb_bulk_out(&lk->usb, b, 16 + len);
        /* what the microphone hears and where the car is stay out of the capture */
        cpcap_add(rc < 0 ? CAP_TXFAIL : CAP_TX, type, payload, len, type == CP_AUDIO || type == CP_GNSS ? 0 : len);
    }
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

static void setStatus(cplink_t *lk, LONG s)
{
    if (lk->status != s) lk->statusAt = GetTickCount();
    InterlockedExchange((LPLONG)&lk->status, s);
    if (lk->cb.on_status) lk->cb.on_status(lk->cb.ctx);
}

int cplink_connect(cplink_t *lk, int pair)
{
    if (!lk->open || lk->plugged) return -1;
    setStatus(lk, pair ? CP_ST_OPEN : CP_ST_SEARCHING);
    return cplink_send_command(lk, pair ? CPCMD_PAIR : CPCMD_CONNECT);
}

/* sends again if the other thread changed it meanwhile, so the dongle always ends up with the last value */
static void sendNight(cplink_t *lk)
{
    LONG n;
    do { n = lk->night; cplink_send_command(lk, n ? CPCMD_NIGHT_ON : CPCMD_NIGHT_OFF); } while (n != lk->night);
}

/* Outside a session it is only stored: greet() and setRunning() send it. Stored before running is read, while setRunning() sets
 * running before it reads this, so a change in between cannot get lost. */
void cplink_set_night(cplink_t *lk, int on)
{
    InterlockedExchange((LPLONG)&lk->night, on ? 1 : 0);
    if (lk->running) sendNight(lk);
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
    if (!lk->running || lk->mode != CP_MODE_CARPLAY || len < 0 || 4 + len > 1024) return -1;
    if (!len) return InterlockedExchange((LPLONG)&lk->gnss, 0) ? cplink_send_command(lk, CPCMD_GNSS_STOP) : 0;
    if (!InterlockedExchange((LPLONG)&lk->gnss, 1)) cplink_send_command(lk, CPCMD_GNSS_START);
    put32(b, (DWORD)len); memcpy(b + 4, nmea, len);
    return sendMsg(lk, CP_GNSS, b, 4 + len);
}

static DWORD clamp10k(int v) { return (DWORD)(v < 0 ? 0 : v > 10000 ? 10000 : v); }

int cplink_send_touch(cplink_t *lk, int action, int x, int y)
{
    unsigned char p[16]; DWORD now = GetTickCount();
    if (action == CP_TOUCH_DOWN && lk->running && now - lk->videoAt > 300) InterlockedExchange((LPLONG)&lk->touchAt, (LONG)(now | 1));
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

/* v25 and v26 tried other Wi-Fi channels when wireless failed, which did not help, and left the dongle on one of them. Back to the usual
 * one, once: it counts only after the dongle has started again. Heartbeat thread */
#define CHANNEL   36
#define PLAN_FILE L"\\Storage Card\\cpwifi.dat"

static void channelBack(cplink_t *lk)
{
    char js[40];
    lk->otherChannel = 0;
    cplog("cplink: the dongle starts again, back on channel %d", CHANNEL);
    DeleteFile(PLAN_FILE);
    sprintf(js, "{\"WiFiChannel\":%d}", CHANNEL);
    sendMsg(lk, CP_BOXSETTINGS, js, (int)strlen(js)); Sleep(100);
    cplink_send_command(lk, CPCMD_WIFI_5G); Sleep(1000);                   /* it stores them on its flash */
    lk->rebootAt = GetTickCount() | 1;
    sendMsg(lk, CP_REBOOT, NULL, 0);
    if (lk->cb.on_status) lk->cb.on_status(lk->cb.ctx);
}

/* Android Auto phones are only accepted while this is 1, and the dongle sets it back whenever a phone goes. iPhones do not care */
static int android(cplink_t *lk) { return sendFileNum(lk, "/etc/android_work_mode", 1); }

/* The greeting, in the order the dongle expects (DPI before OPEN), a few ms apart. Until it is
 * complete the dongle restarts itself every ~13 s. */
static int greet(cplink_t *lk, const cp_open_t *c)
{
    unsigned char p[28]; char js[290]; int n = 0, i, rc = 0;
    static const DWORD cmds[] = { CPCMD_WIFI_ON, CPCMD_WIFI_5G, CPCMD_MIC, CPCMD_AUDIO_OFF };
    /* AUDIO_OFF (23): the dongle must not play over its own radio; sound comes to us over USB */

    rc |= sendFileNum(lk, "/tmp/screen_dpi", 160); Sleep(GAP_MS);
    rc |= android(lk); Sleep(GAP_MS);                       /* it is read while OPEN is handled */
    n += put32(p + n, c->width);  n += put32(p + n, c->height);    n += put32(p + n, c->fps);
    n += put32(p + n, c->format); n += put32(p + n, c->packetMax); n += put32(p + n, c->iBoxVersion);
    n += put32(p + n, c->phoneWorkMode);
    rc |= sendMsg(lk, CP_OPEN, p, n); Sleep(GAP_MS);
    rc |= sendFileNum(lk, "/tmp/night_mode", (DWORD)lk->night); Sleep(GAP_MS);
    rc |= sendFileNum(lk, "/tmp/hand_drive_mode", 0); Sleep(GAP_MS);
    rc |= sendFileNum(lk, "/tmp/charge_mode", 1); Sleep(GAP_MS);
    rc |= cplink_send_file(lk, "/etc/box_name", "Veloster", 8); Sleep(GAP_MS);
    sprintf(js, "{\"mediaDelay\":300,\"syncTime\":%lu,\"androidAutoSizeW\":%lu,\"androidAutoSizeH\":%lu,"
            "\"gps\":%d,\"GNSSCapability\":%d,\"WiFiChannel\":%d,\"autoConn\":%s,\"androidWorkMode\":1}",      /* the dongle keeps them, so 0 has to be sent too */
            (unsigned long)unixTime(), (unsigned long)c->width, (unsigned long)c->height,
            CPLINK_POSITION ? 1 : 0, CPLINK_POSITION ? 3 : 0, CHANNEL, lk->wiredAt ? "false" : "true");
    rc |= sendMsg(lk, CP_BOXSETTINGS, js, (int)strlen(js)); Sleep(GAP_MS);
    for (i = 0; i < (int)(sizeof(cmds) / sizeof(cmds[0])); i++) { rc |= cplink_send_command(lk, cmds[i]); Sleep(GAP_MS); }
    return rc ? -1 : 0;
}

/* ---- the cable instead of Wi-Fi ----
 * While the dongle waits for a phone to come over to its Wi-Fi (up to 30 s) it does not see one on the cable, and a phone that was plugged
 * in meanwhile only shows when it is plugged in again, or when the dongle starts. So: break off, give it a moment, then start it again
 * without looking for phones by itself. */
static void autoConnect(cplink_t *lk, int on)
{
    const char *js = on ? "{\"autoConn\":true}" : "{\"autoConn\":false}";
    sendMsg(lk, CP_BOXSETTINGS, js, (int)strlen(js));
}

void cplink_wired(cplink_t *lk, int on)
{
    cplog("cplink: %s", on ? "the cable is wanted" : "wireless again");
    lk->wiredStep = 0; lk->pairAt = 0;
    lk->wiredAt = on ? GetTickCount() | 1 : 0;
    if (!on) { autoConnect(lk, 1); cplink_connect(lk, 0); }
    if (lk->cb.on_status) lk->cb.on_status(lk->cb.ctx);
}

/* heartbeat thread, while the cable is wanted and no picture has started */
static void wired(cplink_t *lk, DWORD now)
{
    DWORD t = now - lk->wiredAt;
    if (t >= WIRED_MS) { cplink_wired(lk, 0); return; }
    if (lk->wiredStep == 0) { lk->wiredStep = 1; sendMsg(lk, CP_DISCONNECT, NULL, 0); }
    else if (lk->wiredStep == 1 && t >= WIRED_STEP_MS) {
        lk->wiredStep = 2;
        cplog("cplink: no phone on the cable yet, the dongle starts again");
        autoConnect(lk, 0); Sleep(500);                                     /* it stores that on its flash */
        lk->rebootAt = GetTickCount() | 1;
        sendMsg(lk, CP_REBOOT, NULL, 0);
    }
}

/* ---- heartbeat and the timed commands ---- */
static DWORD WINAPI beatMain(LPVOID arg)
{
    cplink_t *lk = (cplink_t *)arg;
    DWORD t0 = GetTickCount(), beat = t0, key = t0;           /* the first beat after the greeting, never in it */
    typedef DWORD (*idle_t)(void);              /* no stock program uses it: ask for it, so that the app starts without it too */
    idle_t idleTime = (idle_t)GetProcAddress(GetModuleHandle(L"coredll.dll"), L"GetIdleTime");
    DWORD stat = t0, idle = idleTime ? idleTime() : 0xFFFFFFFF, i;
    DWORD asked = 0, first = t0;
    int connected = 0, session = 0;
    while (WaitForSingleObject(lk->beatStop, 100) == WAIT_TIMEOUT) {
        DWORD now = GetTickCount();
        if (now - beat >= BEAT_MS) { beat = now; cplink_send_heartbeat(lk); }
        if (lk->running && now - stat >= STAT_MS) {
            MEMORYSTATUS ms;
            i = idleTime ? idleTime() : 0xFFFFFFFF; ms.dwLength = sizeof(ms); GlobalMemoryStatus(&ms);
            cplog("cplink: processor free %d%%, memory free %u KB", idle != 0xFFFFFFFF && i != 0xFFFFFFFF ? (int)((i - idle) / ((now - stat) / 100)) : -1, (unsigned)(ms.dwAvailPhys / 1024));
            idle = i; stat = now;
        }
        if (lk->otherChannel && !lk->plugged && now - t0 >= 700) { channelBack(lk); continue; }
        if (lk->plugged) {
            session = 1;
            if (!lk->running) { key = now; if (lk->wiredAt && lk->wireless) wired(lk, now); }
            else if (lk->mode == CP_MODE_ANDROIDAUTO) key = now;         /* asking makes the phone set up its screen anew, which is seen */
            else if (now - key >= KEYFRAME_MAX || (now - key >= KEYFRAME_MS && now - lk->videoAt >= STILL_MS)) { key = now; cplink_send_command(lk, CPCMD_KEYFRAME); }
        } else {
            /* a phone that was here, perhaps on the cable, is gone: from the start, or it never comes back over the air */
            LONG st = lk->status; DWORD since = now - lk->statusAt; int look;
            if (session) { session = connected = 0; t0 = first = now; android(lk); }
            if (lk->wiredAt) { wired(lk, now); continue; }
            if (lk->pairAt && now - lk->pairAt < PAIR_HOLD_MS) continue;
            /* never over a phone that is just connecting */
            if (st >= CP_ST_FOUND) look = since >= BUSY_MS;
            else if (!connected) look = now - t0 >= CONNECT_MS;
            else if (!lk->known) { if (st != CP_ST_OPEN && now - t0 >= PAIR_MS) { cplog("cplink: it knows no phone, opening for pairing"); cplink_connect(lk, 1); } continue; }
            else if (now - first >= LONG_MS) look = now - asked >= LATER_MS;
            else look = st == CP_ST_NOT_FOUND || st == CP_ST_FAILED ? since >= AGAIN_MS : now - asked >= UNHEARD_MS;
            if (look) { if (!connected) cplog("cplink: looking for the known phone"); connected = 1; asked = now; cplink_connect(lk, 0); }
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
    lk->otherChannel = GetFileAttributes(PLAN_FILE) != 0xFFFFFFFF;
}

#ifndef GREET                       /* tools/donglepc compares greetings */
#define GREET greet
#endif
int cplink_open(cplink_t *lk, const cplink_cb_t *cb, cp_mode_t mode, const cp_open_t *cfg,
                unsigned char *rxbuf, int rxcap)
{
    int rc;
    lk->cb = *cb; lk->mode = mode; lk->rxbuf = rxbuf; lk->rxcap = rxcap;
    lk->hdrGot = 0; lk->skipped = 0; lk->plugged = 0;
    rc = cpusb_open(&lk->usb);
    if (rc < 0) return rc;
    lk->btName[0] = lk->wifiName[0] = lk->pin[0] = 0; lk->wifiFails = 0; lk->known = 0;
    InterlockedExchange((LPLONG)&lk->open, 1); lk->rebootAt = 0;
    setStatus(lk, CP_ST_READY);
    /* The dongle gives us 10 s for the first heartbeat. One in the middle of the greeting is known to spoil wireless connections */
    lk->beatStop = CreateEvent(NULL, TRUE, FALSE, NULL);
    lk->beatThread = lk->beatStop ? CreateThread(NULL, 0, beatMain, lk, 0, NULL) : NULL;
    if (!lk->beatThread || GREET(lk, cfg) < 0) {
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

/* how fast the phone answers a touch, and how long a picture takes over USB: what cpvideo cannot see */
static void report(cplink_t *lk)
{
    if (lk->touches) cplog("cplink: from touch to the next picture %d ms on average, %d at most (%d touches)", lk->touchSum / lk->touches, lk->touchMax, lk->touches);
    if (lk->pics) cplog("cplink: %d pictures, %d bytes each, %d ms to read on average, %d at most", lk->pics, lk->picBytes / lk->pics, lk->readSum / lk->pics, lk->readMax);
    lk->touches = lk->touchSum = lk->touchMax = lk->pics = lk->picBytes = lk->readSum = lk->readMax = 0;
}

/* The picture has started. Before that the phone is still connecting, and gets nothing from us */
static void setRunning(cplink_t *lk)
{
    if (!lk->plugged || InterlockedExchange((LPLONG)&lk->running, 1)) return;
    if (lk->wireless) cplog("cplink: WIRELESS WORKS");
    InterlockedExchange((LPLONG)&lk->wifiFails, 0);
    if (lk->wiredAt) { lk->wiredAt = 0; autoConnect(lk, 1); }               /* for the next start */
    lk->pairAt = 0;
    sendNight(lk);
    if (lk->mode != CP_MODE_ANDROIDAUTO) cplink_send_command(lk, CPCMD_KEYFRAME);      /* Android Auto begins with one by itself */
}

static void setPlugged(cplink_t *lk, int on)
{
    LONG was;
    if (!on) {
        if (lk->plugged && lk->wireless && !lk->running) {
            InterlockedIncrement((LPLONG)&lk->wifiFails);
            cplog("cplink: the wireless try ended without a picture (%d in a row)", (int)lk->wifiFails);
        }
        InterlockedExchange((LPLONG)&lk->running, 0); InterlockedExchange((LPLONG)&lk->touchAt, 0);
        report(lk);
    }
    if (!on || !lk->plugged) InterlockedExchange((LPLONG)&lk->gnss, 0);
    was = InterlockedExchange((LPLONG)&lk->plugged, on);
    if (was != on) { lk->pin[0] = 0; setStatus(lk, CP_ST_READY); }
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
    setStatus(lk, CP_ST_READY);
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
    if (lk->cb.on_audio) lk->cb.on_audio(p + CP_AUDIO_SUBHDR, n, fmt[f].rate, fmt[f].ch, (int)get32(p + 8), lk->cb.ctx);
}

/* printable ASCII only: what the page can draw */
static void text(char *to, int cap, const unsigned char *p, int len)
{
    int i, n = 0;
    for (i = 0; i < len && p[i] && n < cap - 1; i++) if (p[i] >= 32 && p[i] < 127) to[n++] = (char)p[i];
    to[n] = 0;
}

/* only news about a phone that is on its way; in a session the dongle reports its Bluetooth going off, for instance */
static void progress(cplink_t *lk, DWORD cmd)
{
    LONG s;
    if (lk->plugged) return;
    switch (cmd) {
    case CPCMD_SCANNING:    s = CP_ST_SEARCHING; break;
    case CPCMD_FOUND:       s = CP_ST_FOUND;     break;
    case CPCMD_NOT_FOUND:   s = CP_ST_NOT_FOUND; break;
    case CPCMD_FAILED:      s = CP_ST_FAILED;    break;
    case CPCMD_PAIR_START:  s = CP_ST_PAIRING;   break;
    case CPCMD_BT_ON:       s = CP_ST_BLUETOOTH; break;
    case CPCMD_WIFI_JOINED: s = CP_ST_WIFI;      break;
    case CPCMD_BT_OFF:      if (lk->status < CP_ST_FOUND || lk->status == CP_ST_WIFI) return;     /* Wi-Fi goes on without it */
                            s = CP_ST_READY;     break;
    default: return;
    }
    if (cmd == CPCMD_FOUND && lk->status > CP_ST_FOUND) return;             /* it comes after BT_ON */
    if (s != CP_ST_PAIRING) lk->pin[0] = 0;
    setStatus(lk, s);
}

/* one setting out of the dongle's JSON. Not the whole text: it holds the phone's name and address */
static void setting(const unsigned char *p, int len, const char *key)
{
    char v[64]; int i, n = 0, k = (int)strlen(key), q = 0;
    for (i = 0; i + k + 3 < len; i++)
        if (p[i] == '"' && !memcmp(p + i + 1, key, k) && p[i + k + 1] == '"') {
            for (i += k + 2; i < len && n < (int)sizeof(v) - 1; i++) {
                if (p[i] == '"') q = !q;
                if (!q && (p[i] == ',' || p[i] == '}')) break;
                if (p[i] >= 32 && p[i] < 127) v[n++] = (char)p[i];
            }
            v[n] = 0;
            cplog("cplink: dongle setting %s%s", key, v);
            return;
        }
}

static void dispatch(cplink_t *lk, DWORD type, unsigned char *p, int len)
{
    switch (type) {
    case CP_VIDEO:
        setRunning(lk);                                     /* should phase 8 not have been sent */
        if (len > CP_VIDEO_SUBHDR && lk->cb.on_video)
            lk->cb.on_video(p + CP_VIDEO_SUBHDR, len - CP_VIDEO_SUBHDR, lk->cb.ctx);
        break;
    case CP_AUDIO:
        audio(lk, p, len);
        break;
    case CP_PLUGGED: {
        DWORD phone = len >= 4 ? get32(p) : 0;             /* 3 = CarPlay, 5 = Android Auto */
        lk->mode = phone == 5 ? CP_MODE_ANDROIDAUTO : CP_MODE_CARPLAY;
        cplog("cplink: PLUGGED phone type %u, wireless %d", (unsigned)phone, len >= 8 ? (int)get32(p + 4) : -1);
        cpcap_session();
        InterlockedExchange((LPLONG)&lk->wireless, len >= 8 && get32(p + 4) == 1);
        setPlugged(lk, 1);
        break; }
    case CP_UNPLUGGED:
        cplog("cplink: UNPLUGGED");
        setPlugged(lk, 0);
        break;
    case CP_PHASE:                                          /* 7 = connecting, 8 = running, 13 = failed (UNPLUGGED follows), 0 = over: the dongle has ended it */
        if (len < 4) break;
        cplog("cplink: phase %u", (unsigned)get32(p));
        if (get32(p) == 0) setPlugged(lk, 0);
        if (get32(p) == 7 && lk->cb.on_prepare) lk->cb.on_prepare(lk->cb.ctx);
        if (get32(p) == 8) setRunning(lk);
        break;
    case CP_COMMAND: {
        DWORD cmd = len >= 4 ? get32(p) : 0;
        if (cmd != CPCMD_SCANNING && cmd != CPCMD_NOT_FOUND) cplog("cplink: dongle command %u", (unsigned)cmd);     /* they come again and again */
        if ((cmd == CPCMD_HOST_UI || cmd == CPCMD_HIDE) && lk->plugged && lk->cb.on_host_ui) lk->cb.on_host_ui(lk->cb.ctx);
        progress(lk, cmd);
        break; }
    case CP_BTNAME:
        text(lk->btName, sizeof(lk->btName), p, len);
        cplog("cplink: the dongle is called \"%s\"", lk->btName);
        setStatus(lk, lk->status);
        break;
    case CP_WIFINAME:
        text(lk->wifiName, sizeof(lk->wifiName), p, len);
        cplog("cplink: its Wi-Fi is called \"%s\"", lk->wifiName);
        break;
    case CP_SOFTVERSION: {
        char v[33];
        text(v, sizeof(v), p, len);
        cplog("cplink: dongle software %s", v);
        break; }
    case CP_BOXSETTINGS:
        setting(p, len, "WiFiChannel"); setting(p, len, "ChannelList"); setting(p, len, "hwVersion"); setting(p, len, "MDLinkType");
        break;
    case CP_PAIREDLIST:                                     /* address (17 characters) and name of each phone */
        InterlockedExchange((LPLONG)&lk->known, len > 17);
        break;
    case CP_BTPIN:
        if (lk->plugged) break;
        text(lk->pin, sizeof(lk->pin), p, len);
        cplog("cplink: pairing PIN received");
        setStatus(lk, lk->pin[0] ? CP_ST_PAIRING : lk->status);
        break;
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
    DWORD type, t; int len, r;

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
    t = GetTickCount();
    if (len > 0) { r = readPayload(lk, lk->rxbuf, len); if (r < 0) return r; }
    if (type == CP_VIDEO) {
        DWORD now = GetTickCount(), at = (DWORD)InterlockedExchange((LPLONG)&lk->touchAt, 0);
        lk->videoAt = now;
        if (at && now - at < 3000) { r = (int)(now - at); lk->touches++; lk->touchSum += r; if (r > lk->touchMax) lk->touchMax = r; }
        r = (int)(now - t); lk->readSum += r; if (r > lk->readMax) lk->readMax = r;
        lk->picBytes += len;
        if (++lk->pics == 300) report(lk);
    }
    cpcap_add(CAP_RX, type, lk->rxbuf, len, type == CP_VIDEO ? cpcap_media(1, len) : type != CP_AUDIO ? (len < KEEP ? len : KEEP)
              : len <= CP_AUDIO_SUBHDR + 4 ? len : lk->micRate ? 0 : cpcap_media(0, len));     /* no calls */
    dispatch(lk, type, lk->rxbuf, len);
    return 1;
}
