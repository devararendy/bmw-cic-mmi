/*
 * The CIC's own IP camera transport, end to end without a car or a phone: cpl/src/cic/ipcam.c, usb_rndis_qnx.c (over
 * fake_usbdi.h), cp_net_eth.c and cpl's lwIP port and options, against a phone in a second process: lwIP again, a DHCP
 * server and an RTSP server that plays a recording. As on Android, the phone's TCP checksums are wrong.
 *
 * cic_test <scenario> <recording.h264>; `make test` runs them all. Not covered: the real io-usb, the DSP, the HMI.
 */
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "lwip/sockets.h"
#include "fake_usbdi.h"

#include "cp_log.h"
#include "dsp_h264.h"
#include "net/cp_dhcpd.h"
#include "net/cp_net_eth.h"
#include "usb_rndis_qnx.h"

int socketpair(int, int, int, int *); /* <sys/socket.h> would clash with lwIP's */

static const char *g_scn;
static int is(const char *s) { return strcmp(g_scn, s) == 0; }
static long long ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }

static int all(int fd, void *p, size_t n, int wr)
{
    size_t at = 0;
    while (at < n) {
        ssize_t k = wr ? write(fd, (char *)p + at, n - at) : read(fd, (char *)p + at, n - at);
        if (k <= 0) return -1;
        at += (size_t)k;
    }
    return 0;
}
static void le32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* ---------------- recording ---------------- */
static uint8_t *g_rec; static size_t g_rec_len;
struct nal { const uint8_t *p; size_t n; };
static struct nal g_nal[20000]; static int g_nals; static struct nal g_sps, g_pps;

static void load(const char *path)
{
    FILE *f = fopen(path, "rb");
    size_t i, s = 0; int open = 0;
    if (!f) { perror(path); exit(2); }
    fseek(f, 0, SEEK_END); g_rec_len = ftell(f); rewind(f);
    g_rec = malloc(g_rec_len); if (fread(g_rec, 1, g_rec_len, f) != g_rec_len) exit(2); fclose(f);
    for (i = 0; i + 4 <= g_rec_len + 4 && g_nals < 20000; i++) {
        int end = i >= g_rec_len, sc = !end && i + 3 <= g_rec_len && !memcmp(g_rec + i, "\0\0\1", 3);
        if (!sc && !end) continue;
        if (open) {
            struct nal n = {g_rec + s, i - s};
            int t = n.p[0] & 31;
            while (n.n && !n.p[n.n - 1]) n.n--; /* the first 0 of a 4-byte start code */
            if (!n.n) { s = i + 3; i += 2; if (end) break; continue; } /* MAVVision's doubled start codes */
            if (t == 7) { if (!g_sps.p) g_sps = n; } else if (t == 8) { if (!g_pps.p) g_pps = n; } else g_nal[g_nals++] = n;
        }
        if (end) break;
        s = i + 3; open = 1; i += 2;
    }
}

/* An SPS of a 1280x720 Main stream: too big for the DSP. */
static uint8_t g_big[32]; static unsigned g_bit;
static void u(unsigned v, int n) { while (n--) { if (v >> n & 1) g_big[g_bit / 8] |= 0x80 >> g_bit % 8; g_bit++; } }
static void ue(unsigned v) { int n = 0; v++; while (v >> (n + 1)) n++; u(0, n); u(v, n + 1); }
static struct nal big_sps(void)
{
    struct nal n;
    u(0x67, 8); u(77, 8); u(0, 8); u(31, 8);
    ue(0); ue(0); ue(2); ue(1); u(0, 1); ue(79); ue(44); u(1, 1); u(1, 1); u(0, 1); u(0, 1); u(1, 1);
    n.p = g_big; n.n = (g_bit + 7) / 8;
    return n;
}

/* ---------------- the phone (second process) ---------------- */
static int p_fd;
static pthread_mutex_t p_mx = PTHREAD_MUTEX_INITIALIZER;
static struct cp_net_eth *p_net;

