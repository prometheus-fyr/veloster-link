/* cpmic.c - see cpmic.h */
#include "cpmic.h"
#include "cplog.h"
#include <mmsystem.h>

#define DEVICE    1                 /* where the stock voice recognition listens */
#define RATE      16000
#define SAMPLES   (CPMIC_MAXLEN / 2)
#define NBUF      12                /* about half a second, for a slow USB write */
#define RETRY_MS  1000

static HANDLE        g_wake, g_data, g_thread;
static volatile LONG g_want;        /* wanted rate, 0 = off */
static cpmic_sink_t  g_sink;
static void         *g_ctx;
static short         g_pcm[NBUF][SAMPLES];

/* records until g_want is no longer rate. 0 = the microphone did not open */
static int capture(int rate)
{
    WAVEFORMATEX wf; WAVEHDR h[NBUF]; HWAVEIN in = NULL; MMRESULT mr; HANDLE ev[2];
    UINT devs = waveInGetNumDevs(); int i, k, next = 0, peak = 0; DWORD pieces = 0;

    memset(&wf, 0, sizeof(wf)); memset(h, 0, sizeof(h));
    wf.wFormatTag = WAVE_FORMAT_PCM; wf.nChannels = 1; wf.nSamplesPerSec = RATE;
    wf.wBitsPerSample = 16; wf.nBlockAlign = 2; wf.nAvgBytesPerSec = RATE * 2;
    mr = waveInOpen(&in, devs > DEVICE ? DEVICE : WAVE_MAPPER, &wf, (DWORD)g_data, 0, CALLBACK_EVENT);
    cplog("cpmic: open (%u devices, for %d Hz) -> mr=%u", (unsigned)devs, rate, (unsigned)mr);
    if (mr != MMSYSERR_NOERROR) return 0;
    for (i = 0; i < NBUF; i++) {
        h[i].lpData = (LPSTR)g_pcm[i]; h[i].dwBufferLength = CPMIC_MAXLEN;
        if (waveInPrepareHeader(in, &h[i], sizeof(WAVEHDR)) == MMSYSERR_NOERROR) waveInAddBuffer(in, &h[i], sizeof(WAVEHDR));
    }
    mr = waveInStart(in);
    if (mr != MMSYSERR_NOERROR) cplog("cpmic: start -> mr=%u", (unsigned)mr);
    ev[0] = g_wake; ev[1] = g_data;
    while (g_want == rate) {
        WaitForMultipleObjects(2, ev, FALSE, 500);
        while (g_want == rate && (h[next].dwFlags & WHDR_DONE)) {
            short *s = g_pcm[next]; int n = (int)h[next].dwBytesRecorded / 2;
            for (i = 0; i < n; i++) { int v = s[i] < 0 ? -s[i] : s[i]; if (v > peak) peak = v; }
            if (rate == RATE / 2) { n /= 2; for (k = 0; k < n; k++) s[k] = (short)((s[2 * k] + s[2 * k + 1]) / 2); }
            if (n > 0 && g_sink) { g_sink(s, n * 2, rate, g_ctx); pieces++; }
            h[next].dwBytesRecorded = 0;
            h[next].dwFlags &= ~WHDR_DONE;
            waveInAddBuffer(in, &h[next], sizeof(WAVEHDR));
            next = (next + 1) % NBUF;
        }
    }
    waveInReset(in);
    for (i = 0; i < NBUF; i++) waveInUnprepareHeader(in, &h[i], sizeof(WAVEHDR));
    waveInClose(in);
    cplog("cpmic: closed after %u pieces of 40 ms, loudest sample %d of 32767", (unsigned)pieces, peak);
    return 1;
}

static DWORD WINAPI micMain(LPVOID unused)
{
    int rate;
    (void)unused;
    for (;;) {
        WaitForSingleObject(g_wake, INFINITE);
        while ((rate = (int)g_want) != 0)
            if (!capture(rate)) WaitForSingleObject(g_wake, RETRY_MS);     /* in use perhaps: again, as long as it is wanted */
    }
}

void cpmic_set(int rate, cpmic_sink_t sink, void *ctx)
{
    if (!g_thread) {
        if (!rate) return;
        if (!g_wake) g_wake = CreateEvent(NULL, FALSE, FALSE, NULL);
        if (!g_data) g_data = CreateEvent(NULL, FALSE, FALSE, NULL);
        g_sink = sink; g_ctx = ctx;
        if (g_wake && g_data) g_thread = CreateThread(NULL, 0, micMain, NULL, 0, NULL);
        if (!g_thread) { cplog("cpmic: no thread"); return; }
    }
    InterlockedExchange((LPLONG)&g_want, rate);
    SetEvent(g_wake);
}
