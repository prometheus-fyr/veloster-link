/* cpscreen.h - the screen's own memory, to draw into without a bitmap in between (half the time of GDI on this unit).
 * Nothing clips here: whoever draws has to know that no other window is in the way. */
#ifndef CPSCREEN_H
#define CPSCREEN_H
#include <windows.h>
int   cpscreen_open(int w, int h);      /* 1 = the visible surface is exactly w x h, RGB 5:6:5, and can be locked (logged) */
void *cpscreen_lock(LONG *pitch);       /* NULL = not now; every success needs cpscreen_unlock */
void  cpscreen_unlock(void);
void  cpscreen_close(void);
#endif
