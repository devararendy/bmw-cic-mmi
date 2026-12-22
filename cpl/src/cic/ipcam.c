/*
 * The IP camera's transport (ipcam.h). Threads: the camera's own (USB, DHCP,
 * RTSP, the callbacks), a USB reader (frames into lwIP) and a USB writer
 * (lwIP hands frames out under its core lock, where USB must not be waited
 * for).
 *
 * A picture that stops is never left standing: a camera that shows an old
 * picture is worse than none, so the session ends and the CIC's own screen
 * comes back.
 */
#include "ipcam.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* lwIP's socket header only, never the system's (ap_net_lwip.c). */
#include "lwip/sockets.h"

#include "cp_log.h"
#include "dsp_h264.h"
#include "net/cp_net_eth.h"
#include "rtsp/rtsp_client.h"

#define TAG "ipcam"

#define PHONE_WAIT_MS 30000    /* for a tethering phone */
#define RNDIS_TRIES 3
#define DHCP_WAIT_MS 15000
#define CAMERA_WAIT_MS 45000   /* for the first picture: the camera may still be starting */
#define CONNECT_MS 4000        /* one TCP connect */
#define FIRST_PICTURE_MS 12000 /* one RTSP attempt: a camera's IDR may be several seconds away */
#define RETRY_MS 1500
#define STALL_MS 3000          /* no picture for this long: the camera is lost */

/* The DM642's limits (video_dsp.c) and the 480 lines of the surface. */
#define MAX_WIDTH 1280u
#define MAX_HEIGHT 480u
#define MAX_MBS 2400u

#define TXQ 64
#define TX_FRAME 1518
#define RX_FRAMES 32

struct ipcam {
    struct ipcam_cfg cfg;
    pthread_t thread;
    volatile int stop;
    volatile enum ipcam_end ended;

    struct ipcam_dev dev;
    struct rndis rndis;
    struct cp_net_eth *net;
    volatile int link_down;    /* bulk IN failed: the phone is gone */

    pthread_t rx_thread, tx_thread;
    int rx_running, tx_running;
    volatile int rx_stop;
    uint8_t rx_buf[IPCAM_BULK_IN];
    const uint8_t *rx_frame[RX_FRAMES];
    size_t rx_len[RX_FRAMES];
    size_t rx_n;

    pthread_mutex_t tx_lock;
    pthread_cond_t tx_cond;
    int tx_stop;
    unsigned tx_head, tx_tail;
    unsigned long tx_dropped, tx_failed;
    size_t tx_len[TXQ];
    uint8_t tx_frame[TXQ][TX_FRAME];

    struct rtsp_client rtsp;
    int fd;
    int have_params, params_new; /* sps/pps below; not given to config yet */
    uint8_t sps[RTSP_PARAM_CAP], pps[RTSP_PARAM_CAP];
    size_t sps_len, pps_len;
    int bad_format;
    int played;                  /* a picture went out in this session */
    long long last_au_ms;
    uint8_t rcv[32 * 1024];
};

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void sleep_ms(int ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static int stopping(const struct ipcam *c)
{
    return c->stop || (c->cfg.cancelled && c->cfg.cancelled());
}

/* Sleeps up to ms. 0, or -1 if it is over: stopped, or the phone gone. */
static int pause_ms(const struct ipcam *c, int ms)
{
    while (ms > 0 && !stopping(c) && !c->link_down) {
        sleep_ms(ms < 100 ? ms : 100);
        ms -= 100;
    }
    return stopping(c) || c->link_down ? -1 : 0;
}

static void step(struct ipcam *c, enum ipcam_step s)
{
    if (c->cfg.step)
        c->cfg.step(c->cfg.user, s);
}

/* ---------------- cameras.txt ---------------- */

int ipcam_read_list(const char *path, char *name, size_t name_cap, char *url, size_t url_cap)
{
    char line[384];
    int found = 0;
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    while (!found && fgets(line, sizeof(line), f)) {
        char *p = line, *u, *e;
        size_t n;
        if ((unsigned char)p[0] == 0xef && (unsigned char)p[1] == 0xbb && (unsigned char)p[2] == 0xbf)
            p += 3; /* a BOM, from Windows' Notepad */
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '#' || !(u = strstr(p, "rtsp://")))
            continue;
        for (e = u; *e && *e != ' ' && *e != '\t' && *e != '\r' && *e != '\n'; e++)
            ;
        *e = 0;
        n = (size_t)(u - p);
        while (n && (p[n - 1] == ' ' || p[n - 1] == '\t'))
            n--;
        if ((size_t)(e - u) >= url_cap || e == u + 7)
            continue;
        memcpy(url, u, (size_t)(e - u) + 1);
        if (n >= name_cap)
            n = name_cap - 1;
        memcpy(name, p, n);
        name[n] = 0;
        found = 1;
    }
    fclose(f);
    return found;
}