static int p_tx(void *user, const uint8_t *f, size_t n)
{
    uint8_t b[4 + 44 + 1600]; (void)user;
    memset(b, 0, 48);
    le32(b, 44 + n); le32(b + 4, 1); le32(b + 8, 44 + n); le32(b + 12, 36); le32(b + 16, n);
    memcpy(b + 48, f, n);
    if (n > 54 && f[12] == 8 && f[13] == 0 && f[23] == 6) b[48 + 14 + (f[14] & 15) * 4 + 16] ^= 0x5a; /* TCP checksum */
    pthread_mutex_lock(&p_mx); all(p_fd, b, 48 + n, 1); pthread_mutex_unlock(&p_mx);
    return 0;
}
static void *p_rx(void *a)
{
    uint8_t h[4], b[4096]; (void)a;
    while (all(p_fd, h, 4, 0) == 0 && rd32(h) <= sizeof b && all(p_fd, b, rd32(h), 0) == 0)
        if (rd32(h) > 44) cp_net_eth_rx(p_net, b + 44, rd32(h) - 44);
    _exit(0);
}
static void b64(char *o, struct nal n)
{
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t i;
    for (i = 0; i < n.n; i += 3) {
        unsigned v = n.p[i] << 16 | (i + 1 < n.n ? n.p[i + 1] << 8 : 0) | (i + 2 < n.n ? n.p[i + 2] : 0);
        *o++ = t[v >> 18]; *o++ = t[v >> 12 & 63]; *o++ = i + 1 < n.n ? t[v >> 6 & 63] : '='; *o++ = i + 2 < n.n ? t[v & 63] : '=';
    }
    *o = 0;
}
static uint16_t p_seq;
static int rtp(int fd, const uint8_t *h, size_t hn, const uint8_t *d, size_t n, int mark, uint32_t ts)
{
    uint8_t b[4 + 12 + 2 + 1400]; size_t len = 12 + hn + n;
    b[0] = '$'; b[1] = 0; b[2] = len >> 8; b[3] = len;
    b[4] = 0x80; b[5] = 96 | (mark ? 0x80 : 0); b[6] = p_seq >> 8; b[7] = p_seq; p_seq++;
    b[8] = ts >> 24; b[9] = ts >> 16; b[10] = ts >> 8; b[11] = ts; memset(b + 12, 7, 4);
    memcpy(b + 16, h, hn); memcpy(b + 16 + hn, d, n);
    return lwip_send(fd, b, 4 + len, 0) == (ssize_t)(4 + len) ? 0 : -1;
}
static void play(int fd)
{
    int i; uint32_t ts = 0; long long t0 = ms();
    for (i = 0; i < g_nals; i++, ts += 3000) {
        const uint8_t *p = g_nal[i].p + 1; size_t left = g_nal[i].n - 1; uint8_t h = g_nal[i].p[0];
        if (is("stall") && ms() - t0 > 2000) { sleep(60); return; }
        if (i && (h & 31) == 5) { /* the parameter sets again, with start codes in the STAP-A's NALs, as MAVVision does */
            uint8_t st = 24, b[600]; size_t k = 0; struct nal q[2]; int j; q[0] = g_sps; q[1] = g_pps;
            for (j = 0; j < 2; j++) { b[k++] = 0; b[k++] = q[j].n + 4; memcpy(b + k, "\0\0\0\1", 4); memcpy(b + k + 4, q[j].p, q[j].n); k += 4 + q[j].n; }
            if (rtp(fd, &st, 1, b, k, 0, ts)) return;
        }
        if (left < 1390) { if (rtp(fd, &h, 1, p, left, 1, ts)) return; }
        else {
            int first = 1;
            while (left) {
                size_t k = left < 1390 ? left : 1390;
                uint8_t fu[2] = {(h & 0xe0) | 28, (h & 31) | (first ? 0x80 : 0) | (k == left ? 0x40 : 0)};
                if (rtp(fd, fu, 2, p, k, k == left, ts)) return;
                p += k; left -= k; first = 0;
            }
        }
        usleep(20000);
    }
}
static void phone(int fd)
{
    struct cp_net_eth_cfg c; struct cp_dhcpd_cfg d; pthread_t t; struct sockaddr_in a; int ls, on = 1;
    memset(&c, 0, sizeof c); memset(&d, 0, sizeof d); memset(&a, 0, sizeof a);
    p_fd = fd; cp_log_threshold = CP_LOG_ERROR;
    memcpy(c.mac, "\x02\x11\x22\x33\x44\x55", 6); memcpy(c.ipv4, "\xc0\xa8\xec\x04", 4); memcpy(c.netmask, "\xff\xff\xff\0", 4);
    c.tx = p_tx; p_net = cp_net_eth_start(&c);
    memcpy(d.server_ip, c.ipv4, 4); memcpy(d.client_ip, "\xc0\xa8\xec\xc8", 4); memcpy(d.netmask, c.netmask, 4);
    if (!is("nodhcp")) cp_dhcpd_start(cp_net_eth_netif(p_net), &d);
    pthread_create(&t, NULL, p_rx, NULL);
    if (is("late")) sleep(5);
    ls = lwip_socket(AF_INET, SOCK_STREAM, 0);
    a.sin_family = AF_INET; a.sin_port = lwip_htons(8554);
    lwip_setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    lwip_bind(ls, (struct sockaddr *)&a, sizeof a); lwip_listen(ls, 2);
    for (;;) {
        int s = lwip_accept(ls, NULL, NULL), n, playing = 0; char q[4096];
        if (s < 0) continue;
        while (!playing && (n = (int)lwip_recv(s, q, sizeof q - 1, 0)) > 0) {
            char r[2048], sdp[1024] = "", b1[256], b2[128]; char *cs; int seq;
            q[n] = 0; cs = strstr(q, "CSeq:"); seq = cs ? atoi(cs + 5) : 0;
            if (!strncmp(q, "DESCRIBE", 8)) {
                b64(b1, is("format") ? big_sps() : g_sps); b64(b2, g_pps);
                snprintf(sdp, sizeof sdp, "v=0\r\nm=video 0 RTP/AVP 96\r\na=rtpmap:96 H264/90000\r\na=fmtp:96 packetization-mode=1;"
                         "sprop-parameter-sets=%s,%s\r\na=control:streamid=1\r\n", b1, b2);
            }
            playing = !strncmp(q, "PLAY", 4);
            snprintf(r, sizeof r, "RTSP/1.0 200 OK\r\nCSeq: %d\r\n%sContent-Length: %u\r\n\r\n%s", seq,
                     !strncmp(q, "SETUP", 5) ? "Session: 42\r\nTransport: RTP/AVP/TCP;unicast;interleaved=0-1\r\n" : "",
                     (unsigned)strlen(sdp), sdp);
            lwip_send(s, r, strlen(r), 0);
        }
        if (playing) play(s);
        lwip_close(s);
    }
}

