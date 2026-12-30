/* cplayer.h - whole pictures on the screen: a layer of the display controller that shows one buffer while the next one is made, and
 * changes over when the screen starts a new refresh. The unit's film player and rear camera do it this way.
 *
 * The layer lies where the window below is painted in the key colour, so whatever comes on top of the window (volume, menus) is
 * seen on top of the film as well, and a hidden window hides it. It takes the pixels as the chip's converter writes them
 * (cpite.h: left and right of each pair exchanged).
 *
 * The rear camera has a layer of its own. Still: cplayer_show(0) before it comes on (cprear.h). */
#ifndef CPLAYER_H
#define CPLAYER_H
#include <windows.h>

int      cplayer_open(int w, int h);            /* 1 = layer and buffers are there (logged), nothing visible yet. cpite_open first */
void     cplayer_close(void);
COLORREF cplayer_key(void);                     /* paint the window with this */
void     cplayer_show(int on);
DWORD    cplayer_refresh(void);                 /* microseconds between two refreshes of the screen, 0 = the display does not tell */

/* A picture: take a buffer, have it filled, hand it over. It appears at the first refresh after when (cpite_us), one picture per
 * refresh; one that is overtaken by the next is left out. */
int      cplayer_take(DWORD ms);                /* number of a free buffer, -1 = none within ms */
DWORD    cplayer_phys(int n);
void     cplayer_ready(int n, DWORD when);
void     cplayer_drop(int n);                   /* not filled after all */

/* since the last call: pictures that stayed for 1, 2, 3 and more refreshes, and the ones left out */
typedef struct { int stayed[4], out; } cplayer_stat_t;
void     cplayer_stat(cplayer_stat_t *s);
#endif
