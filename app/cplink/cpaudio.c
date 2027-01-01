/*
 * cpaudio.c - real waveOut streaming sink.
 *
 * One output for each stream and PCM format (up to NSINK): the dongle switches between 44.1/48 kHz music and 16 kHz Siri,
 * and sends directions (stream 2) at the same time as the music, often in the same format. In one output they would play in
 * turns, both in pieces. The driver mixes the open outputs. If it allows only one, directions go before music.
 *
 * Each output cycles a pool of buffers: a chunk goes into a free (done) header; when all are in flight
 * the chunk is dropped to keep latency bounded. Link thread only.
 *
 * The dongle sends sound exactly as fast as it is played, so an output that starts with the first chunk runs dry before each
 * next one: a gap every 65 ms (heard on the unit). So an output that has nothing left first gets silence, which stays in front
 * of the sound as a reserve.
 *
 * For the same reason a queue that has grown (Wi-Fi stood still, then everything came at once) never gets shorter by itself.
 * So while it stays long, a few milliseconds are cut out of each chunk, where the sound fits together best. The other way round,
 * the unit plays a little faster than the phone sends (about 0.3 ms a second): a few milliseconds are played twice now and then.
 *
 * Outputs stay open, also between sessions. Seen on the unit: after two open outputs had been closed, every output opened later
 * took the sound without an error and played none of it.
 */
#include "cpaudio.h"
#include "cplog.h"
#include <mmsystem.h>

#define NBUF  20
#define RESERVE_MS       150     /* silence first; Wi-Fi delivers less evenly than the cable */
#define RESERVE_VOICE_MS 120     /* up to 24 kHz: Siri and calls, where a delay is noticed */
#define MOST_MS          900     /* more than this waiting: drop, or the sound lags behind the picture */
#define LONG_MS          120     /* this much over the reserve for LONG_FOR: shorten, until LONG_END_MS over it. Whole buffers are */
#define LONG_END_MS      60      /* counted, so up to one of them (60 ms) has been played already */
#define LONG_FOR         2000
#define SHORT_MS         50      /* this much under the reserve within LONG_FOR: lengthen one chunk */
#define FIT_MS           15      /* cut out or added at most */
#define NSINK 8                  /* more than the formats the dongle uses, so that none has to be closed for another */
#define BUFSZ 12288              /* a multiple of every frame size; the dongle's chunks have 11520 bytes */

typedef struct {
    HWAVEOUT wo;
    int      rate, ch, bits, stream, slot, next;                 /* slot = BUFSZ and room to lengthen */
    int      low, fit;              /* the shortest queue since lowAt, in ms; 1 = being shortened, -1 = lengthen the next chunk */
    DWORD    used, lowAt;
    WAVEHDR  hdr[NBUF];
    unsigned char *mem;             /* NBUF * slot */
} sink_t;
static sink_t g_s[NSINK];

/* For the log: does sound arrive, is it more than silence, does the device take it and play it? */
static struct { DWORD at; int lines, chunks, bytes, played, dropped, failed, peak, dry, cut, added; MMRESULT mr; } g_st;

static int waiting(const sink_t *s)              /* bytes the device still has to play */
{
    int i, n = 0;
    for (i = 0; i < NBUF; i++) if ((s->hdr[i].dwFlags & WHDR_PREPARED) && !(s->hdr[i].dwFlags & WHDR_DONE)) n += (int)s->hdr[i].dwBufferLength;
    return n;
}

