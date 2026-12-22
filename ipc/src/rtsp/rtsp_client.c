#include "rtsp_client.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEEPALIVE_MS 20000u /* at most; a shorter session timeout is asked at half its time */
#define UA "cic-ipc/0.1"

static void logf_(struct rtsp_client *c, const char *fmt, ...)
{
    char line[256];
    va_list ap;
    if (!c->cb.log)
        return;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    c->cb.log(c->cb.arg, line);
}

static int fail(struct rtsp_client *c, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(c->err, sizeof c->err, fmt, ap);
    va_end(ap);
    c->state = RTSP_FAILED;
    logf_(c, "error: %s", c->err);
    return -1;
}

/* ---------------- URL ---------------- */

int rtsp_host(const char *url, char *host, size_t cap)
{
    const char *p, *e;
    size_t n;
    if (strncmp(url, "rtsp://", 7) != 0)
        return -1;
    p = url + 7;
    e = p;
    while (*e && *e != ':' && *e != '/')
        e++;
    n = (size_t)(e - p);
    if (n == 0 || n >= cap)
        return -1;
    memcpy(host, p, n);
    host[n] = 0;
    return 0;
}

int rtsp_port(const char *url)
{
    const char *p;
    if (strncmp(url, "rtsp://", 7) != 0)
        return -1;
    p = url + 7;
    while (*p && *p != ':' && *p != '/')
        p++;
    return *p == ':' ? atoi(p + 1) : 554;
}

/* ---------------- requests ---------------- */

static int request(struct rtsp_client *c, const char *method, const char *uri, const char *extra)
{
    char buf[1024];
    int n;
    c->cseq++;
    n = snprintf(buf, sizeof buf, "%s %s RTSP/1.0\r\nCSeq: %d\r\nUser-Agent: " UA "\r\n%s%s%s%s\r\n", method, uri,
                 c->cseq, c->session[0] ? "Session: " : "", c->session, c->session[0] ? "\r\n" : "", extra ? extra : "");
    if (n <= 0 || (size_t)n >= sizeof buf)
        return fail(c, "request too long");
    logf_(c, "-> %s %s (CSeq %d)", method, uri, c->cseq);
    if (c->cb.send(c->cb.arg, buf, (size_t)n) != 0)
        return fail(c, "send failed");
    return 0;
}

int rtsp_init(struct rtsp_client *c, const char *url, const struct rtsp_cb *cb)
{
    memset(c, 0, sizeof *c);
    c->cb = *cb;
    if (strlen(url) >= sizeof c->url || strncmp(url, "rtsp://", 7) != 0)
        return fail(c, "bad URL");
    strcpy(c->url, url);
    strcpy(c->base, url);
    c->pt = -1;
    c->wait_idr = 1;
    return 0;
}

int rtsp_start(struct rtsp_client *c, uint32_t now_ms)
{
    c->state = RTSP_OPTIONS;
    c->last_send_ms = now_ms;
    return request(c, "OPTIONS", c->url, NULL);
}

void rtsp_tick(struct rtsp_client *c, uint32_t now_ms)
{
    if (c->state != RTSP_PLAYING) {
        if (c->state > RTSP_IDLE && c->state < RTSP_PLAYING && c->last_send_ms == 0)
            c->last_send_ms = now_ms;
        return;
    }
    /* Only for a server that announced a timeout. RootEncoder's (MAVVision) has none and writes its answer into the
     * middle of the RTP on the same connection: the stream broke at the first keepalive (in the car, 2026-12-22). */
    if (c->keepalive_ms && now_ms - c->last_send_ms >= c->keepalive_ms) {
        c->last_send_ms = now_ms;
        request(c, "OPTIONS", c->url, NULL); /* with Session: keeps the session alive on every server */
    }
}

void rtsp_stop(struct rtsp_client *c)
{
    if (c->state == RTSP_PLAYING || c->state == RTSP_PLAY)
        request(c, "TEARDOWN", c->base, NULL);
    c->state = RTSP_IDLE;
}

/* ---------------- SDP ---------------- */

