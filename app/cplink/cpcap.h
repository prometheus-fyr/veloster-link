/*
 * cpcap - raw capture of what goes to and comes from the dongle, for finding faults away from the car.
 *
 * Callers only copy into a buffer in memory; a thread of low priority writes it to \Storage Card\cpcap.bin (the dongle usually has the
 * only USB port), or to \MD when a stick is there as well. When a stick comes in, the file is moved to \MD\cpcap_NN.bin.
 * The file never grows beyond CAP_FILE, and leaves CAP_FREE of the flash free. tools/cpcap/cpcap.py reads it.
 * Off unless wanted: a file cpview_capture.txt on the stick switches it on, a stick without that file off again (CAP_MARK remembers it).
 * The microphone, calls and the car's position are never stored, only that and when they were sent.
 *
 * File: "CPCAP1\r\n", then records: magic 'CPR1', time (ms), kind, type, length, stored length (u32 each), then the stored bytes.
 */
#ifndef CPCAP_H
#define CPCAP_H
#include <windows.h>

enum { CAP_RX = 0, CAP_TX, CAP_PIC /* 5 u32: came, done, decoding ms, bytes, key */,
       CAP_LOST /* u32: records that did not fit in the buffer */, CAP_TXFAIL };

void cpcap_start(void);                     /* captures only if CAP_MARK is there, but always moves an old capture to a stick */
void cpcap_want(int on);                    /* from the next start on */
void cpcap_add(int kind, DWORD type, const void *data, int len, int keep);     /* any thread; stores the first keep bytes */
int  cpcap_media(int video, int len);       /* how much of this picture or sound to keep: all at first, later nothing */
int  cpcap_room(int len);                   /* would this much fit in the buffer now (or is there no capture)? */
void cpcap_session(void);                   /* a phone is there: pictures and sound are kept from the start again */
void cpcap_stick(int there);                /* a stick is there for good, or gone. Moves the file, in the thread */
typedef enum { CAP_IDLE = 0, CAP_MOVING, CAP_MOVED, CAP_FAILED } cpcap_state_t;
int  cpcap_state(void);

#endif
