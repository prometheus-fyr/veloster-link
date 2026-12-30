/* finds cpdec.dll (beside the exe, there also as cpdec_t.dll, then on the internal flash, then on the USB stick) */
#ifndef CPDEC_LOAD_H
#define CPDEC_LOAD_H
#include <windows.h>
#include "cpdec.h"
int   cpdec_load(cpdec_api_t *a);                       /* 1 = ready, 0 = no usable DLL (logged) */
void *cpdec_create(const cpdec_api_t *a, int w, int h); /* memory + open; NULL = failed. Lives until the process ends */
#endif