static int b64v(int ch)
{
    if (ch >= 'A' && ch <= 'Z') return ch - 'A';
    if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
    if (ch >= '0' && ch <= '9') return ch - '0' + 52;
    if (ch == '+' || ch == '-') return 62;
    if (ch == '/' || ch == '_') return 63;
    return -1;
}

/* Decodes base64 from s up to a ',' ';' or space. Returns bytes or -1. */
static int b64dec(const char *s, uint8_t *out, size_t cap)
{
    uint32_t acc = 0;
    int bits = 0;
    size_t n = 0;
    for (; *s && *s != ',' && *s != ';' && *s != ' ' && *s != '\r' && *s != '\n'; s++) {
        int v = b64v((unsigned char)*s);
        if (*s == '=')
            break;
        if (v < 0)
            return -1;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n >= cap)
                return -1;
            out[n++] = (uint8_t)(acc >> bits);
        }
    }
    return (int)n;
}

static void resolve(struct rtsp_client *c, const char *ctl, char *out, size_t cap)
{
    if (strncmp(ctl, "rtsp://", 7) == 0 || strcmp(ctl, "*") == 0) {
        snprintf(out, cap, "%s", strcmp(ctl, "*") == 0 ? c->base : ctl);
        return;
    }
    snprintf(out, cap, "%s%s%s", c->base, c->base[strlen(c->base) - 1] == '/' ? "" : "/", ctl);
}

static void set_params(struct rtsp_client *c, const uint8_t *sps, size_t sl, const uint8_t *pps, size_t pl)
{
    int changed = 0;
    if (sps && sl && sl <= RTSP_PARAM_CAP && (sl != c->sps_len || memcmp(sps, c->sps, sl))) {
        memcpy(c->sps, sps, sl);
        c->sps_len = sl;
        changed = 1;
    }
    if (pps && pl && pl <= RTSP_PARAM_CAP && (pl != c->pps_len || memcmp(pps, c->pps, pl))) {
        memcpy(c->pps, pps, pl);
        c->pps_len = pl;
        changed = 1;
    }
    if (changed && c->sps_len && c->pps_len && c->cb.params)
        c->cb.params(c->cb.arg, c->sps, c->sps_len, c->pps, c->pps_len);
}

static int parse_sdp(struct rtsp_client *c, const char *sdp, size_t len)
{
    const char *p = sdp, *end = sdp + len;
    int video = 0, found = 0;
    char ctl[256] = "";
    while (p < end) {
        const char *e = p;
        char line[512];
        size_t n;
        while (e < end && *e != '\n')
            e++;
        n = (size_t)(e - p);
        if (n && p[n - 1] == '\r')
            n--;
        if (n >= sizeof line)
            n = sizeof line - 1;
        memcpy(line, p, n);
        line[n] = 0;
        p = e + 1;

        if (strncmp(line, "m=", 2) == 0) {
            if (video && found)
                break; /* the first video track only */
            video = strncmp(line, "m=video", 7) == 0;
            if (video) {
                const char *s = strrchr(line, ' ');
                c->pt = s ? atoi(s + 1) : -1;
                found = 1;
            }
            continue;
        }
        if (!video)
            continue;
        if (strncmp(line, "a=control:", 10) == 0) {
            snprintf(ctl, sizeof ctl, "%s", line + 10);
        } else if (strncmp(line, "a=rtpmap:", 9) == 0) {
            int pt = atoi(line + 9);
            const char *enc = strchr(line, ' ');
            if (enc && strncmp(enc + 1, "H264/", 5) != 0 && pt == c->pt)
                return fail(c, "video is not H.264: %s", enc + 1);
        } else if (strncmp(line, "a=fmtp:", 7) == 0) {
            const char *s = strstr(line, "sprop-parameter-sets=");
            if (s) {
                uint8_t a[RTSP_PARAM_CAP], b[RTSP_PARAM_CAP];
                int al, bl = 0;
                const char *comma;
                s += 21;
                al = b64dec(s, a, sizeof a);
                comma = strchr(s, ',');
                if (comma)
                    bl = b64dec(comma + 1, b, sizeof b);
                if (al > 0 && bl > 0) {
                    /* usually SPS then PPS, but go by the NAL type */
                    if ((a[0] & 31) == 8)
                        set_params(c, b, (size_t)bl, a, (size_t)al);
                    else
                        set_params(c, a, (size_t)al, b, (size_t)bl);
                }
            }
        }
    }
    if (!found)
        return fail(c, "no video track in the SDP");
    resolve(c, ctl[0] ? ctl : "*", c->control, sizeof c->control);
    logf_(c, "SDP: H.264 pt %d, track %s, %s", c->pt, c->control,
          c->sps_len ? "parameter sets in the SDP" : "parameter sets in band");
    return 0;
}

