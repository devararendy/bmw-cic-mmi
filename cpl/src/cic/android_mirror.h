/*
 * An Android phone's screen and sound over its USB debugging (ADB), with the server part of scrcpy
 * (https://github.com/Genymobile/scrcpy, Apache-2.0) running on the phone, and the iDrive controller's keys the other
 * way. Knows nothing of the DSP or the screen: cicplay.c's android session has those.
 */
#ifndef CIC_ANDROID_MIRROR_H
#define CIC_ANDROID_MIRROR_H

#include <stddef.h>
#include <stdint.h>

#include "adb.h"

#define SCRCPY_VERSION "5.1" /* the server refuses a client of another version */

enum amirror_step {
    AMIRROR_WAIT_PHONE,   /* no phone with USB debugging yet */
    AMIRROR_KEY,          /* making our key, once */
    AMIRROR_CONNECTING,
    AMIRROR_ALLOW,        /* the phone asks its user */
    AMIRROR_STARTING,
    AMIRROR_RUNNING
};

enum amirror_end {
    AMIRROR_GOING = 0,
    AMIRROR_END_NO_PHONE,
    AMIRROR_END_USB,          /* found, but USB or ADB did not work */
    AMIRROR_END_NOT_ALLOWED,
    AMIRROR_END_NO_SERVER,    /* our copy of the server is missing */
    AMIRROR_END_SERVER,       /* the server did not start on the phone, or stopped */
    AMIRROR_END_FORMAT,       /* a picture the DSP must not be given */
    AMIRROR_END_LOST          /* it ran, and the phone went away */
};

/* android.txt: key=value a line, # comments. */
struct amirror_opts {
    int phone_screen;         /* display=phone: the phone's own screen; else a display of its own for the car */
    int width, height, dpi;   /* of that display */
    int fps, bitrate;
    int audio;
    int cursor;               /* the controller pushed sideways moves a cursor (Android 15), else arrow keys */
    int panel_off;            /* the phone's own panel goes dark, the phone stays awake and unlocked */
    char app[96];             /* the package started on the display, or "" for the launcher */
};
void amirror_opts_read(const char *path, struct amirror_opts *o); /* the defaults for what is missing or wrong */

struct amirror_cfg {
    struct amirror_opts opts;
    const char *server_file;  /* scrcpy-server on our side */
    const char *key_file;
    /* Waits for the phone and opens its ADB interface: 0, 1 none until the deadline or cancelled, -1 failed. */
    int (*open)(struct adb_usb *usb, int64_t deadline_ms, int (*cancelled)(void));
    int (*cancelled)(void);
    /* All from the session's one thread. */
    void (*step)(void *user, enum amirror_step step);
    void (*config)(void *user, const uint8_t *avcc, size_t len);  /* only when it changed */
    void (*frame)(void *user, const uint8_t *data, size_t len);   /* one access unit, 4-byte NAL lengths */
    void (*audio_open)(void *user, int rate, int channels);       /* AAC-LC */
    void (*audio)(void *user, const uint8_t *au, size_t len);
    void *user;
};

struct amirror;
struct amirror *amirror_start(const struct amirror_cfg *cfg);
enum amirror_end amirror_ended(const struct amirror *m);
/* Ends it and waits for its thread; no callback after it. */
void amirror_stop(struct amirror *m);

/* From any thread; return at once. 0, or -1 (not running, queue full). */
int amirror_key(struct amirror *m, int android_keycode, int down, int shift);
/* The cursor: shown by the first tilt (x, y: -1..1, held until 0, 0), gone when unused for a while. -1: no cursor (here,
 * or now): the caller sends keys instead. */
int amirror_tilt(struct amirror *m, int x, int y);
int amirror_click(struct amirror *m, int down);
int amirror_scroll(struct amirror *m, int down); /* a step down (1) or up (-1) */
int amirror_key_frame(struct amirror *m); /* a new IDR, please: the phone starts its encoder again */

#endif
