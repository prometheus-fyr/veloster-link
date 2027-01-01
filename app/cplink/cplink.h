/*
 * cplink - CarlinKit CPC200 dongle link protocol (CarPlay AND Android Auto), over cpusb.
 *
 * One framed message protocol serves both projection modes; the mode is chosen in the OPEN/settings.
 * Message = 16-byte header + payload:
 *     magic (0x55AA55AA) | length | type | type_check (= ~type)
 * The integrator supplies callbacks: video frames (H.264 ES) go to the DShow push source feeding the
 * Alchemy decoder; audio (PCM) goes to waveOut (with the phoenix source grab); plug events drive the
 * cpview standby/active UI. Hard keys (from the ISV hook) and touch are sent back with send_command /
 * send_touch.
 *
 * Message order, timing and the audio announcements follow what node-CarPlay does and what
 * cluth17/window-ce-mips-carplay-starter (docs/CARPLAY.md, carplay/cpproto.c) observed with a real
 * CPC200-CCPA, firmware 2025.10.15. The code is our own; it works with our own dongle
 * (firmware 2026.07.31.1733), by cable and wireless.
 */
#ifndef CPLINK_H
#define CPLINK_H
#include <windows.h>
#include "cpusb.h"

#define CPLINK_MAGIC   0x55AA55AA
#define CPLINK_POSITION 1      /* give the phone the car's position */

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
#define CP_BTPIN        0x0c   /* box->host: PIN of the Bluetooth pairing that is going on */
#define CP_BTNAME       0x0d   /* box->host: the name the phone finds the dongle under */
#define CP_WIFINAME     0x0e   /* box->host: the name of its Wi-Fi network */
#define CP_PAIREDLIST   0x12   /* box->host: the phones it knows */
#define CP_MANUFACTURER 0x14
#define CP_CLOSEDONGLE  0x15
#define CP_MULTITOUCH   0x17
#define CP_BOXSETTINGS  0x19   /* box->host: JSON settings */
#define CP_GNSS         0x29   /* host->box: length(u32) + NMEA sentences, the car's position */
#define CP_MEDIADATA    0x2a   /* box->host: now-playing metadata */
#define CP_SENDFILE     0x99   /* host->box: a config file (name + content), e.g. /tmp/screen_dpi */
#define CP_REBOOT       0xCD   /* host->box: start again; new Wi-Fi settings count from then on */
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
#define CPCMD_HOST_UI      3      /* from the dongle: the car icon was tapped, show the car's own screen */
#define CPCMD_SIRI         5
#define CPCMD_MIC          7
#define CPCMD_KEYFRAME     12     /* ask for a picture that stands on its own (IDR) */
#define CPCMD_HIDE         14     /* from the dongle: the projection was put away */
#define CPCMD_BOX_MIC      15
#define CPCMD_NIGHT_ON     16
#define CPCMD_NIGHT_OFF    17
#define CPCMD_GNSS_START   18     /* positions follow / no longer do */
#define CPCMD_GNSS_STOP    19
#define CPCMD_AUDIO_ON     22
#define CPCMD_AUDIO_OFF    23
#define CPCMD_WIFI_24G     24
#define CPCMD_WIFI_5G      25
#define CPCMD_KEY_PLAY     201
#define CPCMD_KEY_PAUSE    202
#define CPCMD_KEY_NEXT     204
#define CPCMD_KEY_PREV     205
#define CPCMD_KEY_CALL     300    /* answer */
#define CPCMD_KEY_ENDCALL  301    /* hang up / decline */
#define CPCMD_WIFI_ON      1000
#define CPCMD_CONNECT      1002   /* connect to the last phone */
#define CPCMD_PAIR         1012   /* open for pairing */
/* from the dongle: how the wireless connection is getting on */
#define CPCMD_SCANNING     1003
#define CPCMD_FOUND        1004
#define CPCMD_NOT_FOUND    1005
#define CPCMD_FAILED       1006
#define CPCMD_BT_ON        1007
#define CPCMD_BT_OFF       1008
#define CPCMD_WIFI_JOINED  1009
#define CPCMD_PAIR_START   1011

/* for the connection page. From CP_ST_FOUND on a phone is busy connecting: nothing may be started over it */
typedef enum { CP_ST_READY = 0, CP_ST_SEARCHING, CP_ST_NOT_FOUND, CP_ST_FAILED, CP_ST_OPEN /* for pairing */,
               CP_ST_FOUND, CP_ST_PAIRING, CP_ST_BLUETOOTH, CP_ST_WIFI } cp_status_t;

