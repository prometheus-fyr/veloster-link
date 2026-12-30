/*
 * cpdatc - the car's climate state: read out of the unit's shared memory block, and packed into the message for the
 * dongle's bridge (docs/CLIMATE-BRIDGE.md). Plain C without Windows calls, so the same code runs in the PC tests.
 *
 * The block "DatcRcvSharedMemory" is filled by phoenix from the car's CAN bus and read by venus, the stock climate
 * screen. The fields and their meaning come from venus' own decoder, debug texts and drawing code. NOT yet compared
 * with the real car (tools/climprobe does that).
 */
#ifndef CPDATC_H
#define CPDATC_H

#define DATC_BLOCK      96          /* 8 slots of 12: frame id (2), length (1), data (8), unused (1) */
#define DATC_SLOT       12
#define DATC_FRAMES     8           /* 0x84A1 .. 0x84A8, slot n = 0x84A1 + n */

enum {                              /* bits of datc_t.valid: a field without its bit is not known */
    DATC_POWER = 1, DATC_AUTO = 2, DATC_AC = 4, DATC_DUAL = 8, DATC_DEFROST = 16, DATC_AIRFLOW = 32,
    DATC_FAN = 64, DATC_DRIVER = 128, DATC_PASSENGER = 256, DATC_OUTSIDE = 512
};
enum { DATC_AIR_FACE = 1, DATC_AIR_FLOOR = 2, DATC_AIR_WINDSHIELD = 4 };
enum { DATC_LIMIT_NONE, DATC_LIMIT_LO, DATC_LIMIT_HI };

typedef struct {
    unsigned short valid;
    unsigned char  power, autoOn, ac, dual, defrost;    /* 0 / 1 */
    unsigned char  airflow;                             /* DATC_AIR_* together */
    unsigned char  fan;                                 /* 0 .. 8 */
    unsigned char  driverLimit, passengerLimit;         /* the display says LOW / HIGH instead of a number */
    short          driver, passenger, outside;          /* 0.1 degree C */
} datc_t;

/* block: DATC_BLOCK bytes. Always fills *out; what the car has not sent (yet) stays without its valid bit. */
void datc_decode(const unsigned char *block, datc_t *out);

/* Message to the bridge. The type is ours: the stock dongle has none for climate, so it is only sent to a dongle
 * that has announced the bridge. */
#define CP_VEHICLE       0x56
#define DATC_MSG_VERSION 1
#define DATC_MSG         20
int  datc_pack(const datc_t *d, unsigned char *msg);    /* returns DATC_MSG */

#endif /* CPDATC_H */