/* ---------------- RTSP responses ---------------- */

/* Finds header name (case-insensitive) in the response head; copies its value. */
static int header(const char *head, size_t hlen, const char *name, char *out, size_t cap)
{
    size_t nl = strlen(name);
    const char *p = head, *end = head + hlen;
    while (p < end) {
        const char *e = p;
        while (e < end && *e != '\n')
            e++;
        if ((size_t)(e - p) > nl + 1 && p[nl] == ':') {
            size_t i;
            int same = 1;
            for (i = 0; i < nl; i++)
                if (tolower((unsigned char)p[i]) != tolower((unsigned char)name[i]))
                    same = 0;
            if (same) {
                const char *v = p + nl + 1;
                size_t n;
                while (v < e && *v == ' ')
                    v++;
                n = (size_t)(e - v);
                if (n && v[n - 1] == '\r')
                    n--;
                if (n >= cap)
                    n = cap - 1;
                memcpy(out, v, n);
                out[n] = 0;
                return 0;
            }
        }
        p = e + 1;
    }
    return -1;
}

static int on_response(struct rtsp_client *c, const char *head, size_t hlen, const char *body, size_t blen)
{
    int code = 0;
    char v[256];
    if (sscanf(head, "RTSP/1.0 %d", &code) != 1)
        return fail(c, "not an RTSP response");
    if (code != 200)
        return fail(c, "server answered %d in state %d", code, (int)c->state);
    switch (c->state) {
    case RTSP_OPTIONS:
        c->state = RTSP_DESCRIBE;
        return request(c, "DESCRIBE", c->url, "Accept: application/sdp\r\n");
    case RTSP_DESCRIBE:
        /* a Content-Base without a host ("rtsp://:0/", as RootEncoder's server sends) is ignored */
        if (header(head, hlen, "Content-Base", v, sizeof v) == 0 && strncmp(v, "rtsp://", 7) == 0 &&
            v[7] != ':' && v[7] != '/' && v[7] != 0)
            snprintf(c->base, sizeof c->base, "%s", v);
        if (parse_sdp(c, body, blen) != 0)
            return -1;
        c->state = RTSP_SETUP;
        return request(c, "SETUP", c->control, "Transport: RTP/AVP/TCP;unicast;interleaved=0-1\r\n");
    case RTSP_SETUP: {
        char *semi;
        if (header(head, hlen, "Session", v, sizeof v) != 0)
            return fail(c, "SETUP without Session");
        semi = strchr(v, ';');
        if (semi) {
            const char *t = strstr(semi, "timeout=");
            int s = t ? atoi(t + 8) : 0;
            if (s > 0)
                c->keepalive_ms = s < (int)(KEEPALIVE_MS / 500u) ? (uint32_t)s * 500u : KEEPALIVE_MS;
            *semi = 0; /* ";timeout=60" */
        }
        snprintf(c->session, sizeof c->session, "%s", v);
        if (header(head, hlen, "Transport", v, sizeof v) == 0 && !strstr(v, "interleaved"))
            return fail(c, "server refused TCP interleaving: %s", v);
        c->state = RTSP_PLAY;
        return request(c, "PLAY", c->base, "Range: npt=0.000-\r\n");
    }
    case RTSP_PLAY:
        c->state = RTSP_PLAYING;
        logf_(c, "playing (session %s)", c->session);
        return 0;
    default:
        return 0; /* keepalive answers */
    }
}