static void report(void)
{
    typedef MMRESULT (*pos_t)(HWAVEOUT, LPMMTIME, UINT);      /* no stock program uses it: ask for it, so that the app starts without it too */
    static pos_t position; MMTIME t; int i;
    if (!position) position = (pos_t)GetProcAddress(GetModuleHandle(L"coredll.dll"), L"waveOutGetPosition");
    for (i = 0; g_st.chunks && i < NSINK && position; i++) {
        memset(&t, 0, sizeof(t)); t.wType = TIME_BYTES;
        if (g_s[i].wo && position(g_s[i].wo, &t, sizeof(t)) == MMSYSERR_NOERROR)
            cplog("cpaudio: output %d (stream %d, %d Hz x%d) has played %u (unit %u), %d ms waiting", i, g_s[i].stream, g_s[i].rate, g_s[i].ch,
                  (unsigned)t.u.cb, (unsigned)t.wType, waiting(&g_s[i]) / (g_s[i].rate * g_s[i].ch * g_s[i].bits / 8 / 1000));
    }
    if (g_st.chunks)
        cplog("cpaudio: %d chunks, %d bytes, loudest %d of 32767, played %d, dropped %d, refused %d (mr=%u), ran dry %d times, shortened by %d ms, lengthened by %d", g_st.chunks, g_st.bytes,
              g_st.peak, g_st.played, g_st.dropped, g_st.failed, (unsigned)g_st.mr, g_st.dry, g_st.cut, g_st.added);
    g_st.chunks = g_st.bytes = g_st.played = g_st.dropped = g_st.failed = g_st.peak = g_st.dry = g_st.cut = g_st.added = 0; g_st.mr = 0;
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

/* the session is over: what waits is played, the outputs stay open */
void cpaudio_end(void) { report(); g_st.lines = 0; }

static sink_t *oldest(int openOnly)
{
    int i; sink_t *o = NULL; DWORD now = GetTickCount();
    for (i = 0; i < NSINK; i++) {
        if (!g_s[i].wo) { if (!openOnly) return &g_s[i]; continue; }
        if (!o || now - g_s[i].used > now - o->used) o = &g_s[i];
    }
    return o;
}

/* may the stream take this output away, when the driver has no more? Its own from another format always; directions go first */
static int mayTake(const sink_t *v, int stream) { return v->stream == stream || stream == 2 || GetTickCount() - v->used > 500; }

static sink_t *sinkFor(int rate, int ch, int bits, int stream)
{
    static DWORD failAt; static int failRate, failStream;
    WAVEFORMATEX wf; int i; sink_t *s, *v; MMRESULT mr; DWORD vol = 0;
    for (i = 0; i < NSINK; i++) {
        s = &g_s[i];
        if (s->wo && s->rate == rate && s->ch == ch && s->bits == bits && s->stream == stream) return s;
    }
    if (failRate == rate && failStream == stream && GetTickCount() - failAt < 2000) return NULL;    /* do not hammer a refusing driver */
    s = oldest(0);
    closeSink(s);
    memset(&wf, 0, sizeof(wf));
    wf.wFormatTag = WAVE_FORMAT_PCM; wf.nChannels = (WORD)ch; wf.nSamplesPerSec = (DWORD)rate;
    wf.wBitsPerSample = (WORD)bits; wf.nBlockAlign = (WORD)(ch * bits / 8);
    wf.nAvgBytesPerSec = (DWORD)(rate * wf.nBlockAlign);
    for (;;) {
        mr = waveOutOpen(&s->wo, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL);
        cplog("cpaudio: waveOutOpen %dHz x%d %dbit stream %d -> mr=%u", rate, ch, bits, stream, (unsigned)mr);
        if (mr == MMSYSERR_NOERROR) break;
        s->wo = NULL;
        v = oldest(1);
        if (!v || !mayTake(v, stream)) { failRate = rate; failStream = stream; failAt = GetTickCount(); return NULL; }
        closeSink(v);                           /* perhaps only so many outputs at a time */
    }
    mr = waveOutGetVolume(s->wo, &vol);
    cplog("cpaudio: %u devices, volume %08X (mr=%u)", (unsigned)waveOutGetNumDevs(), (unsigned)vol, (unsigned)mr);
    s->rate = rate; s->ch = ch; s->bits = bits; s->stream = stream;
    s->slot = BUFSZ + (rate * FIT_MS / 1000 + 1) * ch * bits / 8 + 3 & ~3;
    s->mem = (unsigned char *)LocalAlloc(LPTR, NBUF * s->slot);
    if (!s->mem) { closeSink(s); return NULL; }
    return s;
}

/* Copies a chunk of 16 bit samples and leaves 5 to 15 ms out of its middle, or plays them twice: as many as make the sound fit
 * together best, with 5 ms of fading over. Returns the frames written. */
static int fit(short *to, const short *pcm, int frames, int ch, int rate, int longer)
{
    int fade = rate / 200, most = rate * FIT_MS / 1000, from = (frames - most - fade) / 2, n, i, c, best = fade, end, go;
    unsigned sum, low = 0xFFFFFFFF;
    const short *p = pcm + from * ch, *q;
    if (from < 0) { memcpy(to, pcm, frames * ch * 2); return frames; }
    for (n = fade; n <= most; n += 4) {
        q = p + n * ch;
        for (sum = 0, i = 0; i < fade && sum < low; i += 4) { c = p[i * ch] - q[i * ch]; sum += c < 0 ? -c : c; }
        if (sum < low) { low = sum; best = n; }
    }
    end = longer ? from + best : from; go = longer ? from : from + best;        /* plays up to end, goes on from go */
    memcpy(to, pcm, end * ch * 2);
    p = pcm + end * ch; q = pcm + go * ch; to += end * ch;
    for (i = 0; i < fade; i++) for (c = 0; c < ch; c++) *to++ = (short)((p[i * ch + c] * (fade - i) + q[i * ch + c] * i) / fade);
    memcpy(to, q + fade * ch, (frames - go - fade) * ch * 2);
    return frames + end - go;
}

/* one buffer to the device; pcm NULL = silence. 1 = taken */
static int put(sink_t *s, const void *pcm, int len)
{
    int i = s->next; WAVEHDR *h = &s->hdr[i]; MMRESULT mr;
    if ((h->dwFlags & WHDR_PREPARED) && !(h->dwFlags & WHDR_DONE)) return 0;            /* the oldest still plays: all in flight */
    s->next = (i + 1) % NBUF;
    if (h->dwFlags & WHDR_PREPARED) { g_st.played++; waveOutUnprepareHeader(s->wo, h, sizeof(WAVEHDR)); }
    memset(h, 0, sizeof(WAVEHDR));
    h->lpData = (LPSTR)(s->mem + i * s->slot);
    if (!pcm) memset(h->lpData, 0, len);
    else if (s->fit && s->bits == 16 && !((DWORD)pcm & 1)) {
        int had = len / (2 * s->ch), now = fit((short *)h->lpData, (const short *)pcm, had, s->ch, s->rate, s->fit < 0);
        if (now < had) g_st.cut += (had - now) * 1000 / s->rate; else g_st.added += (now - had) * 1000 / s->rate;
        len = now * 2 * s->ch;
    } else memcpy(h->lpData, pcm, len);
    h->dwBufferLength = (DWORD)len;
    if ((mr = waveOutPrepareHeader(s->wo, h, sizeof(WAVEHDR))) != MMSYSERR_NOERROR) { g_st.failed++; g_st.mr = mr; memset(h, 0, sizeof(WAVEHDR)); return 1; }
    if ((mr = waveOutWrite(s->wo, h, sizeof(WAVEHDR))) != MMSYSERR_NOERROR) { g_st.failed++; g_st.mr = mr; waveOutUnprepareHeader(s->wo, h, sizeof(WAVEHDR)); memset(h, 0, sizeof(WAVEHDR)); }
    return 1;
}

/* does the queue stay longer than it has to be, or does it run low? */
static void watch(sink_t *s, int ms, int reserve)
{
    if (ms < s->low) s->low = ms;
    if (s->fit > 0) s->fit = ms > reserve + LONG_END_MS;
    else {
        s->fit = 0;
        if (s->used - s->lowAt < LONG_FOR) return;
        s->fit = s->low > reserve + LONG_MS ? 1 : s->low < reserve - SHORT_MS ? -1 : 0;
    }
    s->low = ms; s->lowAt = s->used;
}

void cpaudio_feed(const void *pcm, int len, int rate, int ch, int bits, int stream)
{
    sink_t *s; int left, ms, n, reserve = rate > 24000 ? RESERVE_MS : RESERVE_VOICE_MS;
    if (len <= 0 || !pcm) return;
    for (; len > BUFSZ; pcm = (const char *)pcm + BUFSZ, len -= BUFSZ) cpaudio_feed(pcm, BUFSZ, rate, ch, bits, stream);
    if (bits <= 0) bits = 16;
    count((const unsigned char *)pcm, len, bits);
    s = sinkFor(rate, ch, bits, stream);
    if (!s) return;
    s->used = GetTickCount();
    ms = rate * ch * bits / 8 / 1000;                       /* bytes in a millisecond */
    if ((left = waiting(s)) == 0) {
        g_st.dry++;
        for (left = ms * reserve & ~3; left > 0; left -= n) { n = left < BUFSZ ? left : BUFSZ; if (!put(s, NULL, n)) break; }
        s->fit = 0; s->low = reserve; s->lowAt = s->used;
    } else if (left > ms * MOST_MS) { g_st.dropped++; return; }
    else watch(s, left / ms, reserve);
    if (!put(s, pcm, len)) g_st.dropped++;
}
