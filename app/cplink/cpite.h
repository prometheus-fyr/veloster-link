/* cpite.h - the chip's own colour converter and scaler (the "ITE" of the Alchemy MAE): I420 in, RGB 5:6:5 of any size out, while the
 * processor decodes the next picture. Left and right of each pair of pixels come out exchanged: right for a layer of the display
 * (cplayer.h), wrong for the normal screen.
 *
 * It works on physical addresses. Memory for it comes from the unit's MEM1: driver.
 *
 * Keep to sizes that were tried on the unit (64x16 and more). A source 32 pixels wide with a ratio above 1 stops it for good.
 *
 * NOT SHARED SAFELY: the driver takes no lock, and the unit's rear camera (layer_control.exe) and film player use it as well.
 * Two jobs at the same time can leave one side waiting for ever. Never start a job while the camera may be on: ask cprear.h
 * right before each one. The thread that decodes must not run above THREAD_PRIORITY_NORMAL (see cpite_open). */
#ifndef CPITE_H
#define CPITE_H
#include <windows.h>

typedef struct { void *p; DWORD phys, bytes, raw[8]; } cpite_mem_t;
typedef struct {
    DWORD y, u, v;          /* physical */
    int   ys, cs, w, h;     /* bytes from line to line, size */
    DWORD dst; int ds, dw, dh;
    void (*then)(void *ctx, int ok); void *ctx;         /* called on the converter's thread when the job is done; may be NULL */
} cpite_job_t;

int   cpite_open(void);                                         /* 1 = both drivers are there (logged) */
void  cpite_close(void);
int   cpite_alloc(cpite_mem_t *m, DWORD bytes, int cached);     /* 1 = ok, filled with 0 */
void  cpite_free(cpite_mem_t *m);
void  cpite_request(DWORD *r, const cpite_job_t *j);            /* the driver's 0x3a0 bytes for a job; for tests */
/* One job at a time. start waits for the one before. 0 = the hardware did not answer: it is not used again. */
int   cpite_start(const cpite_job_t *j);
int   cpite_wait(DWORD *us);                                    /* until the job is done; us = how long it took, may be NULL */
/* For a camera that waits for an answer that never comes: one more job, whose answer it gets. Our own may stay away then. */
int   cpite_rescue(const cpite_job_t *j);
DWORD cpite_us(void);                                           /* a clock in microseconds */
#endif
