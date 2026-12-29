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
 */
#include "cpaudio.h"
#include "cplog.h"
#include <mmsystem.h>

#define NBUF  12
#define NSINK 3

typedef struct {
    HWAVEOUT wo;
    int      rate, ch, bits, bufsz, next;
    DWORD    used;
    WAVEHDR  hdr[NBUF];
    unsigned char *mem;             /* NBUF * bufsz */
} sink_t;
static sink_t g_s[NSINK];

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

void cpaudio_close(void) { int i; for (i = 0; i < NSINK; i++) closeSink(&g_s[i]); }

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
    WAVEFORMATEX wf; int i; sink_t *s, *v; MMRESULT mr;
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
    s->rate = rate; s->ch = ch; s->bits = bits;
    s->bufsz = chunk > 12288 ? chunk : 12288;
    s->mem = (unsigned char *)LocalAlloc(LPTR, NBUF * s->bufsz);
    if (!s->mem) { closeSink(s); return NULL; }
    return s;
}

void cpaudio_feed(const void *pcm, int len, int rate, int ch, int bits)
{
    WAVEHDR *h; int i; sink_t *s;
    if (len <= 0 || !pcm) return;
    if (bits <= 0) bits = 16;
    s = sinkFor(rate, ch, bits, len);
    if (!s) return;
    s->used = GetTickCount();
    i = s->next; h = &s->hdr[i];
    if ((h->dwFlags & WHDR_PREPARED) && !(h->dwFlags & WHDR_DONE)) return;   /* the oldest still plays: all in flight, drop */
    s->next = (i + 1) % NBUF;
    if (h->dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(s->wo, h, sizeof(WAVEHDR));
    memset(h, 0, sizeof(WAVEHDR));
    h->lpData = (LPSTR)(s->mem + i * s->bufsz); h->dwBufferLength = (DWORD)len;
    memcpy(h->lpData, pcm, len);
    if (waveOutPrepareHeader(s->wo, h, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) { memset(h, 0, sizeof(WAVEHDR)); return; }
    if (waveOutWrite(s->wo, h, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) { waveOutUnprepareHeader(s->wo, h, sizeof(WAVEHDR)); memset(h, 0, sizeof(WAVEHDR)); }
}
