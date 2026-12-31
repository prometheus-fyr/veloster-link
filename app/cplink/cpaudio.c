/*
 * cpaudio.c - real waveOut streaming sink.
 *
 * One output per PCM format (up to NSINK): the dongle switches between 44.1/48 kHz music and 16/24 kHz
 * directions or Siri, and sends both at once while it ducks the music. Reopening the device at every
 * switch would cut the music and click; the wave mapper mixes several open outputs by itself. If the
 * driver allows only one, the least recently used output is closed for the new one.
 *
 * Each output cycles a pool of buffers: a chunk goes into a free (done) header; when all are in flight
 * the chunk is dropped to keep latency bounded. Link thread only.
 *
 * The dongle sends sound exactly as fast as it is played, so an output that starts with the first chunk runs dry before each
 * next one: a gap every 65 ms (heard on the unit). So an output that has nothing left first gets silence, which stays in front
 * of the sound as a reserve.
 */
#include "cpaudio.h"
#include "cplog.h"
#include <mmsystem.h>

#define NBUF  20
#define RESERVE_MS       150     /* silence first; Wi-Fi delivers less evenly than the cable */
#define RESERVE_VOICE_MS 120     /* up to 24 kHz: Siri and calls, where a delay is noticed */
#define MOST_MS          900     /* more than this waiting: drop, or the sound lags behind the picture */
#define NSINK 3

typedef struct {
    HWAVEOUT wo;
    int      rate, ch, bits, bufsz, next;
    DWORD    used;
    WAVEHDR  hdr[NBUF];
    unsigned char *mem;             /* NBUF * bufsz */
} sink_t;
static sink_t g_s[NSINK];

/* For the log: does sound arrive, is it more than silence, does the device take it and play it? */
static struct { DWORD at; int lines, chunks, bytes, played, dropped, failed, peak, dry; MMRESULT mr; } g_st;

static void report(void)
{
    typedef MMRESULT (*pos_t)(HWAVEOUT, LPMMTIME, UINT);      /* no stock program uses it: ask for it, so that the app starts without it too */
    static pos_t position; MMTIME t; int i;
    if (!position) position = (pos_t)GetProcAddress(GetModuleHandle(L"coredll.dll"), L"waveOutGetPosition");
    for (i = 0; g_st.chunks && i < NSINK && position; i++) {
        memset(&t, 0, sizeof(t)); t.wType = TIME_BYTES;
        if (g_s[i].wo && position(g_s[i].wo, &t, sizeof(t)) == MMSYSERR_NOERROR)
            cplog("cpaudio: output %d (%d Hz x%d) has played %u (unit %u)", i, g_s[i].rate, g_s[i].ch, (unsigned)t.u.cb, (unsigned)t.wType);
    }
    if (g_st.chunks)
        cplog("cpaudio: %d chunks, %d bytes, loudest %d of 32767, played %d, dropped %d, refused %d (mr=%u), ran dry %d times", g_st.chunks, g_st.bytes,
              g_st.peak, g_st.played, g_st.dropped, g_st.failed, (unsigned)g_st.mr, g_st.dry);
    g_st.chunks = g_st.bytes = g_st.played = g_st.dropped = g_st.failed = g_st.peak = g_st.dry = 0; g_st.mr = 0;
    g_st.at = GetTickCount();
}

static void count(const unsigned char *d, int len, int bits)
{
    int i, v;
    if (!g_st.chunks && !g_st.lines) g_st.at = GetTickCount();
    g_st.chunks++; g_st.bytes += len;
    if (bits == 16) for (i = 1; i < len; i += 16) { v = (signed char)d[i]; if (v < 0) v = -v - 1; v = v << 8 | 255; if (v > 255 && v > g_st.peak) g_st.peak = v; }
    if (GetTickCount() - g_st.at >= (DWORD)(g_st.lines < 6 ? 10000 : 60000)) { g_st.lines++; report(); }    /* the log may be on the flash */
}