/* ---------------- fake io-usb ---------------- */
struct usbd_device { int data; };
struct usbd_pipe { int kind; /* 0 control, 1 IN, 2 OUT */ };
struct usbd_urb { _uint32 dir, len, st, got; void *buf; int req; };
static int u_fd, u_open; /* every object handed out and not given back */
static usbd_funcs_t *u_funcs; static volatile int u_gone, u_abort;
static uint8_t u_resp[128]; static size_t u_resp_len; static int u_stall;
static usbd_device_instance_t u_inst[3] = { /* as a Redmi Note 8: RNDIS control, RNDIS data, and adb */
    {0, 3, 0, {0x05c6, 0x8104, 0xe0, 1, 3}, 1, 0, 0}, {0, 3, 0, {0x05c6, 0x8104, 0x0a, 0, 0}, 1, 1, 0},
    {0, 3, 0, {0x05c6, 0x8104, 0xff, 0x42, 1}, 1, 2, 0}};

static void *u_insert(void *a) { int i; (void)a; usleep(300000); for (i = 0; i < 3; i++) u_funcs->insertion(NULL, &u_inst[i]); return NULL; }
int usbd_connect(usbd_connect_parm_t *p, struct usbd_connection **c)
{
    static int x; pthread_t t; u_funcs = p->funcs; *c = (void *)&x; u_open++;
    if (!is("cancel")) { pthread_create(&t, NULL, u_insert, NULL); pthread_detach(t); }
    return EOK;
}
int usbd_disconnect(struct usbd_connection *c) { (void)c; u_open--; return EOK; }
int usbd_attach(struct usbd_connection *c, usbd_device_instance_t *i, size_t n, struct usbd_device **d)
{ (void)c; (void)n; *d = calloc(1, sizeof **d); (*d)->data = i->iface == 1; u_open++; return EOK; }
int usbd_detach(struct usbd_device *d) { free(d); u_open--; return EOK; }
usbd_device_descriptor_t *usbd_device_descriptor(struct usbd_device *d, struct usbd_desc_node **n)
{ static usbd_descriptors_t x; (void)d; (void)n; return &x.device; }
usbd_interface_descriptor_t *usbd_interface_descriptor(struct usbd_device *d, _uint8 c, _uint8 i, _uint8 a, struct usbd_desc_node **n)
{ static usbd_interface_descriptor_t x; (void)c; (void)a; (void)n; return d->data && i == 1 ? &x : NULL; }
usbd_descriptors_t *usbd_parse_descriptors(struct usbd_device *d, struct usbd_desc_node *r, _uint8 t, int i, struct usbd_desc_node **n)
{ static usbd_descriptors_t e[2] = {{{0x81, 2, 512}}, {{0x01, 2, 512}}}; (void)d; (void)r; (void)t; (void)n; return i < 2 ? &e[i] : NULL; }
int usbd_open_pipe(struct usbd_device *d, usbd_descriptors_t *e, struct usbd_pipe **p)
{ *p = calloc(1, sizeof **p); (*p)->kind = !d->data ? 0 : e->endpoint.bEndpointAddress & 0x80 ? 1 : 2; u_open++; return EOK; }
int usbd_close_pipe(struct usbd_pipe *p) { free(p); u_open--; return EOK; }
int usbd_abort_pipe(struct usbd_pipe *p) { if (p->kind == 1) u_abort = 1; return EOK; }
struct usbd_urb *usbd_alloc_urb(struct usbd_urb *x) { (void)x; u_open++; return calloc(1, sizeof *x); }
struct usbd_urb *usbd_free_urb(struct usbd_urb *x) { free(x); u_open--; return NULL; }
void *usbd_alloc(size_t n) { u_open++; return malloc(n); }
void usbd_free(void *p) { u_open--; free(p); }
int usbd_setup_bulk(struct usbd_urb *x, _uint32 d, void *b, _uint32 n) { x->dir = d; x->buf = b; x->len = n; return EOK; }
int usbd_setup_vendor(struct usbd_urb *x, _uint32 d, _uint16 req, _uint16 rt, _uint16 v, _uint16 i, void *b, _uint32 n)
{ if (rt != 0x21 || v || i) { fprintf(stderr, "bad control request\n"); exit(3); } x->req = req; return usbd_setup_bulk(x, d, b, n); }
int usbd_urb_status(struct usbd_urb *x, _uint32 *s, _uint32 *n) { *s = x->st; *n = x->got; return EOK; }

