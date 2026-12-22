/* android_mirror.c and adb.c, as on the CIC, against a real phone on a Mac (libusb):
 *   ./mirror_bench <scrcpy-server> <seconds> <out prefix>  [android.txt [stop after s]]
 *   MIRROR_TCP=port ./mirror_bench ...   the same through fake_adbd.py, with the Mac's adb server left running
 * Writes <out>.h264 (Annex B) and <out>.aac (ADTS), and turns the knob meanwhile. `adb kill-server` first: only one
 * host can have the phone's ADB interface. */
#include <arpa/inet.h>
#include <libusb.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "android_mirror.h"

static libusb_context *g_usb;
struct dev { libusb_device_handle *h; int iface; uint8_t in, out; struct libusb_transfer *t; int pending, done; size_t want; uint8_t buf[ADB_USB_CHUNK]; };
static long long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }

static int d_out(void *ctx, const uint8_t *p, size_t n, int zlp)
{
    struct dev *d = ctx; int got = 0;
    if (libusb_bulk_transfer(d->h, d->out, (uint8_t *)p, (int)n, &got, 2000) || got != (int)n) return -1;
    if (zlp && n % 512 == 0) return libusb_bulk_transfer(d->h, d->out, (uint8_t *)p, 0, &got, 500) ? -1 : 0;
    return 0;
}
static void LIBUSB_CALL d_cb(struct libusb_transfer *t) { ((struct dev *)t->user_data)->done = 1; }
/* A transfer that has not come stays queued, as on the CIC. */
static int d_in(void *ctx, uint8_t *buf, size_t want, int ms)
{
    struct dev *d = ctx; long long end = now_ms() + ms;
    if (!d->pending) {
        d->done = 0; d->want = want;
        libusb_fill_bulk_transfer(d->t, d->h, d->in, d->buf, (int)want, d_cb, d, 0);
        if (libusb_submit_transfer(d->t)) return -1;
        d->pending = 1;
    } else if (d->want != want) { fprintf(stderr, "BUG: another want (%zu, %zu)\n", d->want, want); abort(); }
    while (!d->done) {
        long long left = end - now_ms(); struct timeval tv = {0, left > 0 ? (int)left * 1000 : 0};
        libusb_handle_events_timeout_completed(g_usb, &tv, &d->done);
        if (!d->done && left <= 0) return 0;
    }
    d->pending = 0;
    if (d->t->status != LIBUSB_TRANSFER_COMPLETED) return -1;
    memcpy(buf, d->buf, d->t->actual_length);
    return d->t->actual_length;
}
static void d_close(void *ctx)
{
    struct dev *d = ctx;
    if (d->pending) { libusb_cancel_transfer(d->t); while (!d->done) libusb_handle_events_completed(g_usb, &d->done); }
    libusb_free_transfer(d->t); libusb_release_interface(d->h, d->iface); libusb_close(d->h); free(d);
}
/* fake_adbd.py: a USB transfer is a frame with its length before it */
struct tcp { int fd; uint8_t *f; size_t len, at; };
static int rd(int fd, void *p, size_t n) { return recv(fd, p, n, MSG_WAITALL) == (ssize_t)n ? 0 : -1; }
static int t_frame(struct tcp *t, const uint8_t *p, uint32_t n) { return send(t->fd, &n, 4, 0) == 4 && send(t->fd, p, n, 0) == (ssize_t)n ? 0 : -1; }
static int t_out(void *ctx, const uint8_t *p, size_t n, int zlp)
{ struct tcp *t = ctx; if (n > ADB_USB_CHUNK) abort(); if (t_frame(t, p, (uint32_t)n)) return -1; return zlp && n % 512 == 0 ? t_frame(t, p, 0) : 0; }
static int t_in(void *ctx, uint8_t *buf, size_t want, int ms)
{
    struct tcp *t = ctx; size_t n;
    if (want % 512 || want > ADB_USB_CHUNK) abort();
    if (t->at == t->len) {
        struct pollfd p = {t->fd, POLLIN, 0}; uint32_t len;
        if (poll(&p, 1, ms) <= 0) return 0;
        if (rd(t->fd, &len, 4)) return -1;
        t->f = realloc(t->f, len); t->len = len; t->at = 0;
        if (rd(t->fd, t->f, len)) return -1;
    }
    n = t->len - t->at < want ? t->len - t->at : want;
    memcpy(buf, t->f + t->at, n); t->at += n; return (int)n;
}
static void t_close(void *ctx) { struct tcp *t = ctx; close(t->fd); free(t->f); free(t); }
static int t_open(struct adb_usb *u, int64_t deadline, int (*cancelled)(void))
{
    struct tcp *t = calloc(1, sizeof(*t)); struct sockaddr_in a = {.sin_family = AF_INET}; int on = 1;
    a.sin_port = htons(atoi(getenv("MIRROR_TCP"))); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    t->fd = socket(AF_INET, SOCK_STREAM, 0); setsockopt(t->fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    if (connect(t->fd, (void *)&a, sizeof(a))) { close(t->fd); free(t); return -1; }
    u->ctx = t; u->out = t_out; u->in = t_in; u->close = t_close; return 0;
}
static int d_open(struct adb_usb *u, int64_t deadline, int (*cancelled)(void))
{
    do {
        libusb_device **l; ssize_t n = libusb_get_device_list(g_usb, &l);
        for (ssize_t i = 0; i < n; i++) {
            struct libusb_config_descriptor *c;
            if (libusb_get_active_config_descriptor(l[i], &c)) continue;
            for (int j = 0; j < c->bNumInterfaces; j++) {
                const struct libusb_interface_descriptor *f = c->interface[j].altsetting;
                if (f->bInterfaceClass != 0xff || f->bInterfaceSubClass != 0x42 || f->bInterfaceProtocol != 1) continue;
                struct dev *d = calloc(1, sizeof(*d)); d->iface = f->bInterfaceNumber;
                for (int k = 0; k < f->bNumEndpoints; k++) {
                    uint8_t a = f->endpoint[k].bEndpointAddress;
                    if (a & 0x80) d->in = a; else d->out = a;
                }
                int rc = libusb_open(l[i], &d->h); if (!rc) rc = libusb_claim_interface(d->h, d->iface);
                if (rc) { fprintf(stderr, "claim: %s\n", libusb_error_name(rc)); return -1; }
                d->t = libusb_alloc_transfer(0);
                u->ctx = d; u->out = d_out; u->in = d_in; u->close = d_close;
                libusb_free_config_descriptor(c); libusb_free_device_list(l, 1); return 0;
            }
            libusb_free_config_descriptor(c);
        }
        libusb_free_device_list(l, 1); usleep(100000);
    } while (now_ms() < deadline && !(cancelled && cancelled()));
    return 1;
}

#ifdef CIC_USB /* usb_adb_qnx.c over fake_usbdi.c */
#include "usb_adb_qnx.h"
int fake_usb_live(void);
#endif
static FILE *g_v, *g_a; static int g_step = -1, g_frames, g_idr, g_aus, g_cfgs; static long long g_t0, g_first;
static int g_rate_idx = 3, g_ch = 2;
static void on_step(void *u, enum amirror_step s)
{
    static const char *n[] = {"waiting for the phone", "making a key", "connecting", "ALLOW USB DEBUGGING ON THE PHONE", "starting", "running"};
    g_step = s; printf("%6.2f s  %s\n", (now_ms() - g_t0) / 1e3, n[s]); fflush(stdout);
}
static void nal(const uint8_t *p, size_t n) { fwrite("\0\0\0\1", 1, 4, g_v); fwrite(p, 1, n, g_v); }
static void on_config(void *u, const uint8_t *a, size_t n)
{ size_t s = a[6] << 8 | a[7]; nal(a + 8, s); nal(a + 11 + s, a[9 + s] << 8 | a[10 + s]); g_cfgs++; }
static void on_frame(void *u, const uint8_t *p, size_t n)
{
    if (!g_frames++) g_first = now_ms();
    while (n >= 4) { size_t k = (size_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; if ((p[4] & 31) == 5) g_idr++; nal(p + 4, k); p += 4 + k; n -= 4 + k; }
}
static void on_aopen(void *u, int rate, int ch) { g_rate_idx = rate == 44100 ? 4 : 3; g_ch = ch; }
static void on_audio(void *u, const uint8_t *p, size_t n)
{
    size_t L = n + 7; uint8_t h[7] = {0xff, 0xf1, (uint8_t)(0x40 | g_rate_idx << 2), (uint8_t)(g_ch << 6 | L >> 11), (uint8_t)(L >> 3), (uint8_t)((L & 7) << 5 | 0x1f), 0xfc};
    fwrite(h, 1, 7, g_a); fwrite(p, 1, n, g_a); g_aus++;
}
/* MIRROR_SCRIPT="tilt 1 0 800;wait 500;click;scroll 3;key 4": what the controller does, after 2 s */
static struct amirror *g_m; static volatile int g_quit;
static void *script(void *a)
{
    char *t = strdup(getenv("MIRROR_SCRIPT")), *l, *save = NULL; (void)a;
    while (!g_quit && g_step != AMIRROR_RUNNING) usleep(20000);
    usleep(2000000);
    for (l = strtok_r(t, ";", &save); l && !g_quit; l = strtok_r(NULL, ";", &save)) {
        int x = 0, y = 0, n = 0, rc = 0; char w[16] = ""; sscanf(l, "%15s %d %d %d", w, &x, &y, &n);
        if (!strcmp(w, "tilt")) { rc = amirror_tilt(g_m, x, y); usleep(n * 1000); amirror_tilt(g_m, 0, 0); usleep(150000); }
        else if (!strcmp(w, "wait")) usleep(x * 1000);
        else if (!strcmp(w, "click")) { rc = amirror_click(g_m, 1); usleep(80000); rc |= amirror_click(g_m, 0); usleep(300000); }
        else if (!strcmp(w, "scroll")) for (n = 0; n < abs(x); n++) { rc |= amirror_scroll(g_m, x); usleep(60000); }
        else if (!strcmp(w, "key")) { rc = amirror_key(g_m, x, 1, 0); amirror_key(g_m, x, 0, 0); usleep(300000); }
        printf("%6.2f s  picture %d: %s -> %d\n", (now_ms() - g_t0) / 1e3, g_frames, l, rc); fflush(stdout);
    }
    free(t); return NULL;
}
int main(int c, char **v)
{
    struct amirror_cfg f; struct amirror *m; char p[512]; int i = 0, idr_asks = 0; long long end = c > 5 ? now_ms() + atoi(v[5]) * 1000LL : 0;
    if (c < 4) return 2;
    libusb_init(&g_usb); g_t0 = now_ms();
    memset(&f, 0, sizeof(f)); amirror_opts_read(c > 4 ? v[4] : "/nonexistent", &f.opts);
    f.server_file = v[1]; f.key_file = "bench_key.pem"; f.open = getenv("MIRROR_TCP") ? t_open : d_open;
#ifdef CIC_USB
    f.open = cp_adb_qnx_open;
#endif
     f.step = on_step; f.config = on_config;
    f.frame = on_frame; f.audio_open = on_aopen; f.audio = on_audio;
    snprintf(p, sizeof(p), "%s.h264", v[3]); g_v = fopen(p, "wb"); snprintf(p, sizeof(p), "%s.aac", v[3]); g_a = fopen(p, "wb");
    pthread_t st; int scripted = getenv("MIRROR_SCRIPT") != NULL;
    m = g_m = amirror_start(&f); if (scripted) pthread_create(&st, NULL, script, NULL);
    while (!amirror_ended(m) && (!end || now_ms() < end)) {
        usleep(250000);
        if (g_step != AMIRROR_RUNNING) continue;
        if (!end) end = now_ms() + atoi(v[2]) * 1000LL;
        i++;
        if (scripted || getenv("MIRROR_IDLE")) { /* no keys of its own: the phone is operated from outside */ }
        else if (i == 14) { amirror_key(m, 23, 1, 0); amirror_key(m, 23, 0, 0); }        /* press */
        else if (i == 22) { amirror_key_frame(m); idr_asks++; }
        else if (i > 3) { int back = i % 9 == 8; amirror_key(m, 61, 1, back); amirror_key(m, 61, 0, back); }
    }
    g_quit = 1; if (scripted) pthread_join(st, NULL);
    { int e = amirror_ended(m); long long s = now_ms(); double span = (s - g_first) / 1e3; amirror_stop(m);
      printf("end %d, stop %lld ms; %d pictures (%.1f/s, %d IDR, %d configs, %d asked), %d AAC units (%.1f/s)\n", e, now_ms() - s, g_frames,
             g_frames / span, g_idr, g_cfgs, idr_asks, g_aus, g_aus / span); }
#ifdef CIC_USB
    printf("USB objects left open: %d\n", fake_usb_live());
#endif
    fclose(g_v); fclose(g_a); return 0;
}
