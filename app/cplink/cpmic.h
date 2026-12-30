/*
 * cpmic - the unit's microphone, for Siri and calls.
 *
 * The stock voice recognition records from wave-in device 1 (16 kHz, mono, 16 bit) and switches nothing else on for it,
 * so this does the same. The device is open only while somebody asked for sound.
 */
#ifndef CPMIC_H
#define CPMIC_H
#include <windows.h>

/* 40 ms pieces of 16-bit mono sound, called on cpmic's own thread. rate is 16000 or 8000. */
typedef void (*cpmic_sink_t)(const void *pcm, int len, int rate, void *ctx);

#define CPMIC_MAXLEN 1280

/* rate 16000 / 8000 = record, 0 = stop. Returns at once, from any one thread. */
void cpmic_set(int rate, cpmic_sink_t sink, void *ctx);

#endif /* CPMIC_H */
