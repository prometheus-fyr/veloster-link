/*
 * cpaudio - real waveOut streaming sink for the dongle's PCM (CarPlay/AA audio).
 *
 * The amp plays this only while phoenix' active audio source is our SoC/USB-media path, so cpview
 * calls grabAudio() (phoenix RELEASE_SOUND) around playback; cpaudio just streams PCM to waveOut.
 * Keeps one output for each stream and format, so music and directions play at the same time.
 */
#ifndef CPAUDIO_H
#define CPAUDIO_H
#include <windows.h>

/* feed one PCM chunk; opens waveOut as needed. rate e.g. 44100/48000/16000, ch 1/2, bits 16.
 * stream: the number the dongle gives it, 1 = music, Siri, calls; 2 = directions. */
void cpaudio_feed(const void *pcm, int len, int rate, int ch, int bits, int stream);
void cpaudio_end(void);         /* the session is over. The outputs stay open, see cpaudio.c */

#endif /* CPAUDIO_H */
