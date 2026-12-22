/* See android_mirror.h. The server's protocol is scrcpy's doc/develop.md of the same version. */
#include "android_mirror.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "cp_log.h"
#include "dsp_h264.h"

#define TAG "android"

#define PHONE_WAIT_MS 60000
#define ALLOW_MS 60000
#define SERVER_WAIT_MS 15000         /* app_process on a slow phone */
#define FIRST_PICTURE_MS 10000
#define POLL_MS 10                   /* how long a key may wait for the thread */
#define REMOTE "/data/local/tmp/cpl-scrcpy-server-" SCRCPY_VERSION ".jar"
#define REMOTE_RUN "/data/local/tmp/cpl-scrcpy-run.jar"
#define REMOTE_TIME 1600000051u      /* the time stamp we give our copy: tells it from another one of the same size */
#define PACKET_MAX (1024u * 1024u)
#define KEY_BYTES 14                 /* the longest message in the queue: a key */
#define KEYS 64
#define KEY_VOLUME_UP 24
#define SOUNDING_UNITS 70             /* 1.5 s */
#define VOLUME_STEPS 25              /* the most steps a phone has for music; fits the key queue */
#define PANEL_OFF_MS 5000            /* from the first picture until the phone's own panel goes dark */
#define CURSOR_IDLE_MS 20000         /* the next one starts in the middle again */
#define CURSOR_READY_MS 300          /* the phone does not read a new mouse at once */
#define CURSOR_REPORT_MS 15
#define CURSOR_SLOW 90               /* counts a second (1.3 pixels on a Samsung), at first and after CURSOR_RAMP_MS */
#define CURSOR_FAST 750
#define CURSOR_RAMP_MS 1500
#define MOUSE_ID 2
#define MAX_WIDTH 1280
#define MAX_HEIGHT 480
#define MAX_MBS 2400

/* One of the server's sockets, taken apart: a few bytes of preamble, the codec, then packets. */
struct chan {
    struct amirror *m;
    int video;
    int stream, open, closed;
    size_t skip;                     /* preamble bytes to pass over */
    int have_codec, off;
    uint8_t hdr[12];
    size_t hdr_n;
    uint8_t *pkt;
    size_t pkt_len, pkt_n;
    int cfg_pkt;
    unsigned long packets;
};

struct amirror {
    struct amirror_cfg cfg;
    pthread_t thread;
    volatile int stop, end;
    struct adb *adb;
    int shell, shell_closed;
    int display;                     /* the car's display on the phone, 0: not known (yet) */
    char line[200];                  /* the server's output */
    size_t line_n;
    struct chan v, a, c;
    uint8_t *au;                     /* the access unit with NAL lengths */
    size_t au_cap;
    uint8_t avcc[600];
    size_t avcc_len;
    int bad_format, played, fixed;
    int loud, have_silent, sounding;
    uint8_t silent[8];
    pthread_mutex_t lock;            /* the keys, from other threads */
    struct { uint8_t n, b[KEY_BYTES]; } keys[KEYS];
    unsigned head, tail;
    int running, want_idr;
    /* The cursor: a mouse of ours on the phone, there while it is used. Under the lock too. */
    enum { MOUSE_NONE, MOUSE_WANTED, MOUSE_THERE, MOUSE_UNWANTED } mouse;
    int tilt_x, tilt_y, button;
    int move_x, move_y;              /* still to be sent, 1/1000 counts */
    long long tilt_at, moved_at, used_at, ready_at, report_at;
    int android;                     /* the phone's version, 0: not known (yet) */
    int panel_done;
    long long played_at;
    unsigned long keys_sent;
};

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

/* ---- android.txt ---- */

static int in_range(const char *v, int lo, int hi, int *out)
{
    char *e;
    long n = strtol(v, &e, 10);
    if (e == v || *e || n < lo || n > hi)
        return 0;
    *out = (int)n;
    return 1;
}