typedef struct {
    void (*on_video)(const unsigned char *h264, int len, void *ctx);
    void (*on_audio)(const unsigned char *pcm, int len, int rate, int ch, int stream, void *ctx);    /* stream: 1 = music, Siri, calls; 2 = directions */
    void (*on_plugged)(int connected, cp_mode_t mode, void *ctx);
    void (*on_prepare)(void *ctx);               /* the picture comes in a moment (phase 7) */
    void (*on_mic)(int rate, void *ctx);         /* the phone listens: 16000 or 8000 Hz; 0 = no longer */
    void (*on_host_ui)(void *ctx);               /* the phone asks for the car's own screen */
    void (*on_status)(void *ctx);                /* open, status, btName or pin changed: draw the connection page again */
    void *ctx;
} cplink_cb_t;

typedef struct {
    cpusb_t      usb;
    cplink_cb_t  cb;
    cp_mode_t    mode;
    volatile LONG open;       /* pipe is up: sends are allowed */
    volatile LONG plugged;    /* a phone session is live */
    volatile LONG running;    /* and its picture has started (phase 8): only now commands for the phone go out */
    volatile LONG wireless;   /* the session goes over Wi-Fi */
    volatile LONG wifiFails;  /* wireless tries in a row that ended without a picture */
    volatile LONG status;     /* cp_status_t */
    char         btName[32], wifiName[32], pin[16];   /* "" = not known. The last byte is always 0, so any thread may read them */
    volatile LONG night;      /* wanted look: 1 = night. Kept across sessions */
    volatile LONG gnss;       /* this session has been told that positions follow */
    int          micSiri, micCall, micFormat, micRate;   /* who listens; format 5 = 16 kHz, 3 = 8 kHz */
    CRITICAL_SECTION txLock;  /* UI, link and heartbeat threads all send */
    HANDLE       beatThread, beatStop;
    unsigned char hdr[16];    /* header being collected (survives a read timeout) */
    int          hdrGot;
    unsigned char *rxbuf;     /* payload buffer */
    int          rxcap;
    int          skipped;     /* bytes thrown away while looking for a header */
    volatile DWORD videoAt;   /* when the last picture came */
    volatile LONG touchAt;    /* a finger went down on a still picture then (0 = no): how long until it moves? */
    volatile LONG known;      /* the dongle has a phone to look for */
    volatile DWORD statusAt;  /* since when status is what it is */
    volatile DWORD pairAt;    /* the user opened it for a new phone then (0 = no): the known one is left alone for a while */
    volatile DWORD wiredAt;   /* the user wants the cable since then (0 = no) */
    int          wiredStep;   /* heartbeat thread: what has been done for it */
    volatile LONG otherChannel;  /* an earlier version left the dongle on another Wi-Fi channel */
    volatile DWORD rebootAt;  /* the dongle was told to start again then (0 = no): it is gone for a while */
    int          touches, touchSum, touchMax, pics, picBytes, readSum, readMax;     /* for the log, link thread only */
} cplink_t;

/* once, before any other call and before other threads may send */
void cplink_init(cplink_t *lk);

/* open the pipe, start the heartbeat thread and send the greeting. 0 = ok. */
int  cplink_open(cplink_t *lk, const cplink_cb_t *cb, cp_mode_t mode, const cp_open_t *cfg,
                 unsigned char *rxbuf, int rxcap);
void cplink_close(cplink_t *lk);          /* reports on_plugged(0) if a session was live */

/* read and dispatch one message (call repeatedly from the link thread). 1 = handled, 0 = nothing
 * arrived, <0 = the pipe is dead: close and reopen. */
int  cplink_pump(cplink_t *lk);

/* Safe from any thread at any time; -1 when the link is down. */
int  cplink_send_touch(cplink_t *lk, int action, int x, int y);      /* x, y: 0..10000 */
int  cplink_send_command(cplink_t *lk, DWORD value);
int  cplink_send_heartbeat(cplink_t *lk);
int  cplink_connect(cplink_t *lk, int pair);     /* 0 = look for the known phone, 1 = open for a new one */
void cplink_wired(cplink_t *lk, int on);         /* 1 = break off the wireless connection and wait for the cable, 0 = wireless again */
void cplink_set_night(cplink_t *lk, int on);     /* remembered; goes out now or with the next session */
int  cplink_send_mic(cplink_t *lk, const void *pcm, int len, int rate);   /* 16-bit mono, at most 1280 bytes */
int  cplink_send_gnss(cplink_t *lk, const char *nmea, int len);           /* CarPlay sessions only; len 0 = no position any more */
int  cplink_send_file(cplink_t *lk, const char *name, const void *data, int len);  /* CP_SENDFILE */

#endif /* CPLINK_H */
