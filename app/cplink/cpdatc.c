/* cpdatc.c - see cpdatc.h */
#include "cpdatc.h"
#include <string.h>

/* the 8 data bytes of frame 0x84A1 + n, or NULL while that frame has never come */
static const unsigned char *slot(const unsigned char *block, int n)
{
    const unsigned char *s = block + n * DATC_SLOT; int i, ff = 1;
    if (!s[0] && !s[1]) return 0;
    for (i = 3; i < 11; i++) if (s[i] != 0xFF) ff = 0;
    return ff ? 0 : s + 3;
}

/* the two places a set temperature can be in: Celsius in half degrees from 16, or whole Fahrenheit from 60 */
static int temperature(int c, int f, short *t, unsigned char *limit)
{
    *limit = DATC_LIMIT_NONE;
    if (c >= 2 && c <= 0x20) {
        *t = (short)(160 + c * 5);
        if (c == 2) *limit = DATC_LIMIT_LO; else if (c == 0x20) *limit = DATC_LIMIT_HI;
        return 1;
    }
    if (f >= 2 && f <= 0x1E) {
        *t = (short)(((f + 60 - 32) * 100 + 9) / 18);
        if (f == 2) *limit = DATC_LIMIT_LO; else if (f == 0x1E) *limit = DATC_LIMIT_HI;
        return 1;
    }
    return 0;
}

void datc_decode(const unsigned char *block, datc_t *d)
{
    static const unsigned char air[7] = { 0, DATC_AIR_FACE, DATC_AIR_FACE | DATC_AIR_FLOOR, DATC_AIR_FLOOR,
        DATC_AIR_FLOOR | DATC_AIR_WINDSHIELD, DATC_AIR_WINDSHIELD, DATC_AIR_WINDSHIELD };   /* the last: automatic defog */
    const unsigned char *temps = slot(block, 1), *panel = slot(block, 2), *power = slot(block, 4), *out = slot(block, 6);
    int state, mode;

    memset(d, 0, sizeof(*d));
    if (out && out[0] >= 2 && out[0] <= 0xCA) { d->outside = (short)(out[0] * 5 - 410); d->valid |= DATC_OUTSIDE; }
    if (!panel || !power || ((power[0] >> 4) & 3) != 3) return;     /* ignition off: venus shows nothing either */
    state = (panel[3] >> 4) & 7;
    if (state == 3 || state == 7) return;                           /* self test / no value */
    d->valid |= DATC_POWER; d->power = (unsigned char)(state == 1);

    mode = panel[0] & 15;
    if (mode >= 1 && mode <= 6) { d->airflow = air[mode]; d->valid |= DATC_AIRFLOW; }
    if ((panel[3] & 3) != 3) { d->dual = (unsigned char)((panel[3] & 3) == 1); d->valid |= DATC_DUAL; }
    if (((panel[4] >> 4) & 3) != 3) { d->defrost = (unsigned char)(((panel[4] >> 4) & 3) == 1); d->valid |= DATC_DEFROST; }
    if (temps) {
        if (temperature(temps[0], temps[2], &d->driver, &d->driverLimit)) d->valid |= DATC_DRIVER;
        if (temperature(temps[4], temps[6], &d->passenger, &d->passengerLimit)) d->valid |= DATC_PASSENGER;
    }
    if (!d->power) { d->valid |= DATC_FAN | DATC_AC | DATC_AUTO; return; }      /* off: no fan, whatever the bytes say */
    if ((panel[1] & 3) != 3) { d->autoOn = (unsigned char)((panel[1] & 3) == 1); d->valid |= DATC_AUTO; }
    if ((panel[2] & 3) != 3) { d->ac = (unsigned char)((panel[2] & 3) == 1); d->valid |= DATC_AC; }
    if ((panel[7] & 15) >= 1 && (panel[7] & 15) <= 9) { d->fan = (unsigned char)((panel[7] & 15) - 1); d->valid |= DATC_FAN; }
}

static void put16(unsigned char *p, int v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }

int datc_pack(const datc_t *d, unsigned char *m)
{
    memset(m, 0, DATC_MSG);
    m[0] = DATC_MSG_VERSION; put16(m + 2, d->valid);
    m[4] = d->power; m[5] = d->autoOn; m[6] = d->ac; m[7] = d->dual; m[8] = d->defrost; m[9] = d->airflow; m[10] = d->fan;
    put16(m + 12, d->driver); put16(m + 14, d->passenger); put16(m + 16, d->outside);
    m[18] = d->driverLimit; m[19] = d->passengerLimit;
    return DATC_MSG;
}