/* It goes into a command line on the phone: a package name's characters only. */
static int app_ok(const char *v)
{
    size_t n = strspn(v, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._");
    return n > 0 && v[n] == 0 && n < sizeof(((struct amirror_opts *)0)->app);
}

void amirror_opts_read(const char *path, struct amirror_opts *o)
{
    char line[160];
    FILE *f;
    memset(o, 0, sizeof(*o));
    o->width = MAX_WIDTH;
    o->height = MAX_HEIGHT;
    o->dpi = 200;
    o->fps = 24;
    o->bitrate = 2000000;
    o->audio = 1;
    o->cursor = 1;
    o->panel_off = 1;
    f = fopen(path, "r");
    if (!f)
        return;
    while (fgets(line, sizeof(line), f)) {
        char *v, *k = line + strspn(line, " \t\xef\xbb\xbf");
        int ok, kbps;
        k[strcspn(k, "\r\n#")] = 0;
        v = strchr(k, '=');
        if (!v)
            continue;
        *v++ = 0;
        k[strcspn(k, " \t")] = 0;
        v += strspn(v, " \t");
        v[strcspn(v, " \t")] = 0;
        if (!strcmp(k, "display")) {
            ok = !strcmp(v, "phone") || !strcmp(v, "car");
            if (ok)
                o->phone_screen = v[0] == 'p';
        } else if (!strcmp(k, "dpi")) {
            ok = in_range(v, 100, 400, &o->dpi);
        } else if (!strcmp(k, "fps")) {
            ok = in_range(v, 5, 25, &o->fps);
        } else if (!strcmp(k, "kbps")) {
            ok = in_range(v, 300, 4000, &kbps);
            if (ok)
                o->bitrate = kbps * 1000;
        } else if (!strcmp(k, "audio")) {
            ok = in_range(v, 0, 1, &o->audio);
        } else if (!strcmp(k, "cursor")) {
            ok = in_range(v, 0, 1, &o->cursor);
        } else if (!strcmp(k, "phone_screen_off")) {
            ok = in_range(v, 0, 1, &o->panel_off);
        } else if (!strcmp(k, "app")) {
            ok = !*v || app_ok(v);
            if (ok)
                snprintf(o->app, sizeof(o->app), "%s", v);
        } else {
            ok = 0;
        }
        if (!ok)
            LOGW(TAG, "android.txt: \"%s\" is unknown or has a value that cannot be used", k);
    }
    fclose(f);
}

/* ---- to the phone ---- */

/* Under the lock. The last places are kept for releases: nothing must stay down on the phone. */
static int queue(struct amirror *m, const uint8_t *p, size_t n, int release)
{
    if (!m->running || m->head - m->tail >= (unsigned)(release ? KEYS : KEYS - 8))
        return -1;
    m->keys[m->head % KEYS].n = (uint8_t)n;
    memcpy(m->keys[m->head++ % KEYS].b, p, n);
    return 0;
}

int amirror_key(struct amirror *m, int code, int down, int shift)
{
    uint8_t p[KEY_BYTES];
    int rc;
    if (!m)
        return -1;
    p[0] = 0; /* INJECT_KEYCODE */
    p[1] = down ? 0 : 1;
    put32(p + 2, (uint32_t)code);
    put32(p + 6, 0);
    put32(p + 10, shift ? 0x41u : 0u); /* META_SHIFT_ON | META_SHIFT_LEFT_ON */
    pthread_mutex_lock(&m->lock);
    rc = queue(m, p, sizeof(p), !down);
    pthread_mutex_unlock(&m->lock);
    return rc;
}

/* ---- the cursor ---- */

/* The phone draws it and moves it; ours are a USB mouse's reports, which the server passes to the kernel. */
static size_t mouse_report(uint8_t *p, int button, int x, int y, int wheel)
{
    static const uint8_t head[5] = {13 /* UHID_INPUT */, 0, MOUSE_ID, 0, 4};
    memcpy(p, head, 5);
    p[5] = (uint8_t)button;
    p[6] = (uint8_t)(signed char)x;
    p[7] = (uint8_t)(signed char)y;
    p[8] = (uint8_t)(signed char)wheel;
    return 9;
}

static size_t mouse_create(uint8_t *p)
{
    static const char name[] = "iDrive";
    static const uint8_t desc[] = { /* the HID specification's example mouse with a wheel */
        0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x09, 0x01, 0xa1, 0x00,             /* mouse, pointer */
        0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01, 0x95, 0x03, /* 3 buttons */
        0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x05, 0x81, 0x01,
        0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x38, 0x15, 0x81, 0x25, 0x7f, /* x, y, wheel: relative bytes */
        0x75, 0x08, 0x95, 0x03, 0x81, 0x06, 0xc0, 0xc0};
    size_t n = sizeof(name) - 1, i = 0;
    p[i++] = 12; /* UHID_CREATE: id, vendor, product, name, descriptor */
    p[i++] = 0;
    p[i++] = MOUSE_ID;
    memset(p + i, 0, 4);
    i += 4;
    p[i++] = (uint8_t)n;
    memcpy(p + i, name, n);
    i += n;
    p[i++] = 0;
    p[i++] = sizeof(desc);
    memcpy(p + i, desc, sizeof(desc));
    return i + sizeof(desc);
}

/* Before Android 15 a mouse cannot be given to the car's display: it would move on the phone's screen. */
static int cursor_possible(const struct amirror *m)
{
    return m->cfg.opts.cursor && (m->cfg.opts.phone_screen || m->android >= 15);
}

int amirror_tilt(struct amirror *m, int x, int y)
{
    int rc = -1;
    if (!m)
        return -1;
    pthread_mutex_lock(&m->lock);
    if (m->running && cursor_possible(m)) {
        long long now = now_ms();
        if ((x || y) && !m->tilt_x && !m->tilt_y)
            m->tilt_at = m->moved_at = now;
        m->tilt_x = x;
        m->tilt_y = y;
        m->used_at = now;
        if ((x || y) && m->mouse != MOUSE_THERE)
            m->mouse = m->mouse == MOUSE_UNWANTED ? MOUSE_THERE : MOUSE_WANTED;
        rc = 0;
    }
    pthread_mutex_unlock(&m->lock);
    return rc;
}

static int mouse_queue(struct amirror *m, int button, int wheel, int release)
{
    uint8_t p[KEY_BYTES];
    int rc = -1;
    if (!m)
        return -1;
    pthread_mutex_lock(&m->lock);
    if (m->mouse == MOUSE_THERE && now_ms() >= m->ready_at) {
        if (button < 0)
            button = m->button;
        rc = queue(m, p, mouse_report(p, button, 0, 0, wheel), release);
        if (rc == 0) {
            m->button = button;
            m->used_at = now_ms();
        }
    }
    pthread_mutex_unlock(&m->lock);
    return rc;
}

int amirror_click(struct amirror *m, int down) { return mouse_queue(m, down != 0, 0, !down); }
int amirror_scroll(struct amirror *m, int down) { return mouse_queue(m, -1, down > 0 ? -1 : 1, 0); }

/* Under the lock, every POLL_MS: how far the cursor goes while the controller is held, and its end when unused. */
static void cursor_tick(struct amirror *m, long long now)
{
    if (m->mouse != MOUSE_THERE || now < m->ready_at)
        return;
    if (m->tilt_x || m->tilt_y) {
        long long held, dt;
        int v;
        if (m->tilt_at < m->ready_at)
            m->tilt_at = m->moved_at = m->ready_at;
        held = now - m->tilt_at;
        dt = now - m->moved_at;
        m->moved_at = now;
        if (dt > 50)
            dt = 50;
        if (held > CURSOR_RAMP_MS)
            held = CURSOR_RAMP_MS;
        v = CURSOR_SLOW + (int)((CURSOR_FAST - CURSOR_SLOW) * held / CURSOR_RAMP_MS * held / CURSOR_RAMP_MS);
        m->move_x += m->tilt_x * v * (int)dt;
        m->move_y += m->tilt_y * v * (int)dt;
        m->used_at = now;
    } else if (!m->button && now - m->used_at > CURSOR_IDLE_MS) {
        m->mouse = MOUSE_UNWANTED;
    }
}

static int whole(int milli) { int n = milli / 1000; return n > 127 ? 127 : n < -127 ? -127 : n; }

int amirror_key_frame(struct amirror *m)
{
    int rc = -1;
    if (!m)
        return -1;
    pthread_mutex_lock(&m->lock);
    if (m->running) {
        m->want_idr = 1;
        rc = 0;
    }
    pthread_mutex_unlock(&m->lock);
    return rc;
}

/* Everything waiting, in one write. It stays queued until the phone has taken the write before it. */
static void send_control(struct amirror *m)
{
    uint8_t buf[KEYS * KEY_BYTES + 200];
    size_t n = 0;
    unsigned i;
    int idr, mouse, x = 0, y = 0, panel;
    long long now = now_ms();
    pthread_mutex_lock(&m->lock);
    cursor_tick(m, now);
    idr = m->want_idr;
    if (idr)
        buf[n++] = 17; /* RESET_VIDEO */
    panel = m->cfg.opts.panel_off && !m->cfg.opts.phone_screen && !m->panel_done && m->played_at &&
            now - m->played_at >= PANEL_OFF_MS;
    if (panel) {
        buf[n++] = 10; /* SET_DISPLAY_POWER */
        buf[n++] = 0;
    }
    mouse = m->mouse;
    if (mouse == MOUSE_WANTED) {
        n += mouse_create(buf + n);
    } else if (mouse == MOUSE_THERE && now >= m->ready_at && now - m->report_at >= CURSOR_REPORT_MS) {
        x = whole(m->move_x);
        y = whole(m->move_y);
        if (x || y)
            n += mouse_report(buf + n, m->button, x, y, 0);
    }
    for (i = m->tail; i != m->head; i++) {
        memcpy(buf + n, m->keys[i % KEYS].b, m->keys[i % KEYS].n);
        n += m->keys[i % KEYS].n;
    }
    if (mouse == MOUSE_UNWANTED) {
        buf[n++] = 14; /* UHID_DESTROY */
        buf[n++] = 0;
        buf[n++] = MOUSE_ID;
    }
    pthread_mutex_unlock(&m->lock);
    if (n == 0 || adb_write(m->adb, m->c.stream, buf, n) != 1)
        return;
    pthread_mutex_lock(&m->lock);
    m->keys_sent += i - m->tail;
    m->tail = i;
    if (idr)
        m->want_idr = 0;
    if (panel)
        m->panel_done = 1;
    if (x || y) {
        m->move_x -= x * 1000;
        m->move_y -= y * 1000;
        m->report_at = now;
    }
    if (mouse == MOUSE_WANTED) {
        m->mouse = MOUSE_THERE;
        m->ready_at = now + CURSOR_READY_MS;
        m->move_x = 1000;            /* it is drawn from its first move on */
        m->move_y = 0;
    } else if (mouse == MOUSE_UNWANTED) { /* a tilt meanwhile: a new one */
        m->mouse = m->mouse == MOUSE_UNWANTED ? MOUSE_NONE : MOUSE_WANTED;
        m->button = 0;
    }
    pthread_mutex_unlock(&m->lock);
    if (panel)
        LOGI(TAG, "the phone's own panel is switched off");
    if (mouse == MOUSE_WANTED || mouse == MOUSE_UNWANTED)
        LOGI(TAG, "cursor %s", mouse == MOUSE_WANTED ? "shown" : "gone");
}

/* ---- from the phone ---- */

static void step(struct amirror *m, enum amirror_step s)
{
    if (m->cfg.step)
        m->cfg.step(m->cfg.user, s);
}

static int format_ok(const uint8_t *sps, size_t sps_len, const uint8_t *pps, size_t pps_len)
{
    struct dsp_sps s;
    int cabac = dsp_pps_cabac(pps, pps_len);
    if (dsp_sps_parse(sps, sps_len, &s) != 0) {
        LOGE(TAG, "[android.format] SPS not readable");
        return 0;
    }
    LOGI(TAG, "picture: %ux%u, profile %u, %s", s.width, s.height, s.profile_idc, cabac == 1 ? "CABAC" : "no CABAC");
    if (s.width_mbs * 16 > MAX_WIDTH || s.height > MAX_HEIGHT || s.width_mbs * s.height_mbs > MAX_MBS ||
        (s.profile_idc != 77 && s.profile_idc != 100) || s.chroma_format_idc != 1 || s.bit_depth_luma != 8 ||
        s.bit_depth_chroma != 8 || !s.frame_mbs_only || cabac != 1) {
        LOGE(TAG, "[android.format] not for the DSP: this phone's encoder gives something else than H.264 Main with "
                  "CABAC up to %ux%u", MAX_WIDTH, MAX_HEIGHT);
        return 0;
    }
    return 1;
}

static void video_packet(struct amirror *m, const uint8_t *p, size_t n)
{
    struct dsp_au au;
    if (m->bad_format || n == 0)
        return;
    if (n + n / 3 + 8 > m->au_cap || dsp_au_to_length4(p, n, m->au, m->au_cap, &au) != 0) {
        LOGW(TAG, "a video packet of %lu bytes that is no access unit", (unsigned long)n);
        return;
    }
    if (au.sps && au.pps) {
        uint8_t rec[sizeof(m->avcc)];
        size_t len = dsp_avcc_build(au.sps, au.sps_len, au.pps, au.pps_len, rec, sizeof(rec));
        if (len && (len != m->avcc_len || memcmp(rec, m->avcc, len) != 0)) {
            if (!format_ok(au.sps, au.sps_len, au.pps, au.pps_len)) {
                m->bad_format = 1;
                return;
            }
            memcpy(m->avcc, rec, len);
            m->avcc_len = len;
            m->cfg.config(m->cfg.user, rec, len);
        }
    }
    if (!au.vcl || !m->avcc_len)
        return;
    if (!m->played) {
        if (!au.idr)
            return;
        m->played = 1;
        m->played_at = now_ms();
        step(m, AMIRROR_RUNNING);
    }
    m->cfg.frame(m->cfg.user, m->au, au.out_len);
}

/* While its sound goes to us a phone uses a volume of its own for that (remote_submix), a third of the scale at first:
 * 33 dB too quiet on a Redmi. It is turned up once, the loudness is set in the car. The volume keys mean that volume
 * only while media plays (the ring tone's or nothing otherwise), so it waits for sound that lasts longer than a
 * notification. The encoder's silent units all begin alike, as the first one of a session does. */
static void volume_up(struct amirror *m, const uint8_t *p, size_t n)
{
    int i, rc = 0;
    if (n < sizeof(m->silent))
        return;
    if (!m->have_silent) {
        memcpy(m->silent, p, sizeof(m->silent));
        m->have_silent = 1;
    }
    m->sounding = memcmp(m->silent, p, sizeof(m->silent)) ? m->sounding + 1 : 0;
    if (m->sounding < SOUNDING_UNITS)
        return;
    m->loud = 1;
    for (i = 0; i < VOLUME_STEPS && rc == 0; i++) {
        rc = amirror_key(m, KEY_VOLUME_UP, 1, 0);
        if (rc == 0)
            rc = amirror_key(m, KEY_VOLUME_UP, 0, 0);
    }
    LOGI(TAG, "sound: the phone's volume for the car turned up: %d", rc);
}

static void audio_packet(struct amirror *m, const uint8_t *p, size_t n, int config)
{
    static const int rates[16] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350};
    if (!config) {
        if (!m->loud)
            volume_up(m, p, n);
        m->cfg.audio(m->cfg.user, p, n);
        return;
    }
    if (n >= 2) { /* AudioSpecificConfig */
        int type = p[0] >> 3, rate = rates[(p[0] & 7) << 1 | p[1] >> 7], ch = p[1] >> 3 & 15;
        LOGI(TAG, "sound: AAC type %d, %d Hz, %d ch", type, rate, ch);
        if (type == 2 && rate)
            m->cfg.audio_open(m->cfg.user, rate, ch);
        else
            m->a.off = 1;
    }
}