static void control(struct usbd_urb *x)
{
    uint8_t *m = x->buf, *r = u_resp; uint32_t oid;
    x->st = USBD_STATUS_CMP; x->got = x->len;
    if (x->req == 0) {
        memset(r, 0, sizeof u_resp); le32(r, rd32(m) | 0x80000000u); le32(r + 8, rd32(m + 8)); u_stall = 2;
        if (rd32(m) == 2) { le32(r + 16, 1); le32(r + 32, 15); le32(r + 36, 23700); u_resp_len = 52; }
        else if (rd32(m) == 4) {
            oid = rd32(m + 12); le32(r + 20, 16); u_resp_len = 24 + (oid == 0x01010101 ? 6 : 4);
            le32(r + 16, oid == 0x01010101 ? 6 : 4);
            if (oid == 0x01010101) memcpy(r + 24, "\x02\x11\x22\x33\x44\x55", 6); else le32(r + 24, 1500);
        } else u_resp_len = 16;
        le32(r + 4, (uint32_t)u_resp_len);
    } else if (u_stall) { u_stall--; x->st = 0x02000000u; x->got = 0; }
    else { memcpy(m, r, u_resp_len); x->got = (_uint32)u_resp_len; }
}
struct in { struct usbd_urb *x; struct usbd_pipe *p; usbd_cb cb; void *h; };
static void *u_in(void *a) /* one bulk IN: all the messages that are there, up to its size */
{
    struct in q = *(struct in *)a; uint8_t *b = q.x->buf; size_t n = 0;
    free(a); q.x->st = USBD_STATUS_CMP;
    for (;;) {
        struct pollfd p; uint8_t h[4]; int k; static uint32_t next;
        if (u_gone || u_abort) { q.x->st = 0x02000000u; break; }
        p.fd = u_fd; p.events = POLLIN;
        if (!next) { k = (poll)(&p, 1, n ? 0 : 20); if (k <= 0) { if (n) break; continue; } if (all(u_fd, h, 4, 0)) { u_gone = 1; continue; } next = rd32(h); }
        if (n + next > q.x->len) break;
        all(u_fd, b + n, next, 0); n += next; next = 0;
    }
    q.x->got = (_uint32)n; q.cb(q.x, q.p, q.h);
    return NULL;
}
int usbd_io(struct usbd_urb *x, struct usbd_pipe *p, usbd_cb cb, void *h, _uint32 t)
{
    (void)t;
    if (p->kind == 0) { if (u_gone) return 5; control(x); return EOK; }
    if (p->kind == 1) { struct in *q = malloc(sizeof *q); pthread_t th; q->x = x; q->p = p; q->cb = cb; q->h = h;
        pthread_create(&th, NULL, u_in, q); pthread_detach(th); return EOK; }
    if (u_gone) return 5;
    if (x->len) { uint8_t l[4]; le32(l, x->len); all(u_fd, l, 4, 1); all(u_fd, x->buf, x->len, 1); }
    x->st = USBD_STATUS_CMP; x->got = x->len; cb(x, p, h);
    return EOK;
}

