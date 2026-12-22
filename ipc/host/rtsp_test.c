/* The keepalive of rtsp_client.c: sent only to a server that announced a session timeout, at half that time. */
#include <stdio.h>
#include <string.h>

#include "rtsp/rtsp_client.h"

static int g_sent;
static int on_send(void *a, const char *b, size_t n) { (void)a; (void)b; (void)n; g_sent++; return 0; }
static void on_au(void *a, const uint8_t *d, size_t n, int i, uint32_t t) { (void)a; (void)d; (void)n; (void)i; (void)t; }
static void on_params(void *a, const uint8_t *s, size_t n, const uint8_t *p, size_t m) { (void)a; (void)s; (void)n; (void)p; (void)m; }

static int check(const char *session, unsigned minute_ms, int want)
{
    static struct rtsp_client c;
    struct rtsp_cb cb;
    char r[512];
    uint32_t t;
    const char *sdp = "v=0\r\nm=video 0 RTP/AVP 96\r\na=rtpmap:96 H264/90000\r\na=control:streamid=0\r\n";
    memset(&cb, 0, sizeof cb);
    cb.send = on_send; cb.au = on_au; cb.params = on_params;
    if (rtsp_init(&c, "rtsp://10.0.0.1:8554/live", &cb) || rtsp_start(&c, 1000)) return 1;
#define ANSWER(...) do { snprintf(r, sizeof r, __VA_ARGS__); if (rtsp_input(&c, (uint8_t *)r, strlen(r))) return 1; } while (0)
    ANSWER("RTSP/1.0 200 OK\r\nCSeq: 1\r\n\r\n");
    ANSWER("RTSP/1.0 200 OK\r\nCSeq: 2\r\nContent-Length: %u\r\n\r\n%s", (unsigned)strlen(sdp), sdp);
    ANSWER("RTSP/1.0 200 OK\r\nCSeq: 3\r\nSession: %s\r\nTransport: RTP/AVP/TCP;unicast;interleaved=0-1\r\n\r\n", session);
    ANSWER("RTSP/1.0 200 OK\r\nCSeq: 4\r\n\r\n");
    if (c.state != RTSP_PLAYING) return 1;
    g_sent = 0;
    for (t = 1000; t <= 1000 + minute_ms; t += 100) rtsp_tick(&c, t);
    printf("%s keepalive, Session: %-14s %d requests in 60 s (want %d)\n", g_sent == want ? "ok  " : "FAIL", session, g_sent, want);
    return g_sent != want;
}

int main(void)
{
    int bad = check("42", 60000, 0);
    bad |= check("42;timeout=60", 60000, 3);
    bad |= check("42;timeout=10", 60000, 12);
    return bad;
}