static void chan_bytes(struct chan *c, const uint8_t *d, size_t n)
{
    struct amirror *m = c->m;
    while (n && !c->off) {
        size_t k;
        if (c->skip) {
            k = n < c->skip ? n : c->skip;
            c->skip -= k;
        } else if (!c->pkt_len) {
            size_t want = c->have_codec ? 12 : 4;
            k = n < want - c->hdr_n ? n : want - c->hdr_n;
            memcpy(c->hdr + c->hdr_n, d, k);
            c->hdr_n += k;
            if (c->hdr_n == want) {
                c->hdr_n = 0;
                if (!c->have_codec) {
                    uint32_t id = be32(c->hdr);
                    c->have_codec = 1;
                    if (id != (c->video ? 0x68323634u : 0x00616163u)) { /* 0 or 1: the phone gives no such stream */
                        LOGW(TAG, "no %s from the phone (%08lx)", c->video ? "picture" : "sound", (unsigned long)id);
                        c->off = 1;
                    }
                } else if (c->hdr[0] & 0x80) {
                    LOGI(TAG, "the phone's picture is %lux%lu", (unsigned long)be32(c->hdr + 4),
                         (unsigned long)be32(c->hdr + 8));
                } else {
                    c->cfg_pkt = (c->hdr[0] & 0x40) != 0;
                    c->pkt_len = be32(c->hdr + 8);
                    c->pkt_n = 0;
                    if (c->pkt_len > PACKET_MAX) {
                        LOGE(TAG, "[android.packet] %lu bytes", (unsigned long)c->pkt_len);
                        c->off = 1;
                    }
                }
            }
        } else {
            k = n < c->pkt_len - c->pkt_n ? n : c->pkt_len - c->pkt_n;
            memcpy(c->pkt + c->pkt_n, d, k);
            c->pkt_n += k;
            if (c->pkt_n == c->pkt_len) {
                c->packets++;
                if (c->video)
                    video_packet(m, c->pkt, c->pkt_len);
                else
                    audio_packet(m, c->pkt, c->pkt_len, c->cfg_pkt);
                c->pkt_len = 0;
            }
        }
        d += k;
        n -= k;
    }
}

