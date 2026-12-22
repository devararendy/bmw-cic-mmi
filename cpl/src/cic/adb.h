/*
 * A small ADB host: one Android phone with USB debugging on, over a USB pipe pair. Only what android_mirror.c needs:
 * the connection with its RSA authorization, a few streams ("shell:", "sync:", "localabstract:"), and pushing a file.
 * Protocol: AOSP packages/modules/adb/protocol.txt and SYNC.TXT.
 *
 * One thread owns a struct adb: every call, and every handler, runs on it.
 */
#ifndef CIC_ADB_H
#define CIC_ADB_H

#include <stddef.h>
#include <stdint.h>

#define ADB_MAX_PAYLOAD (64u * 1024u) /* what the phone may send us in one message */
#define ADB_USB_CHUNK 16384           /* the most one adb_usb.in call asks for */
#define ADB_STREAMS 6

struct adb_usb {
    void *ctx;
    /* One bulk OUT transfer, whole: 0, or -1. zlp: a zero-length packet follows if the length is a multiple of the
     * endpoint's packet size. */
    int (*out)(void *ctx, const uint8_t *data, size_t len, int zlp);
    /* One bulk IN transfer of at most want bytes (a multiple of 512, at most ADB_USB_CHUNK). Its bytes; 0 if none came
     * within timeout_ms (the next call has the same want); -1 once the phone is gone. */
    int (*in)(void *ctx, uint8_t *buf, size_t want, int timeout_ms);
    void (*close)(void *ctx);
};

enum adb_end {
    ADB_OK = 0,
    ADB_CANCELLED,
    ADB_GONE,         /* USB failed or the phone was unplugged */
    ADB_NO_ANSWER,    /* no ADB on the other side */
    ADB_NOT_ALLOWED,  /* nobody accepted the key on the phone */
    ADB_KEY,          /* our own key could not be made or read */
    ADB_REFUSED       /* the phone refused a service or a file */
};

struct adb;

enum adb_event { ADB_EV_OPEN, ADB_EV_DATA, ADB_EV_CLOSED };
typedef void (*adb_handler)(void *user, enum adb_event ev, const uint8_t *data, size_t len);

/* key_file: our RSA key (PEM), made at the first use; the phone remembers it once the user has accepted it.
 * cancelled may be NULL. NULL without memory. */
struct adb *adb_new(const struct adb_usb *usb, const char *key_file, int (*cancelled)(void));
/* Makes or reads the key: slow the first time (a 2048 bit RSA key on the SH4). adb_connect does it too. */
enum adb_end adb_key_prepare(struct adb *a);
/* asking is called once if the phone has to show its "Allow USB debugging?" question; it then has allow_ms. */
enum adb_end adb_connect(struct adb *a, int allow_ms, void (*asking)(void *user), void *user);
/* Handles what comes within timeout_ms, one message at most. ADB_OK also when nothing came. */
enum adb_end adb_poll(struct adb *a, int timeout_ms);
/* Asks for a service; the handler gets ADB_EV_OPEN, or ADB_EV_CLOSED if it was refused. The stream's number, or -1. */
int adb_open(struct adb *a, const char *service, adb_handler h, void *user);
/* 1: sent. 0: the phone has not taken the last one yet, try again after adb_poll. -1: no such open stream, or USB
 * failed. len is at most ADB_MAX_PAYLOAD and the phone's own limit (adb_max_write). */
int adb_write(struct adb *a, int stream, const uint8_t *data, size_t len);
size_t adb_max_write(const struct adb *a);
void adb_close(struct adb *a, int stream); /* no event after it */
/* Puts a file on the phone, unless one of the same size and time stamp is there. */
enum adb_end adb_push(struct adb *a, const char *local, const char *remote, uint32_t mtime);
void adb_free(struct adb *a); /* closes the USB side too */

#endif
