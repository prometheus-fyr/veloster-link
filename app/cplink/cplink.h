/*
 * cplink - CarlinKit CPC200 dongle link protocol (CarPlay AND Android Auto), over cpusb.
 *
 * One framed message protocol serves both projection modes; the mode is chosen in the OPEN/settings.
 * Message = 16-byte header + payload:
 *     magic (0x55AA55AA) | length | type | type_check (= ~type)
 * The integrator supplies callbacks: video frames (H.264 ES) go to the DShow push source feeding the
 * Alchemy decoder; audio (PCM) goes to waveOut (with the phoenix source grab); plug events drive the
 * cpview standby/active UI. Hard keys (from the ISV hook) and touch are sent back with send_command /
 * send_touch.  >>> Message sub-layouts marked TODO are confirmed against the live dongle. <<<
 */
#ifndef CPLINK_H
#define CPLINK_H
#include <windows.h>
#include "cpusb.h"

#define CPLINK_MAGIC   0x55AA55AA

typedef struct { DWORD magic; DWORD length; DWORD type; DWORD type_chk; } cp_hdr_t;

/* message types (host<->box) - aligned to the public CarlinKit CPC200 map (node-carplay). */
#define CP_OPEN         0x01   /* host->box: start session (cp_open_t) */
#define CP_PLUGGED      0x02   /* box->host: phone connected (payload: phoneType, wifi) */
#define CP_PHASE        0x03   /* box->host: session phase */
#define CP_UNPLUGGED    0x04   /* box->host: phone gone */
#define CP_TOUCH        0x05   /* host->box: touch (x,y normalized 0..10000, action) */
#define CP_VIDEO        0x06   /* box->host: 20-byte video sub-header + H.264 ES */
#define CP_AUDIO        0x07   /* box<->host: 12-byte audio sub-header + PCM / audio control */
#define CP_COMMAND      0x08   /* host<->box: a single DWORD command value */
#define CP_LOGO         0x09
#define CP_DISCONNECT   0x0f   /* host->box: disconnect phone (NOT box settings - that is 0x19) */
#define CP_BTADDR       0x0a
#define CP_BTPIN        0x0c
#define CP_MANUFACTURER 0x14
#define CP_CLOSEDONGLE  0x15
#define CP_MULTITOUCH   0x17
#define CP_BOXSETTINGS  0x19   /* box->host: JSON settings */
#define CP_MEDIADATA    0x2a   /* box->host: now-playing metadata */
#define CP_SENDFILE     0x99   /* host->box: a config file (name + content), e.g. /tmp/screen_dpi */
#define CP_HEARTBEAT    0xAA   /* host->box every ~2s */
#define CP_SOFTVERSION  0xCC   /* box->host: software version string */

typedef enum { CP_MODE_CARPLAY = 0, CP_MODE_ANDROIDAUTO = 1 } cp_mode_t;

/* CP_OPEN config, field order per the CarlinKit Open message. DPI is NOT here - it is sent
 * separately via CP_SENDFILE "/tmp/screen_dpi". Defaults: format=5, packetMax=49152, iBox=2, mode=2. */
typedef struct {
    DWORD width, height, fps;    /* screen geometry */
    DWORD format;                /* stream format selector (default 5) */
    DWORD packetMax;             /* max payload (default 49152) */
    DWORD iBoxVersion;           /* protocol version (default 2) */
    DWORD phoneWorkMode;         /* dongle work mode (default 2) */
} cp_open_t;

/* CP_TOUCH actions. */
#define CP_TOUCH_DOWN  14
#define CP_TOUCH_MOVE  15
#define CP_TOUCH_UP    16

/* CP_COMMAND values (node-carplay CommandMapping). The ISV-hook hard keys map to these. */
#define CPCMD_REC_START    1
#define CPCMD_REC_STOP     2
#define CPCMD_REQUEST_UI   3      /* bring the projection UI to front */
#define CPCMD_SIRI         5
#define CPCMD_MIC          7
#define CPCMD_BOX_MIC      15
#define CPCMD_NIGHT_ON     16
#define CPCMD_NIGHT_OFF    17
#define CPCMD_AUDIO_ON     22
#define CPCMD_AUDIO_OFF    23
#define CPCMD_WIFI_24G     24
#define CPCMD_WIFI_5G      25
/* media/call keys: codes vary by firmware - CONFIRM against the dongle before relying on them. */
#define CPCMD_KEY_PLAY     201
#define CPCMD_KEY_PAUSE    202
#define CPCMD_KEY_NEXT     204
#define CPCMD_KEY_PREV     205
#define CPCMD_KEY_CALL     206
#define CPCMD_KEY_ENDCALL  207

typedef struct {
    void (*on_video)(const unsigned char *h264, int len, void *ctx);
    void (*on_audio)(const unsigned char *pcm, int len, int rate, int ch, void *ctx);
    void (*on_plugged)(int connected, cp_mode_t mode, void *ctx);
    void *ctx;
} cplink_cb_t;

typedef struct {
    cpusb_t      usb;
    cplink_cb_t  cb;
    cp_mode_t    mode;
    DWORD        lastBeat;
    unsigned char *rxbuf;   /* reassembly buffer */
    int          rxcap;
} cplink_t;

/* open the dongle, send OPEN with cfg; returns 0 on success. rxbuf/rxcap must be provided by caller. */
int  cplink_open(cplink_t *lk, const cplink_cb_t *cb, cp_mode_t mode, const cp_open_t *cfg,
                 unsigned char *rxbuf, int rxcap);
void cplink_close(cplink_t *lk);

/* read and dispatch one message (call repeatedly from the link thread). returns 1 if a message was
 * handled, 0 if none, <0 on error. Also sends the periodic heartbeat. */
int  cplink_pump(cplink_t *lk);

int  cplink_send_touch(cplink_t *lk, int action, int x, int y);
int  cplink_send_command(cplink_t *lk, DWORD value);
int  cplink_send_heartbeat(cplink_t *lk);
int  cplink_send_file(cplink_t *lk, const char *name, const void *data, int len);  /* CP_SENDFILE */

#endif /* CPLINK_H */