static void on_chan(void *user, enum adb_event ev, const uint8_t *d, size_t n)
{
    struct chan *c = user;
    if (ev == ADB_EV_OPEN)
        c->open = 1;
    else if (ev == ADB_EV_CLOSED)
        c->closed = 1;
    else if (c != &c->m->c) /* what the control socket says (clipboard) is of no use here */
        chan_bytes(c, d, n);
}

static void on_shell(void *user, enum adb_event ev, const uint8_t *d, size_t n)
{
    struct amirror *m = user;
    if (ev == ADB_EV_CLOSED)
        m->shell_closed = 1;
    if (ev != ADB_EV_DATA)
        return;
    for (; n; n--, d++) {
        if (*d == '\n' || m->line_n == sizeof(m->line) - 1) {
            m->line[m->line_n] = 0;
            if (m->line_n) {
                const char *id = strstr(m->line, "New display: ");
                const char *os = strstr(m->line, "(Android ");
                LOGI(TAG, "phone: %s", m->line);
                if (os && strstr(m->line, "Device: "))
                    m->android = atoi(os + 9);
                if (id && (id = strstr(id, "(id=")) != NULL)
                    m->display = atoi(id + 4);
            }
            m->line_n = 0;
        }
        if (*d >= 32 && *d < 127)
            m->line[m->line_n++] = (char)*d;
    }
}