/* ---------------- the CIC ---------------- */
static volatile int g_cancel, g_configs, g_frames, g_wrong, g_step = -1, g_at = -1; static long long g_last;
static int cancelled(void) { return g_cancel; }
static void on_step(void *a, enum ipcam_step s) { (void)a; g_step = s; }
static void on_config(void *a, const uint8_t *d, size_t n)
{ (void)a; g_configs++; if (n != g_sps.n + g_pps.n + 11 || memcmp(d + 8, g_sps.p, g_sps.n)) g_wrong++; }
static void on_frame(void *a, const uint8_t *d, size_t n)
{
    size_t k = (size_t)d[0] << 24 | d[1] << 16 | d[2] << 8 | d[3]; int i; (void)a;
    if (g_at < 0) { for (i = 0; i < g_nals && (g_nal[i].p[0] & 31) != 5; i++) {} g_at = i; } /* the first IDR */
    if (!g_configs || g_at >= g_nals || k != n - 4 || k != g_nal[g_at].n || memcmp(d + 4, g_nal[g_at].p, k)) g_wrong++;
    g_at++; g_frames++; g_last = ms();
}
int main(int ac, char **av)
{
    static const struct { const char *n; int end, frames, min_ms, max_ms; } T[] = {
        {"play", IPCAM_RUNNING, 100, 0, 6000}, {"late", IPCAM_RUNNING, 60, 0, 12000},
        {"unplug", IPCAM_END_LOST, 50, 0, 6500}, {"stall", IPCAM_END_LOST, 50, 4000, 9000},
        {"format", IPCAM_END_FORMAT, 0, 0, 5000}, {"cavlc", IPCAM_END_FORMAT, 0, 0, 5000}, {"nodhcp", IPCAM_END_NO_ADDRESS, 0, 14000, 18000},
        {"cancel", IPCAM_RUNNING, 0, 0, 1500}};
    unsigned i; int sv[2], f, ok; pid_t pid; long long t0, t1; struct ipcam_cfg c; struct ipcam *cam; enum ipcam_end e;
    if (ac != 3) return 2;
    g_scn = av[1]; load(av[2]);
    for (i = 0; i < sizeof T / sizeof T[0] && !is(T[i].n); i++) {}
    if (i == sizeof T / sizeof T[0] || socketpair(1 /* AF_UNIX */, 1 /* SOCK_STREAM */, 0, sv)) return 2;
    signal(SIGPIPE, SIG_IGN);
    if (!(pid = fork())) { close(sv[0]); phone(sv[1]); }
    close(sv[1]); u_fd = sv[0];
    cp_log_threshold = getenv("V") ? CP_LOG_DEBUG : CP_LOG_OFF;
    memset(&c, 0, sizeof c);
    c.url = "rtsp://{gw}:8554/live"; c.open = cp_rndis_qnx_open; c.cancelled = cancelled;
    c.step = on_step; c.config = on_config; c.frame = on_frame;
    t0 = ms(); cam = ipcam_start(&c);
    while (!(e = ipcam_ended(cam)) && ms() - t0 < T[i].max_ms) {
        usleep(10000);
        if (is("unplug") && ms() - t0 > 3000 && !u_gone) { u_gone = 1; for (f = 0; f < 3; f++) u_funcs->removal(NULL, &u_inst[f]); }
        if (is("cancel") && ms() - t0 > 1000) g_cancel = 1;
    }
    t1 = ms() - t0; g_cancel = 1; { long long s = ms(); ipcam_stop(cam); s = ms() - s; f = g_frames; usleep(300000);
    if (is("cancel")) e = IPCAM_RUNNING;
    ok = (int)e == T[i].end && f >= T[i].frames && !g_wrong && t1 >= T[i].min_ms && f == g_frames && !u_open && s < 2500 &&
         (f == 0 || g_configs == 1);
    printf("%s %-7s end %d after %lld ms, %d pictures (%d wrong), %d config, stop %lld ms, USB objects left %d\n", ok ? "ok  " : "FAIL",
           g_scn, (int)e, t1, f, g_wrong, g_configs, s, u_open); }
    kill(pid, SIGKILL); waitpid(pid, NULL, 0);
    return !ok;
}
