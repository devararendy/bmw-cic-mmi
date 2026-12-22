/*
 * One IP camera (RTSP, H.264) over an Android phone's USB tethering: the USB
 * device -> RNDIS (ipc/src/net/rndis.c) -> an lwIP interface with DHCP
 * (net/cp_net_eth.c) -> RTSP over TCP (ipc/src/rtsp/rtsp_client.c) -> whole
 * access units to the caller. Knows nothing of the DSP or the screen:
 * cicplay.c's camera session has those.
 */
#ifndef CIC_IPCAM_H
#define CIC_IPCAM_H

#include <stddef.h>
#include <stdint.h>

#include "net/rndis.h"

#define IPCAM_BULK_IN 16384 /* one bulk IN transfer: what rndis_open tells the phone it may send */

struct ipcam_dev {
    void *ctx;
    struct rndis_usb usb;
    /* One bulk IN transfer. Its bytes, 0 if none came within timeout_ms, -1 once the phone is gone. */
    int (*bulk_in)(void *ctx, uint8_t *buf, size_t cap, int timeout_ms);
    void (*close)(void *ctx);
};

enum ipcam_step { IPCAM_WAIT_PHONE, IPCAM_WAIT_ADDRESS, IPCAM_OPENING, IPCAM_PLAYING };

/* Why it ended by itself. */
enum ipcam_end {
    IPCAM_RUNNING = 0,
    IPCAM_END_NO_PHONE,    /* no phone with USB tethering on */
    IPCAM_END_USB,         /* found, but USB or RNDIS did not work */
    IPCAM_END_NO_ADDRESS,  /* no DHCP answer */
    IPCAM_END_NO_CAMERA,   /* the camera did not answer, or refused */
    IPCAM_END_FORMAT,      /* a stream the DSP must not be given */
    IPCAM_END_LOST         /* the picture was there and stopped coming */
};

struct ipcam_cfg {
    const char *url;       /* rtsp://<IPv4 or {gw}>[:port]/path; {gw}: the phone's own address */
    int (*open)(struct ipcam_dev *dev, int64_t deadline_ms, int (*cancelled)(void)); /* 0 or IPCAM_END_* */
    int (*cancelled)(void);
    /* All from the camera's thread. */
    void (*step)(void *user, enum ipcam_step step);
    /* The stream's avcC, before the first IDR and whenever it changes, already checked against the DSP's limits. */
    void (*config)(void *user, const uint8_t *avcc, size_t len);
    /* One access unit, 4-byte NAL lengths; the first is an IDR. */
    void (*frame)(void *user, const uint8_t *data, size_t len);
    void *user;
};

struct ipcam;

struct ipcam *ipcam_start(const struct ipcam_cfg *cfg);
/* IPCAM_RUNNING, or why it ended (ipcam_stop is still needed). */
enum ipcam_end ipcam_ended(const struct ipcam *cam);
/* Ends it and waits for its threads; no callback after it. */
void ipcam_stop(struct ipcam *cam);

/* cameras.txt: "name URL" a line, # comments. The first usable line. 1, or 0 if there is none (or no file). */
int ipcam_read_list(const char *path, char *name, size_t name_cap, char *url, size_t url_cap);

#endif