static void on_wm(void *user, enum adb_event ev, const uint8_t *d, size_t n)
{
    char t[160];
    size_t i;
    (void)user;
    if (ev != ADB_EV_DATA)
        return;
    for (i = 0; i < n && i < sizeof(t) - 1; i++)
        t[i] = d[i] >= 32 && d[i] < 127 ? (char)d[i] : ' ';
    t[i] = 0;
    LOGI(TAG, "wm: %s", t);
}

/* Upright apps (the phone's camera, YouTube on the way back from full screen) would turn the display to 480x1280, which
 * the DSP cannot decode. The display is told to stay as it is; such an app then gets a part of it. A phone that does not
 * know one of the commands says so in the log; capture_orientation still keeps the picture's size. */
static void keep_landscape(struct amirror *m)
{
    char cmd[200];
    snprintf(cmd, sizeof(cmd), "shell:wm set-ignore-orientation-request -d %d true 2>&1 | head -1;"
                               " wm fixed-to-user-rotation -d %d enabled 2>&1 | head -1", m->display, m->display);
    if (adb_open(m->adb, cmd, on_wm, m) < 0)
        LOGW(TAG, "the display's orientation is not fixed");
}

/* ---- the session ---- */

static int stopping(const struct amirror *m) { return m->stop || (m->cfg.cancelled && m->cfg.cancelled()); }

