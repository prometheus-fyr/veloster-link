/* cprear.h - is the rear camera about to use the colour converter (cpite.h), or using it now?
 *
 * Reads two variables of the launcher (kronos) and of the camera program (layer_control). Nothing is written or sent.
 * The launcher knows of reverse gear at least 200 ms before it switches the camera on (PNX_RearGearOn starts a timer), so
 * whoever asks right before each job is long finished when the camera begins. Only for the two programs of this unit's
 * firmware: cprear_open compares their code first. */
#ifndef CPREAR_H
#define CPREAR_H
#include <windows.h>

#define CPREAR_GEAR   1         /* reverse gear: the camera comes or is there */
#define CPREAR_CAMERA 2         /* the camera program takes pictures and has them converted */
#define CPREAR_LOST   4         /* cannot be read any more: take it for "in use" */

int   cprear_open(void);        /* 1 = both programs are there and the ones known here (logged) */
int   cprear_state(void);       /* CPREAR_*, 0 = the converter is free. After the camera leave it alone for another half second */
DWORD cprear_picture(void);     /* changes with every picture of the camera */
void  cprear_close(void);
#endif