/* ---------------- RTP / H.264 (RFC 6184) ---------------- */

static void au_reset(struct rtsp_client *c)
{
    c->au_len = 0;
    c->nal_at = 0;
    c->au_started = 0;
    c->au_bad = 0;
    c->au_idr = 0;
    c->in_fu = 0;
}

static void au_put(struct rtsp_client *c, const uint8_t *p, size_t n)
{
    if (c->au_len + n > RTSP_AU_CAP) {
        c->au_bad = 1;
        return;
    }
    memcpy(c->au + c->au_len, p, n);
    c->au_len += n;
}

/* length4: the length of the NAL that ends here goes over its start code. */
static void nal_end(struct rtsp_client *c)
{
    size_t n;
    if (!c->length4 || c->au_bad || c->au_len < c->nal_at + 4)
        return;
    n = c->au_len - c->nal_at - 4;
    c->au[c->nal_at] = (uint8_t)(n >> 24);
    c->au[c->nal_at + 1] = (uint8_t)(n >> 16);
    c->au[c->nal_at + 2] = (uint8_t)(n >> 8);
    c->au[c->nal_at + 3] = (uint8_t)n;
}

static void nal_begin(struct rtsp_client *c, uint8_t hdr)
{
    static const uint8_t sc[4] = {0, 0, 0, 1};
    nal_end(c);
    c->nal_at = c->au_len;
    au_put(c, sc, 4);
    au_put(c, &hdr, 1);
    if ((hdr & 31) == 5)
        c->au_idr = 1;
}

/* RootEncoder's server (MAVVision) repeats the SPS and PPS before each IDR with their start codes still on: a NAL that
 * begins with 00 00 01 or 00 00 00 01. Annex B players forgive it; with lengths it would be a broken NAL. */
static size_t start_code(const uint8_t *p, size_t n)
{
    if (n > 3 && !p[0] && !p[1] && p[2] == 1)
        return 3;
    return n > 4 && !p[0] && !p[1] && !p[2] && p[3] == 1 ? 4 : 0;
}

static void whole_nal(struct rtsp_client *c, const uint8_t *p, size_t n)
{
    size_t sc = start_code(p, n);
    uint8_t t;
    p += sc;
    n -= sc;
    t = p[0] & 31;
    if (t == 7)
        set_params(c, p, n, NULL, 0);
    else if (t == 8)
        set_params(c, NULL, 0, p, n);
    if (c->length4 && (t < 1 || t > 5))
        return; /* as with avcC: the parameter sets go by cb.params, and only slices to the decoder */
    nal_begin(c, p[0]);
    au_put(c, p + 1, n - 1);
}

static void au_flush(struct rtsp_client *c)
{
    if (c->au_started && c->au_len) {
        if (c->in_fu)
            c->au_bad = 1; /* the last fragment never came */
        nal_end(c);
        if (c->au_bad || (c->wait_idr && !c->au_idr)) {
            c->st.dropped_aus++;
        } else {
            c->wait_idr = 0;
            c->st.aus++;
            if (c->au_idr)
                c->st.idrs++;
            if (c->cb.au)
                c->cb.au(c->cb.arg, c->au, c->au_len, c->au_idr, c->au_ts);
        }
    }
    au_reset(c);
}

