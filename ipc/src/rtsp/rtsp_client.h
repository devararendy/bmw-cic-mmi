/* RTSP client for one H.264 video stream, RTP interleaved over the RTSP TCP
 * connection (RFC 2326 10.12). Transport-agnostic: the caller connects the
 * TCP socket (lwIP on the CIC, BSD sockets or lwIP on the host bench), feeds
 * every received byte to rtsp_input() and sends what the send callback gives.
 * Whole access units leave in Annex B (00 00 00 01 start codes), or with
 * 4-byte big-endian NAL lengths and slices only if length4 is set, each one
 * complete or not at all: after a lost RTP packet nothing is delivered until
 * the next IDR, so the decoder never sees a broken picture.
 * Pure C99, no allocation. */
#ifndef IPC_RTSP_CLIENT_H
#define IPC_RTSP_CLIENT_H

#include <stddef.h>
#include <stdint.h>

#define RTSP_IN_CAP (256 * 1024)   /* RTSP text or one interleaved RTP packet at a time */
#define RTSP_AU_CAP (512 * 1024)   /* one access unit (an IDR of a few Mbit/s stream fits) */
#define RTSP_PARAM_CAP 256

enum rtsp_state {
    RTSP_IDLE = 0,
    RTSP_OPTIONS,
    RTSP_DESCRIBE,
    RTSP_SETUP,
    RTSP_PLAY,
    RTSP_PLAYING,
    RTSP_FAILED
};

struct rtsp_cb {
    void *arg;
    /* Sends len bytes on the TCP connection. 0 or -1. */
    int (*send)(void *arg, const char *buf, size_t len);
    /* One access unit. idr: it holds an IDR slice. ts: its RTP timestamp (90 kHz). */
    void (*au)(void *arg, const uint8_t *data, size_t len, int idr, uint32_t ts);
    /* Parameter sets from the SDP (sprop-parameter-sets) or in band, each time they change. */
    void (*params)(void *arg, const uint8_t *sps, size_t sps_len, const uint8_t *pps, size_t pps_len);
    /* Optional: one line of progress or error text. */
    void (*log)(void *arg, const char *line);
};

struct rtsp_stats {
    unsigned long rtp_pkts, rtp_bytes, lost_pkts, aus, dropped_aus, idrs;
};

struct rtsp_client {
    struct rtsp_cb cb;
    enum rtsp_state state;
    char url[256];      /* rtsp://host[:port]/path, as configured */
    char base[256];     /* Content-Base, or url */
    char control[256];  /* the video track's absolute URL */
    char session[128];
    int cseq;
    int pt;             /* H.264 payload type from the SDP */
    uint32_t last_send_ms;
    uint32_t keepalive_ms; /* 0: the server announced no session timeout, so nothing is sent while playing */
    char err[128];

    uint8_t in[RTSP_IN_CAP];
    size_t in_len;

    uint8_t sps[RTSP_PARAM_CAP], pps[RTSP_PARAM_CAP];
    size_t sps_len, pps_len;

    uint8_t au[RTSP_AU_CAP];
    size_t au_len;
    size_t nal_at;      /* where the last NAL's 4-byte prefix is in au */
    int length4;        /* set after rtsp_init: 4-byte NAL lengths instead of start codes */
    uint32_t au_ts;
    int au_started, au_bad, au_idr, in_fu;
    uint16_t seq;
    int have_seq, wait_idr;

    struct rtsp_stats st;
};

/* url: rtsp://host[:port]/path. Then connect TCP to rtsp_host()/rtsp_port() and call rtsp_start(). */
int rtsp_init(struct rtsp_client *c, const char *url, const struct rtsp_cb *cb);
int rtsp_host(const char *url, char *host, size_t cap);
int rtsp_port(const char *url);
/* Once the TCP connection is up: sends OPTIONS. */
int rtsp_start(struct rtsp_client *c, uint32_t now_ms);
/* Every received byte, in order. -1 once the session failed (c->err). */
int rtsp_input(struct rtsp_client *c, const uint8_t *data, size_t len);
/* Call every few hundred ms: the session keepalive, if the server announced a timeout. */
void rtsp_tick(struct rtsp_client *c, uint32_t now_ms);
/* Sends TEARDOWN (best effort). */
void rtsp_stop(struct rtsp_client *c);

#endif