static struct amirror *g_stop_of; /* adb.c's cancel hook has no argument; one session at a time */
static int adb_cancelled(void) { return g_stop_of && stopping(g_stop_of); }

static void on_asking(void *user) { step(user, AMIRROR_ALLOW); }

/* Opens one of the server's sockets, asking again until the server listens. */
static int chan_open(struct amirror *m, struct chan *c, const char *service, long long end)
{
    for (;;) {
        c->open = c->closed = 0;
        c->stream = adb_open(m->adb, service, on_chan, c);
        if (c->stream < 0)
            return -1;
        while (!c->open && !c->closed) {
            if (stopping(m) || m->shell_closed || now_ms() >= end || adb_poll(m->adb, 50) != ADB_OK)
                return -1;
        }
        if (c->open)
            return 0;
        {
            long long again = now_ms() + 100;
            while (now_ms() < again)
                if (stopping(m) || adb_poll(m->adb, 50) != ADB_OK)
                    return -1;
        }
        if (m->shell_closed || now_ms() >= end)
            return -1;
    }
}

static enum amirror_end start_server(struct amirror *m)
{
    const struct amirror_opts *o = &m->cfg.opts;
    char cmd[1100], sock[48], disp[128];
    unsigned scid = (unsigned)(now_ms() ^ (long long)(uintptr_t)m) & 0x7fffffffu;
    long long end = now_ms() + SERVER_WAIT_MS;
    enum adb_end e = adb_push(m->adb, m->cfg.server_file, REMOTE, REMOTE_TIME);
    if (e == ADB_GONE)
        return AMIRROR_END_LOST;
    if (e != ADB_OK)
        return AMIRROR_END_SERVER;
    if (o->phone_screen)
        snprintf(disp, sizeof(disp), "max_size=1040"); /* a landscape phone fits into the 480 lines */
    else
        snprintf(disp, sizeof(disp), "new_display=%dx%d/%d display_ime_policy=local capture_orientation=@0",
                 o->width, o->height, o->dpi); /* the keyboard on the car's display, not on the phone's */
    /* The phone must not go to sleep by itself: that locks it, and a Samsung then stops drawing the car's display. The
     * server's cleanup process undoes that and the dark panel, also when the cable is pulled. It deletes the file it
     * was started from: a copy. */
    snprintf(cmd, sizeof(cmd),
             "shell:cp " REMOTE " " REMOTE_RUN " && CLASSPATH=" REMOTE_RUN " app_process / com.genymobile.scrcpy.Server " SCRCPY_VERSION
             " scid=%08x log_level=info tunnel_forward=true cleanup=true stay_awake=%s clipboard_autosync=false power_on=false keep_active=true"
             " %s video_bit_rate=%d max_fps=%d video_codec_options=profile=2,level=512,i-frame-interval=1"
             " audio=%s audio_codec=aac audio_bit_rate=128000 2>&1",
             scid, o->panel_off && !o->phone_screen ? "true" : "false", disp, o->bitrate, o->fps, o->audio ? "true" : "false");
    m->shell = adb_open(m->adb, cmd, on_shell, m);
    if (m->shell < 0)
        return AMIRROR_END_USB;
    snprintf(sock, sizeof(sock), "localabstract:scrcpy_%08x", scid);
    m->v.skip = 1 + 64; /* the first socket: a 0, the phone's name */
    if (chan_open(m, &m->v, sock, end) != 0 || (o->audio && chan_open(m, &m->a, sock, end) != 0) ||
        chan_open(m, &m->c, sock, end) != 0) {
        if (!stopping(m))
            LOGE(TAG, "[android.server] it did not come up on the phone");
        return AMIRROR_END_SERVER;
    }
    if (o->app[0]) {
        uint8_t b[2 + sizeof(o->app)];
        size_t n = strlen(o->app);
        b[0] = 16; /* START_APP */
        b[1] = (uint8_t)n;
        memcpy(b + 2, o->app, n);
        (void)adb_write(m->adb, m->c.stream, b, n + 2);
    }
    return AMIRROR_GOING;
}