static void on_rtp(struct rtsp_client *c, const uint8_t *p, size_t n)
{
    size_t h;
    int marker, pt;
    uint16_t seq;
    uint32_t ts;
    uint8_t t;
    if (n < 12 || (p[0] >> 6) != 2)
        return;
    h = 12 + 4u * (p[0] & 15);
    if (p[0] & 0x10) { /* extension */
        if (n < h + 4)
            return;
        h += 4 + 4u * (((size_t)p[h + 2] << 8) | p[h + 3]);
    }
    if (p[0] & 0x20) { /* padding */
        if (p[n - 1] > n - h)
            return;
        n -= p[n - 1];
    }
    if (n <= h)
        return;
    marker = p[1] >> 7;
    pt = p[1] & 0x7f;
    if (c->pt >= 0 && pt != c->pt)
        return;
    seq = (uint16_t)((p[2] << 8) | p[3]);
    ts = ((uint32_t)p[4] << 24) | ((uint32_t)p[5] << 16) | ((uint32_t)p[6] << 8) | p[7];
    c->st.rtp_pkts++;
    c->st.rtp_bytes += n;

    if (c->have_seq && seq != (uint16_t)(c->seq + 1)) {
        uint16_t gap = (uint16_t)(seq - c->seq - 1);
        if (gap < 0x8000) {
            c->st.lost_pkts += gap;
            c->au_bad = 1;
            c->wait_idr = 1; /* the pictures after a loss reference what was lost */
        }
    }
    c->seq = seq;
    c->have_seq = 1;

    if (c->au_started && ts != c->au_ts)
        au_flush(c); /* a sender that never set the marker */
    if (!c->au_started) {
        c->au_started = 1;
        c->au_ts = ts;
    }

    p += h;
    n -= h;
    t = p[0] & 31;
    if ((t >= 1 && t <= 23) || start_code(p, n)) {
        c->in_fu = 0;
        whole_nal(c, p, n);
    } else if (t == 24) { /* STAP-A */
        size_t o = 1;
        while (o + 2 <= n) {
            size_t sz = ((size_t)p[o] << 8) | p[o + 1];
            o += 2;
            if (sz == 0 || o + sz > n) {
                c->au_bad = 1;
                break;
            }
            whole_nal(c, p + o, sz);
            o += sz;
        }
    } else if (t == 28 && n >= 2) { /* FU-A */
        int start = p[1] & 0x80, end = p[1] & 0x40;
        if (start) {
            nal_begin(c, (uint8_t)((p[0] & 0xe0) | (p[1] & 0x1f)));
            c->in_fu = 1;
        } else if (!c->in_fu) {
            c->au_bad = 1; /* the start of this NAL was lost */
        }
        au_put(c, p + 2, n - 2);
        if (end)
            c->in_fu = 0;
    } else {
        c->au_bad = 1; /* STAP-B / MTAP / FU-B: not used by cameras in non-interleaved mode */
    }
    if (marker)
        au_flush(c);
}

/* ---------------- input ---------------- */

int rtsp_input(struct rtsp_client *c, const uint8_t *data, size_t len)
{
    size_t at = 0; /* handled so far: moved out once, at the end */
    if (c->state == RTSP_FAILED)
        return -1;
    if (c->in_len + len > RTSP_IN_CAP)
        return fail(c, "input buffer overflow");
    memcpy(c->in + c->in_len, data, len);
    c->in_len += len;

    for (;;) {
        const uint8_t *in = c->in + at;
        size_t have = c->in_len - at, used = 0;
        if (have == 0)
            break;
        if (in[0] == '$') {
            size_t plen;
            if (have < 4)
                break;
            plen = ((size_t)in[2] << 8) | in[3];
            if (have < 4 + plen)
                break;
            if (in[1] == 0)
                on_rtp(c, in + 4, plen);
            used = 4 + plen; /* channel 1: RTCP, ignored */
        } else {
            const char *s = (const char *)in;
            size_t i, hend = 0, clen = 0;
            char v[32];
            for (i = 3; i < have; i++)
                if (s[i] == '\n' && s[i - 1] == '\r' && s[i - 2] == '\n' && s[i - 3] == '\r') {
                    hend = i + 1;
                    break;
                }
            if (!hend) {
                if (have > 8192)
                    return fail(c, "garbage on the connection");
                break;
            }
            if (header(s, hend, "Content-Length", v, sizeof v) == 0)
                clen = (size_t)atoi(v);
            if (have < hend + clen)
                break;
            if (strncmp(s, "RTSP/", 5) == 0) {
                if (on_response(c, s, hend, s + hend, clen) != 0)
                    return -1;
            } /* a request from the server (e.g. GET_PARAMETER): ignored */
            used = hend + clen;
        }
        at += used;
    }
    if (at) {
        memmove(c->in, c->in + at, c->in_len - at);
        c->in_len -= at;
    }
    return 0;
}