/* {gw} -> the phone's address. -1 if it does not fit. */
static int expand_url(const char *in, const uint8_t gw[4], char *out, size_t cap)
{
    const char *g = strstr(in, "{gw}");
    int n;
    if (g)
        n = snprintf(out, cap, "%.*s%u.%u.%u.%u%s", (int)(g - in), in, gw[0], gw[1], gw[2], gw[3], g + 4);
    else
        n = snprintf(out, cap, "%s", in);
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

/* ---------------- USB <-> lwIP ---------------- */

/* lwIP's, under its core lock. */
static int net_tx(void *user, const uint8_t *frame, size_t len)
{
    struct ipcam *c = user;
    int rc = -1;
    if (len > TX_FRAME)
        return -1;
    pthread_mutex_lock(&c->tx_lock);
    if (c->tx_head - c->tx_tail < TXQ) {
        unsigned i = c->tx_head % TXQ;
        memcpy(c->tx_frame[i], frame, len);
        c->tx_len[i] = len;
        c->tx_head++;
        pthread_cond_signal(&c->tx_cond);
        rc = 0;
    } else {
        c->tx_dropped++;
    }
    pthread_mutex_unlock(&c->tx_lock);
    return rc;
}

static void *tx_main(void *arg)
{
    struct ipcam *c = arg;
    pthread_mutex_lock(&c->tx_lock);
    for (;;) {
        unsigned i;
        while (c->tx_head == c->tx_tail && !c->tx_stop)
            pthread_cond_wait(&c->tx_cond, &c->tx_lock);
        if (c->tx_head == c->tx_tail)
            break; /* stopped, and all of it sent */
        i = c->tx_tail % TXQ;
        pthread_mutex_unlock(&c->tx_lock); /* slot i stays ours until tx_tail moves */
        if (c->link_down || rndis_send(&c->rndis, c->tx_frame[i], c->tx_len[i]) != 0)
            c->tx_failed++;
        pthread_mutex_lock(&c->tx_lock);
        c->tx_tail++;
    }
    pthread_mutex_unlock(&c->tx_lock);
    return NULL;
}

static void rx_deliver(struct ipcam *c)
{
    if (c->rx_n)
        cp_net_eth_rx_batch(c->net, c->rx_frame, c->rx_len, c->rx_n);
    c->rx_n = 0;
}

static void rx_one(void *arg, const uint8_t *frame, size_t len)
{
    struct ipcam *c = arg;
    c->rx_frame[c->rx_n] = frame;
    c->rx_len[c->rx_n] = len;
    if (++c->rx_n == RX_FRAMES)
        rx_deliver(c);
}

static void *rx_main(void *arg)
{
    struct ipcam *c = arg;
    int errors = 0;
    while (!c->rx_stop) {
        int n = c->dev.bulk_in(c->dev.ctx, c->rx_buf, sizeof(c->rx_buf), 100);
        if (n < 0) {
            if (++errors < 5) { /* a single failed transfer is not the end */
                sleep_ms(20);
                continue;
            }
            LOGW(TAG, "USB reading failed: the phone is gone");
            c->link_down = 1;
            break;
        }
        if (n == 0)
            continue;
        errors = 0;
        if (rndis_parse_in(c->rx_buf, (size_t)n, rx_one, c) < 0)
            LOGD(TAG, "malformed RNDIS transfer of %d bytes", n);
        rx_deliver(c);
        cp_net_eth_flush_acks(c->net); /* one ACK for the transfer, not lwIP's 250 ms timer */
    }
    return NULL;
}

/* The phone's interface up and with an address. */
static enum ipcam_end net_open(struct ipcam *c, uint8_t gw[4])
{
    struct cp_net_eth_cfg ec;
    uint8_t ip[4];
    long long end;
    int i, rc;

    step(c, IPCAM_WAIT_PHONE);
    rc = c->cfg.open(&c->dev, now_ms() + PHONE_WAIT_MS, c->cfg.cancelled);
    if (rc != 0)
        return (enum ipcam_end)rc;

    step(c, IPCAM_WAIT_ADDRESS);
    for (i = 0; (rc = rndis_open(&c->rndis, &c->dev.usb)) != 0 && i + 1 < RNDIS_TRIES; i++) {
        LOGW(TAG, "RNDIS: %s, trying again", c->rndis.err);
        if (pause_ms(c, 300) != 0)
            break;
    }
    if (rc != 0) {
        LOGE(TAG, "[ipcam.rndis] %s", c->rndis.err);
        return IPCAM_END_USB;
    }
    LOGI(TAG, "RNDIS open: frame %u, up to %u bytes a transfer", (unsigned)c->rndis.max_frame,
         (unsigned)c->rndis.dev_max_xfer);

    if (pthread_create(&c->tx_thread, NULL, tx_main, c) != 0)
        return IPCAM_END_USB;
    c->tx_running = 1;
    memset(&ec, 0, sizeof(ec));
    memcpy(ec.mac, c->rndis.mac, 6);
    ec.tx = net_tx;
    ec.tx_user = c;
    ec.dhcp = 1;
    ec.rx_no_l4_check = 1; /* USB bulk has its own CRC */
    c->net = cp_net_eth_start(&ec);
    if (!c->net)
        return IPCAM_END_USB;
    if (pthread_create(&c->rx_thread, NULL, rx_main, c) != 0)
        return IPCAM_END_USB;
    c->rx_running = 1;

    end = now_ms() + DHCP_WAIT_MS;
    while (!cp_net_eth_dhcp_bound(c->net, ip, gw)) {
        if (now_ms() >= end || pause_ms(c, 100) != 0) {
            LOGE(TAG, "[ipcam.dhcp] no address from the phone");
            return IPCAM_END_NO_ADDRESS;
        }
    }
    LOGI(TAG, "address %u.%u.%u.%u, phone %u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3], gw[0], gw[1], gw[2], gw[3]);
    return IPCAM_RUNNING;
}

static void net_close(struct ipcam *c)
{
    c->rx_stop = 1;
    if (c->rx_running)
        pthread_join(c->rx_thread, NULL);
    if (c->net)
        cp_net_eth_stop(c->net); /* its DHCP release still goes out below */
    pthread_mutex_lock(&c->tx_lock);
    c->tx_stop = 1;
    pthread_cond_signal(&c->tx_cond);
    pthread_mutex_unlock(&c->tx_lock);
    if (c->tx_running)
        pthread_join(c->tx_thread, NULL);
    if (c->dev.close)
        c->dev.close(c->dev.ctx);
    if (c->tx_dropped || c->tx_failed)
        LOGI(TAG, "frames not sent: %lu queue full, %lu USB", c->tx_dropped, c->tx_failed);
}

/* ---------------- RTSP ---------------- */

static int on_send(void *arg, const char *buf, size_t len)
{
    struct ipcam *c = arg;
    return lwip_send(c->fd, buf, len, 0) == (ssize_t)len ? 0 : -1;
}

static void on_log(void *arg, const char *line)
{
    (void)arg;
    LOGI(TAG, "rtsp %s", line);
}

static void on_params(void *arg, const uint8_t *sps, size_t sps_len, const uint8_t *pps, size_t pps_len)
{
    struct ipcam *c = arg;
    memcpy(c->sps, sps, sps_len);
    memcpy(c->pps, pps, pps_len);
    c->sps_len = sps_len;
    c->pps_len = pps_len;
    c->have_params = 1;
    c->params_new = 1;
}

/* A stream past the DSP's limits is not given to it at all. */
static int format_ok(struct ipcam *c)
{
    struct dsp_sps s;
    int cabac = dsp_pps_cabac(c->pps, c->pps_len);
    if (dsp_sps_parse(c->sps, c->sps_len, &s) != 0) {
        LOGE(TAG, "[ipcam.format] SPS not readable");
        return 0;
    }
    LOGI(TAG, "stream: %ux%u, profile %u, %s, %s", s.width, s.height, s.profile_idc,
         s.frame_mbs_only ? "progressive" : "interlaced", cabac == 1 ? "CABAC" : cabac == 0 ? "CAVLC" : "PPS not readable");
    if (s.width_mbs * 16 > MAX_WIDTH || s.height > MAX_HEIGHT || s.width_mbs * s.height_mbs > MAX_MBS ||
        (s.profile_idc != 77 && s.profile_idc != 100) || s.chroma_format_idc != 1 || s.bit_depth_luma != 8 ||
        s.bit_depth_chroma != 8 || !s.frame_mbs_only) {
        LOGE(TAG, "[ipcam.format] not for the DSP: at most %ux%u and %u macroblocks, H.264 Main or High, "
                  "8-bit 4:2:0 progressive (854x480 is good; use the camera's substream)",
             MAX_WIDTH, MAX_HEIGHT, MAX_MBS);
        return 0;
    }
    if (cabac != 1) { /* c64avc refuses such a PPS, then every picture: a black screen for 8 s */
        LOGE(TAG, "[ipcam.format] not for the DSP: it decodes CABAC only; set the camera to H.264 Main or High with CABAC");
        return 0;
    }
    return 1;
}

static void on_au(void *arg, const uint8_t *data, size_t len, int idr, uint32_t ts)
{
    struct ipcam *c = arg;
    (void)ts;
    if (c->bad_format || !c->have_params)
        return;
    if (c->params_new && idr) {
        uint8_t avcc[2 * RTSP_PARAM_CAP + 16];
        size_t n;
        if (!format_ok(c)) {
            c->bad_format = 1;
            return;
        }
        n = dsp_avcc_build(c->sps, c->sps_len, c->pps, c->pps_len, avcc, sizeof(avcc));
        if (!n)
            return;
        c->cfg.config(c->cfg.user, avcc, n);
        c->params_new = 0;
    }
    if (c->params_new)
        return; /* new parameter sets, their IDR not here yet */
    c->last_au_ms = now_ms();
    if (!c->played) {
        c->played = 1;
        step(c, IPCAM_PLAYING);
    }
    c->cfg.frame(c->cfg.user, data, len);
}

/* A TCP connection to the camera, or -1. */
static int tcp_open(struct ipcam *c, const char *url)
{
    struct sockaddr_in sa;
    char host[64];
    struct timeval tv;
    int fd, on = 1, port = rtsp_port(url), err = 0;
    socklen_t elen = sizeof(err);
    long long end = now_ms() + CONNECT_MS;

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = lwip_htons((u16_t)port);
    if (rtsp_host(url, host, sizeof(host)) != 0 || port < 1 || port > 65535 ||
        lwip_inet_pton(AF_INET, host, &sa.sin_addr) != 1)
        return -1;
    fd = lwip_socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    lwip_setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    lwip_fcntl(fd, F_SETFL, O_NONBLOCK);
    if (lwip_connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
        int up = 0;
        if (errno != EINPROGRESS) {
            lwip_close(fd);
            return -1;
        }
        while (!up && now_ms() < end && !stopping(c) && !c->link_down) {
            struct pollfd p;
            p.fd = fd;
            p.events = POLLOUT;
            p.revents = 0;
            up = lwip_poll(&p, 1, 100) > 0;
        }
        if (!up || lwip_getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 || err) {
            lwip_close(fd);
            return -1;
        }
    }
    lwip_fcntl(fd, F_SETFL, 0);
    tv.tv_sec = 0;
    tv.tv_usec = 200000;
    lwip_setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    tv.tv_sec = 2;
    tv.tv_usec = 0;
    lwip_setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return fd;
}

/* One RTSP session, until it ends. */
static void rtsp_run(struct ipcam *c, const char *url)
{
    struct rtsp_cb cb;
    const char *why = "stopped";
    long long limit;

    c->fd = tcp_open(c, url);
    if (c->fd < 0) {
        LOGI(TAG, "no connection to %s", url);
        return;
    }
    memset(&cb, 0, sizeof(cb));
    cb.arg = c;
    cb.send = on_send;
    cb.au = on_au;
    cb.params = on_params;
    cb.log = on_log;
    if (rtsp_init(&c->rtsp, url, &cb) != 0) {
        lwip_close(c->fd);
        return;
    }
    c->rtsp.length4 = 1;
    limit = now_ms() + FIRST_PICTURE_MS;
    if (rtsp_start(&c->rtsp, (uint32_t)now_ms()) == 0) {
        while (!stopping(c)) {
            int n = (int)lwip_recv(c->fd, c->rcv, sizeof(c->rcv), 0);
            long long now = now_ms();
            if (n == 0) {
                why = "the camera closed the connection";
                break;
            }
            if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
                why = "receive error";
                break;
            }
            if (n > 0 && rtsp_input(&c->rtsp, c->rcv, (size_t)n) != 0) {
                why = c->rtsp.err;
                break;
            }
            if (c->link_down) {
                why = "the phone is gone";
                break;
            }
            if (c->bad_format) {
                why = "format";
                break;
            }
            if (c->played ? now - c->last_au_ms > STALL_MS : now > limit) {
                why = "no picture";
                break;
            }
            rtsp_tick(&c->rtsp, (uint32_t)now);
        }
    }
    LOGI(TAG, "RTSP ended: %s; %lu pictures (%lu IDR, %lu dropped), %lu RTP packets, %lu lost", why, c->rtsp.st.aus,
         c->rtsp.st.idrs, c->rtsp.st.dropped_aus, c->rtsp.st.rtp_pkts, c->rtsp.st.lost_pkts);
    rtsp_stop(&c->rtsp);
    lwip_close(c->fd);
}

/* ---------------- the camera's thread ---------------- */

static enum ipcam_end run(struct ipcam *c)
{
    uint8_t gw[4];
    char url[256], host[64];
    long long end;
    enum ipcam_end e = net_open(c, gw);
    if (e != IPCAM_RUNNING)
        return e;
    if (expand_url(c->cfg.url, gw, url, sizeof(url)) != 0 || strchr(url, '@') ||
        rtsp_host(url, host, sizeof(host)) != 0) {
        /* The URL itself is not logged: it may hold a password. */
        LOGE(TAG, "[ipcam.url] not usable (an IPv4 address or {gw}, no user:password@)");
        return IPCAM_END_NO_CAMERA;
    }
    step(c, IPCAM_OPENING);
    end = now_ms() + CAMERA_WAIT_MS;
    while (!stopping(c)) {
        rtsp_run(c, url);
        if (c->bad_format)
            return IPCAM_END_FORMAT;
        if (c->played || c->link_down)
            return IPCAM_END_LOST;
        if (now_ms() >= end)
            return IPCAM_END_NO_CAMERA;
        if (pause_ms(c, RETRY_MS) != 0)
            break;
    }
    return IPCAM_END_LOST;
}

static void *ipcam_main(void *arg)
{
    struct ipcam *c = arg;
    enum ipcam_end e = run(c);
    LOGI(TAG, "ended: %d", (int)e);
    net_close(c);
    c->ended = e;
    return NULL;
}

struct ipcam *ipcam_start(const struct ipcam_cfg *cfg)
{
    struct ipcam *c = calloc(1, sizeof(*c));
    if (!c)
        return NULL;
    c->cfg = *cfg;
    c->fd = -1;
    pthread_mutex_init(&c->tx_lock, NULL);
    pthread_cond_init(&c->tx_cond, NULL);
    if (pthread_create(&c->thread, NULL, ipcam_main, c) != 0) {
        pthread_cond_destroy(&c->tx_cond);
        pthread_mutex_destroy(&c->tx_lock);
        free(c);
        return NULL;
    }
    return c;
}

enum ipcam_end ipcam_ended(const struct ipcam *c)
{
    return c->ended;
}

void ipcam_stop(struct ipcam *c)
{
    if (!c)
        return;
    c->stop = 1;
    pthread_join(c->thread, NULL);
    pthread_cond_destroy(&c->tx_cond);
    pthread_mutex_destroy(&c->tx_lock);
    free(c);
}