static enum amirror_end run(struct amirror *m)
{
    struct adb_usb usb;
    enum amirror_end r;
    enum adb_end e;
    long long t0;
    int rc;

    if (access(m->cfg.server_file, F_OK) != 0) {
        LOGE(TAG, "[android.no_server] %s is missing", m->cfg.server_file);
        return AMIRROR_END_NO_SERVER;
    }
    step(m, AMIRROR_WAIT_PHONE);
    memset(&usb, 0, sizeof(usb));
    rc = m->cfg.open(&usb, now_ms() + PHONE_WAIT_MS, adb_cancelled);
    if (rc != 0)
        return rc > 0 ? AMIRROR_END_NO_PHONE : AMIRROR_END_USB;
    m->adb = adb_new(&usb, m->cfg.key_file, adb_cancelled);
    if (!m->adb) {
        usb.close(usb.ctx);
        return AMIRROR_END_USB;
    }
    if (access(m->cfg.key_file, F_OK) != 0)
        step(m, AMIRROR_KEY);
    if (adb_key_prepare(m->adb) != ADB_OK)
        return AMIRROR_END_USB;
    step(m, AMIRROR_CONNECTING);
    e = adb_connect(m->adb, ALLOW_MS, on_asking, m);
    if (e != ADB_OK) {
        LOGE(TAG, "[android.adb] not connected: %d", (int)e);
        return e == ADB_NOT_ALLOWED ? AMIRROR_END_NOT_ALLOWED : AMIRROR_END_USB;
    }
    step(m, AMIRROR_STARTING);
    if ((r = start_server(m)) != AMIRROR_GOING)
        return r;

