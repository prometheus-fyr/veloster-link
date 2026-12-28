/*
 * cpaudio.c - real waveOut streaming sink. A pool of buffers is cycled: each PCM chunk goes into a
 * free (done) header, is prepared and written; when all are in flight the chunk is dropped to keep
 * latency bounded. Reopens on a format change.
 */
#include "cpaudio.h"
#include "cplog.h"
#include <mmsystem.h>

#define NBUF 12

static HWAVEOUT      g_wo = NULL;
static WAVEHDR       g_hdr[NBUF];
static unsigned char *g_buf[NBUF];
static int           g_bufsz = 0;
static int           g_rate = 0, g_ch = 0, g_bits = 0;
static int           g_next = 0;

static void closeAll(void)
{
    int i;
    if (g_wo) {
        waveOutReset(g_wo);
        for (i = 0; i < NBUF; i++)
            if (g_hdr[i].dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(g_wo, &g_hdr[i], sizeof(WAVEHDR));
        waveOutClose(g_wo);
        g_wo = NULL;
    }
    for (i = 0; i < NBUF; i++)
        if (g_buf[i]) { LocalFree(g_buf[i]); g_buf[i] = NULL; }
    g_bufsz = 0;
}

void cpaudio_close(void) { closeAll(); g_rate = g_ch = g_bits = 0; }

static int ensure(int rate, int ch, int bits, int chunk)
{
    WAVEFORMATEX wf; int i, sz;
    if (g_wo && rate == g_rate && ch == g_ch && bits == g_bits && chunk <= g_bufsz) return 1;
    closeAll();
    memset(&wf, 0, sizeof(wf));
    wf.wFormatTag = WAVE_FORMAT_PCM; wf.nChannels = (WORD)ch; wf.nSamplesPerSec = (DWORD)rate;
    wf.wBitsPerSample = (WORD)bits; wf.nBlockAlign = (WORD)(ch * bits / 8);
    wf.nAvgBytesPerSec = (DWORD)(rate * wf.nBlockAlign);
    { MMRESULT mr = waveOutOpen(&g_wo, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL);
      cplog("cpaudio: waveOutOpen %dHz x%d %dbit -> mr=%u", rate, ch, bits, (unsigned)mr);
      if (mr != MMSYSERR_NOERROR) { g_wo = NULL; return 0; } }
    g_rate = rate; g_ch = ch; g_bits = bits;
    sz = chunk > 8192 ? chunk : 8192; g_bufsz = sz;
    for (i = 0; i < NBUF; i++) { g_buf[i] = (unsigned char *)LocalAlloc(LPTR, sz); memset(&g_hdr[i], 0, sizeof(WAVEHDR)); }
    g_next = 0;
    return 1;
}

void cpaudio_feed(const void *pcm, int len, int rate, int ch, int bits)
{
    WAVEHDR *h; int i, tries;
    if (len <= 0 || !pcm) return;
    if (bits <= 0) bits = 16;
    if (!ensure(rate, ch, bits, len)) return;
    for (tries = 0; tries < NBUF; tries++) {
        i = g_next; g_next = (g_next + 1) % NBUF; h = &g_hdr[i];
        if ((h->dwFlags & WHDR_PREPARED) && !(h->dwFlags & WHDR_DONE)) continue;   /* still playing */
        if (h->dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(g_wo, h, sizeof(WAVEHDR));
        if (len > g_bufsz) len = g_bufsz;
        if (!g_buf[i]) return;
        memcpy(g_buf[i], pcm, len);
        memset(h, 0, sizeof(WAVEHDR)); h->lpData = (LPSTR)g_buf[i]; h->dwBufferLength = (DWORD)len;
        if (waveOutPrepareHeader(g_wo, h, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) return;
        waveOutWrite(g_wo, h, sizeof(WAVEHDR));
        return;
    }
    /* all buffers in flight -> drop (bounded latency) */
}