static void closeSink(sink_t *s)
{
    int i;
    if (s->wo) {
        waveOutReset(s->wo);
        for (i = 0; i < NBUF; i++)
            if (s->hdr[i].dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(s->wo, &s->hdr[i], sizeof(WAVEHDR));
        waveOutClose(s->wo);
    }
    if (s->mem) LocalFree(s->mem);
    memset(s, 0, sizeof(*s));
}

void cpaudio_close(void) { int i; report(); g_st.lines = 0; for (i = 0; i < NSINK; i++) closeSink(&g_s[i]); }

static sink_t *oldest(int openOnly)
{
    int i; sink_t *o = NULL; DWORD now = GetTickCount();
    for (i = 0; i < NSINK; i++) {
        if (!g_s[i].wo) { if (!openOnly) return &g_s[i]; continue; }
        if (!o || now - g_s[i].used > now - o->used) o = &g_s[i];
    }
    return o;
}

static sink_t *sinkFor(int rate, int ch, int bits, int chunk)
{
    static DWORD failAt; static int failRate;
    WAVEFORMATEX wf; int i; sink_t *s, *v; MMRESULT mr; DWORD vol = 0;
    for (i = 0; i < NSINK; i++) {
        s = &g_s[i];
        if (s->wo && s->rate == rate && s->ch == ch && s->bits == bits) {
            if (chunk <= s->bufsz) return s;
            closeSink(s);                       /* bigger chunks than ever before: once more with room */
            break;
        }
    }
    if (failRate == rate && GetTickCount() - failAt < 2000) return NULL;    /* do not hammer a refusing driver */
    s = oldest(0);
    closeSink(s);
    memset(&wf, 0, sizeof(wf));
    wf.wFormatTag = WAVE_FORMAT_PCM; wf.nChannels = (WORD)ch; wf.nSamplesPerSec = (DWORD)rate;
    wf.wBitsPerSample = (WORD)bits; wf.nBlockAlign = (WORD)(ch * bits / 8);
    wf.nAvgBytesPerSec = (DWORD)(rate * wf.nBlockAlign);
    for (;;) {
        mr = waveOutOpen(&s->wo, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL);
        cplog("cpaudio: waveOutOpen %dHz x%d %dbit -> mr=%u", rate, ch, bits, (unsigned)mr);
        if (mr == MMSYSERR_NOERROR) break;
        s->wo = NULL;
        v = oldest(1);
        if (!v) { failRate = rate; failAt = GetTickCount(); return NULL; }
        closeSink(v);                           /* perhaps only so many outputs at a time */
    }
    mr = waveOutGetVolume(s->wo, &vol);
    cplog("cpaudio: %u devices, volume %08X (mr=%u)", (unsigned)waveOutGetNumDevs(), (unsigned)vol, (unsigned)mr);
    s->rate = rate; s->ch = ch; s->bits = bits;
    s->bufsz = chunk > 12288 ? chunk : 12288;
    s->mem = (unsigned char *)LocalAlloc(LPTR, NBUF * s->bufsz);
    if (!s->mem) { closeSink(s); return NULL; }
    return s;
}

/* one buffer to the device; pcm NULL = silence. 1 = taken */
static int put(sink_t *s, const void *pcm, int len)
{
    int i = s->next; WAVEHDR *h = &s->hdr[i]; MMRESULT mr;
    if ((h->dwFlags & WHDR_PREPARED) && !(h->dwFlags & WHDR_DONE)) return 0;            /* the oldest still plays: all in flight */
    s->next = (i + 1) % NBUF;
    if (h->dwFlags & WHDR_PREPARED) { g_st.played++; waveOutUnprepareHeader(s->wo, h, sizeof(WAVEHDR)); }
    memset(h, 0, sizeof(WAVEHDR));
    h->lpData = (LPSTR)(s->mem + i * s->bufsz); h->dwBufferLength = (DWORD)len;
    if (pcm) memcpy(h->lpData, pcm, len); else memset(h->lpData, 0, len);
    if ((mr = waveOutPrepareHeader(s->wo, h, sizeof(WAVEHDR))) != MMSYSERR_NOERROR) { g_st.failed++; g_st.mr = mr; memset(h, 0, sizeof(WAVEHDR)); return 1; }
    if ((mr = waveOutWrite(s->wo, h, sizeof(WAVEHDR))) != MMSYSERR_NOERROR) { g_st.failed++; g_st.mr = mr; waveOutUnprepareHeader(s->wo, h, sizeof(WAVEHDR)); memset(h, 0, sizeof(WAVEHDR)); }
    return 1;
}

static int waiting(const sink_t *s)              /* bytes the device still has to play */
{
    int i, n = 0;
    for (i = 0; i < NBUF; i++) if ((s->hdr[i].dwFlags & WHDR_PREPARED) && !(s->hdr[i].dwFlags & WHDR_DONE)) n += (int)s->hdr[i].dwBufferLength;
    return n;
}

void cpaudio_feed(const void *pcm, int len, int rate, int ch, int bits)
{
    sink_t *s; int left, ms, n;
    if (len <= 0 || !pcm) return;
    if (bits <= 0) bits = 16;
    count((const unsigned char *)pcm, len, bits);
    s = sinkFor(rate, ch, bits, len);
    if (!s) return;
    s->used = GetTickCount();
    ms = rate * ch * bits / 8 / 1000;                       /* bytes in a millisecond */
    if ((left = waiting(s)) == 0) {
        g_st.dry++;
        for (left = ms * (rate > 24000 ? RESERVE_MS : RESERVE_VOICE_MS) & ~3; left > 0; left -= n) { n = left < s->bufsz ? left : s->bufsz; if (!put(s, NULL, n)) break; }
    } else if (left > ms * MOST_MS) { g_st.dropped++; return; }
    if (!put(s, pcm, len)) g_st.dropped++;
}