    pthread_mutex_lock(&m->lock);
    m->running = 1;
    pthread_mutex_unlock(&m->lock);
    t0 = now_ms();
    while (!stopping(m)) {
        if (adb_poll(m->adb, POLL_MS) != ADB_OK)
            return m->played ? AMIRROR_END_LOST : AMIRROR_END_USB;
        send_control(m);
        if (m->display && !m->fixed) {
            m->fixed = 1;
            keep_landscape(m);
        }
        if (m->bad_format)
            return AMIRROR_END_FORMAT;
        if (m->shell_closed || m->v.closed || m->v.off)
            return AMIRROR_END_SERVER;
        if (!m->played && now_ms() - t0 > FIRST_PICTURE_MS) {
            LOGE(TAG, "[android.no_picture] none within %d ms", FIRST_PICTURE_MS);
            return AMIRROR_END_SERVER;
        }
    }
    return AMIRROR_GOING;
}

static void *thread_main(void *arg)
{
    struct amirror *m = arg;
    enum amirror_end r = run(m);
    int i;
    pthread_mutex_lock(&m->lock);
    m->running = 0;
    pthread_mutex_unlock(&m->lock);
    LOGI(TAG, "ended: %d; %lu video and %lu sound packets, %lu keys sent", (int)r, m->v.packets, m->a.packets,
         m->keys_sent);
    /* The server ends when its sockets close: they are closed first, and it gets a moment to say so. */
    if (m->adb && m->shell >= 0 && !m->shell_closed) {
        if (m->v.open) adb_close(m->adb, m->v.stream);
        if (m->a.open) adb_close(m->adb, m->a.stream);
        if (m->c.open) adb_close(m->adb, m->c.stream);
        for (i = 0; i < 20 && !m->shell_closed; i++)
            if (adb_poll(m->adb, 25) != ADB_OK)
                break;
    }
    adb_free(m->adb);
    m->adb = NULL;
    m->end = r == AMIRROR_GOING ? AMIRROR_END_LOST : r;
    return NULL;
}

struct amirror *amirror_start(const struct amirror_cfg *cfg)
{
    struct amirror *m = calloc(1, sizeof(*m));
    if (!m)
        return NULL;
    m->cfg = *cfg;
    m->shell = -1;
    m->v.m = m->a.m = m->c.m = m;
    m->v.video = 1;
    m->au_cap = PACKET_MAX + PACKET_MAX / 3 + 8;
    m->v.pkt = malloc(PACKET_MAX);
    m->a.pkt = malloc(PACKET_MAX);
    m->au = malloc(m->au_cap);
    pthread_mutex_init(&m->lock, NULL);
    g_stop_of = m;
    {
        pthread_attr_t at;
        int rc;
        pthread_attr_init(&at);
        pthread_attr_setstacksize(&at, 256 * 1024); /* RSA */
        rc = m->v.pkt && m->a.pkt && m->au ? pthread_create(&m->thread, &at, thread_main, m) : -1;
        pthread_attr_destroy(&at);
        if (rc == 0)
            return m;
    }
    g_stop_of = NULL;
    pthread_mutex_destroy(&m->lock);
    free(m->v.pkt);
    free(m->a.pkt);
    free(m->au);
    free(m);
    return NULL;
}

enum amirror_end amirror_ended(const struct amirror *m) { return (enum amirror_end)m->end; }

void amirror_stop(struct amirror *m)
{
    if (!m)
        return;
    m->stop = 1;
    pthread_join(m->thread, NULL);
    g_stop_of = NULL;
    pthread_mutex_destroy(&m->lock);
    free(m->v.pkt);
    free(m->a.pkt);
    free(m->au);
    free(m);
}
