/* cicaalive: live Android Auto H.264 + AAC -> TI DM642 DSP, own dspipc writer.
 *
 * Started by the AAPlugin plugin once the video/audio path is routed (source 8 ->
 * sink 1, layer 26). Usage: cicaalive live [logfile]. Without logfile nothing is
 * written. Stops when /dev/shmem/aap.stop exists or the parent (HmiMain) exits.
 *
 * Protocol = BMW writer_dm642.so: dspipc_create dm642.0, alloc 0x840c shm, command
 * channels 0x15/0x14, stream channel 0x20, 0x8400-byte 'MPEG' packets of MRAE
 * entries, one in flight, buffer-return ack. Input = shm rings /cicaa_live
 * (avcC + length-prefixed frames) and /cicaa_audio (phone AAC), filled by libcicaa. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <ucontext.h>
#include <sys/neutrino.h>
#include <time.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include "aa_ring.h"
#include "aap_paths.h"
#include "aac_sil.h"
#include "aap_alog.h"
#include <devctl.h>
#include <sys/procfs.h>

/* PERF (perf.on, default on with logs): DSP load seen in its debug lines, host CPU */
static volatile int g_dsp_load = -1, g_dsp_load_max = -1;
static volatile unsigned long g_dsp_load_n;

/* libdspipc.so (car /lib/libdspipc.so), prototypes from decompile */
/* v48e: real call site libdspipc 0x3388..0x339a: cb(r4=channel, r5=size, r6=data, r7=user);
 * buffer-return 0x3438..0x3446: cb(r4=channel, r5=x, r6=user). (Ghidra had dropped r4.) */
typedef int (*cmd_cb)(void *ch, unsigned size, const unsigned char *data, void *user);
typedef int (*buf_cb)(void *ch, unsigned x, void *user);
typedef struct { int fd; unsigned char *ptr; int id; } dsp_mem;
int dspipc_create(const char *path, void **h);
int dspipc_destroy(void *h);
int dspipc_reboot(void *h);
int dspipc_alloc(void *h, unsigned size, dsp_mem *m);
int dspipc_free(void *h, dsp_mem *m);
int dspipc_opencommandchannel_prio(void *h, int chan, cmd_cb cb, void *user, void **ch, int prio);
int dspipc_openstreamchannel_prio(void *h, int chan, cmd_cb msg, buf_cb buf, void *user, void **ch, int prio);
int dspipc_closechannel(void *ch);
int dspipc_sendmessage(void *ch, unsigned size, void *msg);
int dspipc_senddata(void *ch, void *desc);
int dspipc_drain(void *ch);

#define PKT 0x8400
#define DATA_MAX 0x7ff8
#define ENT_MAX 123

static FILE *g_log; static struct timespec g_t0; static int g_prio, g_prio_rc;
static int g_dsp_c13;               /* argv[3] "c13": 2010 DSP 3.40, clock messages at level 60 */
static unsigned g_dbglvl = 10;      /* DSP debug level at session start (vlead_ms.txt "dbg100" -> 100) */
/* async (aap_alog.h): the line is formatted here, written to the HDD by the log thread */
static void lg(const char *f, ...)
{
    struct timespec t; va_list a; double s; char b[1024]; int n, k;
    if (!g_log) return;
    clock_gettime(CLOCK_MONOTONIC, &t);
    s = (t.tv_sec - g_t0.tv_sec) + (t.tv_nsec - g_t0.tv_nsec) / 1e9;
    n = snprintf(b, sizeof b, "%9.3f ", s);
    va_start(a, f); k = vsnprintf(b + n, sizeof b - n - 1, f, a); va_end(a);
    n = k < 0 ? n : n + k > (int)sizeof b - 2 ? (int)sizeof b - 2 : n + k;
    b[n++] = '\n';
    if (g_alog.on) alog_line(b, (unsigned)n);
    else { fwrite(b, 1, (size_t)n, g_log); fflush(g_log); }
}
static int stop_requested(void) { return access(AAP_STOP, F_OK) == 0; }
static uint64_t now_us(void)
{ struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec*1000000u + t.tv_nsec/1000u; }

/* ---------------- DSP side ---------------- */
static struct {
    void *h, *dbg, *cmd, *strm; dsp_mem mem; int have_mem;
    pthread_mutex_t mu; pthread_cond_t cv;
    volatile int buf_back, started, stopped, errors, fatal;
    uint32_t mra;
    int start_sent, pending, stream_exhausted, ack_timeout;
    int reboot_used, recovery; /* one reboot per player process, across AAC retries */
} d = { 0, 0, 0, 0, {-1, 0, 0}, 0, PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER };

/* v48d: DSP callbacks run on libdspipc's own threads (small stack, unknown size
 * semantics; writer_dm642 clamps size to 0xfe). Callback = copy <=256 bytes to a
 * queue + state flags only. No stdio here. Logger thread formats later. */
#define MQ_N 64
#define MQ_SZ 256
static struct { unsigned n, size; unsigned char b[MQ_SZ]; } mq[MQ_N];
static volatile unsigned mq_w, mq_r, mq_lost, strm_msgs;
static pthread_mutex_t mqmu = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_quit;
static int on_cmd(void *ch, unsigned size, const unsigned char *m, void *user)
{
    (void)ch;
    unsigned n = size > MQ_SZ ? MQ_SZ : size; uint32_t type = 0, code = 0;
    (void)user;
    if (!m) return -1;
    if (n >= 0x14) { memcpy(&type, m + 0x0c, 4); memcpy(&code, m + 0x10, 4); }
    pthread_mutex_lock(&mqmu);
    if (mq_w - mq_r < MQ_N) { unsigned i = mq_w % MQ_N; mq[i].n = n; mq[i].size = size; memcpy(mq[i].b, m, n); mq_w++; }
    else mq_lost++;
    pthread_mutex_unlock(&mqmu);
    if (n > 6 && m[6] == 0xe7) {
        pthread_mutex_lock(&d.mu);
        if (type == 4) d.started = 1;
        if (type == 5) d.stopped = 1;
        /* Every AVP_EVENT_ERROR ends the DSP session; live_session() then opens a new
           one. Car finding: after a non-fatal stream error the old "resync" (header +
           wait for IDR) often left the picture frozen until AA was reconnected, while a
           fresh DSP session recovers in about a second (one short flicker). */
        if (type == 3) { d.errors++; d.fatal = 1; (void)code; }
        pthread_cond_broadcast(&d.cv);
        pthread_mutex_unlock(&d.mu);
    }
    return 0;
}
static int on_strm(void *ch, unsigned size, const unsigned char *m, void *u) { (void)ch; (void)size; (void)m; (void)u; strm_msgs++; return 0; }
static int on_buf(void *ch, unsigned x, void *u)
{ (void)ch; (void)x; (void)u; pthread_mutex_lock(&d.mu); d.buf_back = 1; pthread_cond_broadcast(&d.cv); pthread_mutex_unlock(&d.mu); return 0; }
/* v48f: DSP starts its A/V clock only when the video ES pipe is full (no audio
 * stream) -> ~30 s with tiny AA P-frames. We prefill with H.264 filler NALs
 * (type 12, ignored by decoders) and, once "StartRefClk" is seen, give frames
 * PTS = arrival - clock_start + 150 ms so they show right after arrival. */
static volatile int g_clk, g_afull;
static volatile uint64_t g_clk_us;
static ring_hdr *g_ring;                  /* set in live() */

/* Decode-error watch (issue 26: "melting" picture until a full-screen change). AA sends
 * only P frames after its first IDR. When the DSP decoder hits a broken or missing
 * reference ("Video Decode Error=0x...: ..." / "Video Decoding Error") or drops data before decoding (avSync
 * "Skip frame (n bytes)", "Discard n Bytes", "Frame Build skipped", stream error on the
 * NAL size), it keeps decoding from the damaged picture and the error smears until the
 * next IDR, which the phone only sends when asked. So such a message asks for a fresh IDR
 * at once (at most every 1.5 s, not while a resync is draining). "skip frame at output"
 * is a display skip after decoding and does not break references. The messages are
 * DSP debug output and the level drops to 1 with logs OFF (live.inc): dspload patches
 * the image so that "Video Decode Error=" is printed at level 1 (was 10, C1A and C13);
 * the other messages only arrive with logs ON. */
static uint32_t g_err_idr_at; static unsigned long g_err_idr;
static void decode_error_watch(const char *txt)
{
    uint32_t now;
    if (!strstr(txt, "Video Decode Error=") && !strstr(txt, "Video Decoding Error") && !strstr(txt, "avSync: Skip frame (") && !strstr(txt, "Discard ") &&
        !strstr(txt, "Frame Build skipped") && !strstr(txt, "Stream Error Nal")) return;
    now = (uint32_t)now_us();
    if (!g_clk || !g_ring || (g_err_idr && now - g_err_idr_at < 1500000u)) return;
    g_err_idr_at = now; g_err_idr++;
    g_ring->want_idr = 1;
    lg("DECODE ERROR -> IDR request %lu", g_err_idr);
}

static void mq_drain(void)
{
    for (;;) {
        unsigned char b[MQ_SZ]; unsigned n, size, i, k = 0; char txt[MQ_SZ + 1]; uint32_t type = 0, code = 0;
        pthread_mutex_lock(&mqmu);
        if (mq_r == mq_w) { pthread_mutex_unlock(&mqmu); break; }
        i = mq_r % MQ_N; n = mq[i].n; size = mq[i].size; memcpy(b, mq[i].b, n); mq_r++;
        pthread_mutex_unlock(&mqmu);
        if (n >= 0x14) { memcpy(&type, b + 0x0c, 4); memcpy(&code, b + 0x10, 4); }
        for (i = 0x10; i < n; i++)
            if (b[i] >= 32 && b[i] < 127) txt[k++] = (char)b[i]; else if (k && txt[k-1] != ' ') txt[k++] = ' ';
        txt[k] = 0;
        {   /* PERF: DSP load from the debug line prefix "nnn:sss.mmm:(NNN%)" */
            const char *q = strstr(txt, ":(");
            if (q && q[2] >= '0' && q[2] <= '9') {
                int v = atoi(q + 2);
                if (v >= 0 && v <= 100) { g_dsp_load = v; if (v > g_dsp_load_max) g_dsp_load_max = v; g_dsp_load_n++; }
            }
        }
        if (!g_clk && (strstr(txt, "StartRefClk") || strstr(txt, "AVPipeReady"))) {
            g_clk_us = now_us(); g_clk = 1; lg("CLOCK STARTED (DSP pipe ready) -> live PTS");
        }
        if (!g_afull && strstr(txt, "Audio Pipe ES buffer is Full")) { g_afull = 1; lg("AUDIO PIPE FULL seen"); }
        decode_error_watch(txt);
        if (n > 6 && b[6] == 0xe7 && type == 3) lg("DSP AVP_EVENT_ERROR code=%u", (unsigned)code);
        else if (n > 6 && b[6] == 0xe7 && type == 4) lg("DSP AVP_EVENT_STARTED");
        else if (n > 6 && b[6] == 0xe7 && type == 5) lg("DSP AVP_EVENT_STOPPED");
        else if (type == 1) ;          /* DSP progress messages (~20/s, binary payload): not logged */
        else if (k > 3) lg("DSP(%02x/%u size=%u) %s", n > 6 ? b[6] : 0, (unsigned)type, size, txt);
        else lg("DSP msg id=0x%02x type=%u size=%u", n > 6 ? b[6] : 0, (unsigned)type, size);
    }
    if (mq_lost) { lg("DSP msgs lost=%u", (unsigned)mq_lost); mq_lost = 0; }
}
static void *logger(void *u) { (void)u; while (!g_quit) { mq_drain(); usleep(50000); } mq_drain(); return 0; }
/* SIGSEGV/SIGBUS: async-safe line with fault address, then exit 139. */
static int g_logfd = -1;
static void hexw(char *o, unsigned v) { int i; for (i = 7; i >= 0; i--) { o[i] = "0123456789abcdef"[v & 15]; v >>= 4; } }
static void cm_emergency(void);
static void on_term(int sig) { alog_crash(g_logfd); cm_emergency(); _exit(128 + sig); }
static void on_fault(int sig, siginfo_t *si, void *ctx)
{
    char b[64] = "CRASH sig=00 addr=0x00000000 pc=0x00000000\n";
    b[10] = (char)('0' + sig / 10); b[11] = (char)('0' + sig % 10);
    hexw(b + 20, si ? (unsigned)si->si_addr : 0);
#ifdef GET_REGIP
    hexw(b + 34, ctx ? (unsigned)GET_REGIP(&((ucontext_t *)ctx)->uc_mcontext.cpu) : 0);
#else
    (void)ctx;
#endif
    alog_crash(g_logfd);      /* the lines the log thread has not written yet */
    if (g_logfd >= 0) write(g_logfd, b, 43);
    cm_emergency();   /* L1 and the capture back to the CIC, else the screen stays black */
    _exit(139);
}

/* 128-byte command block, checksum = sum of words over header+payload (4-aligned) */
static int send_cmd(const char *name, unsigned id, const void *payload, unsigned len)
{
    uint32_t b[32]; unsigned char *c = (unsigned char *)b; unsigned al = (len + 3) & ~3u, i; uint32_t sum = 0; int rc;
    memset(b, 0, sizeof b);
    c[2] = 0xff; c[3] = 0xff; c[4] = 0xad; c[6] = (unsigned char)id; c[7] = (unsigned char)(id >> 8);
    c[8] = 2; c[10] = (unsigned char)len; c[11] = (unsigned char)(len >> 8);
    if (len) memcpy(c + 12, payload, len);
    for (i = 0; i < (al + 12) / 4; i++) sum += b[i];
    memcpy(c + 12 + al, &sum, 4);
    rc = dspipc_sendmessage(d.cmd, al + 0x10, b);
    lg("CMD %s id=0x%x len=%u rc=%d", name, id, len, rc);
    return rc;
}
static int cmd_u32(const char *name, unsigned id, uint32_t v) { return send_cmd(name, id, &v, 4); }

static int dsp_open(void)
{
    int rc; unsigned char lvl[4] = {(unsigned char)g_dbglvl, 0, 0, 0};
    rc = dspipc_create("/dev/dspipc/dm642.0/", &d.h); lg("dspipc_create rc=%d h=%p", rc, d.h); if (rc) { d.h = 0; return -1; } /* create may leave 2 in the output */
    rc = dspipc_alloc(d.h, 0x840c, &d.mem); lg("dspipc_alloc rc=%d ptr=%p id=%d", rc, (void *)d.mem.ptr, d.mem.id); if (rc) return -1;
    d.have_mem = 1; memset(d.mem.ptr, 0xff, 0x840c);
    rc = dspipc_opencommandchannel_prio(d.h, 0x15, on_cmd, &d, &d.dbg, 10); lg("open dbg 0x15 rc=%d", rc);
    rc = dspipc_opencommandchannel_prio(d.h, 0x14, on_cmd, &d, &d.cmd, 10); lg("open cmd 0x14 rc=%d", rc); if (rc) return -1;
    { int t, busy = 0; for (t = 0; t < 20; t++) {
        if (stop_requested()) return -1;
        rc = dspipc_openstreamchannel_prio(d.h, 0x20, on_strm, on_buf, &d, &d.strm, 10); lg("open stream 0x20 rc=%d try=%d", rc, t);
        if (!rc) break;
        d.strm = 0;
        if (rc == 29) ++busy;
        if (t < 19) usleep(250000);
      }
      if (busy == 20) d.stream_exhausted = 1;
    }
    if (rc) return -1;
    send_cmd("SetDbgLvl", 0x82, lvl, 4);
    send_cmd("GetBinInfo", 0x80, 0, 0);
    return 0;
}
static int dsp_start(void)
{
    struct timespec t;
    cmd_u32("MuteRampUp", 0xa2, 0x40000);
    cmd_u32("MuteRampDown", 0xa3, 10);
    cmd_u32("MuteTrigger", 0xa4, 0);
    if (send_cmd("Start", 0xe1, 0, 0)) return -1;
    d.start_sent = 1;
    clock_gettime(CLOCK_REALTIME, &t); t.tv_sec += 2;
    pthread_mutex_lock(&d.mu);
    while (!d.started) if (pthread_cond_timedwait(&d.cv, &d.mu, &t)) break;
    pthread_mutex_unlock(&d.mu);
    lg("START wait started=%d", d.started);
    cmd_u32("SetPlaySpeed", 0xed, 100);
    send_cmd("Resume", 0xe8, 0, 0);
    return 0;
}
static void dsp_close(void)
{
    int drain = 0, stream = 0, cmd = 0, dbg = 0, mem = 0, destroy = 0;
    /* A failed open of 0x20 does not own playback. Never Stop another session.
       A STOPPED event can also arrive during Start: discard that stale state. */
    if (d.cmd && d.start_sent) {
        pthread_mutex_lock(&d.mu); d.stopped = 0; pthread_mutex_unlock(&d.mu);
        send_cmd("Stop", 0xe2, 0, 0);
        usleep(300000);
        if (d.pending) {
            struct timespec until;
            clock_gettime(CLOCK_REALTIME, &until); ++until.tv_sec;
            pthread_mutex_lock(&d.mu);
            while (!d.buf_back)
                if (pthread_cond_timedwait(&d.cv, &d.mu, &until)) break;
            pthread_mutex_unlock(&d.mu);
        }
        if (d.strm) drain = dspipc_drain(d.strm);
        /* Like writer_dm642 dspIntSendData, act while we still own the stream.
           A failed open (29) alone gives no authority to reboot the decoder. */
        if (d.ack_timeout && d.pending && d.strm && d.h && drain == 8) {
            int stuck;
            pthread_mutex_lock(&d.mu);
            stuck = !d.buf_back && !d.stopped && !d.fatal;
            pthread_mutex_unlock(&d.mu);
            if (stuck && !stop_requested()) {
                d.recovery = -1;
                if (!d.reboot_used) {
                    int result;
                    d.reboot_used = 1;
                    result = dspipc_reboot(d.h);
                    lg("DM642 buffer timeout: reboot rc=%d", result);
                    if (!result) d.recovery = 1;
                } else lg("DM642 reboot budget exhausted");
            }
        }
    }
    if (d.strm) stream = dspipc_closechannel(d.strm);
    if (d.cmd) cmd = dspipc_closechannel(d.cmd);
    if (d.dbg) dbg = dspipc_closechannel(d.dbg);
    if (d.have_mem) mem = dspipc_free(d.h, &d.mem);
    if (d.h) destroy = dspipc_destroy(d.h);
    if (d.recovery > 0 && (stream || cmd || dbg || mem || destroy)) {
        lg("DM642 incomplete cleanup after reboot: exit player");
        d.recovery = -1;
    }
    lg("DSP release start=%d stopped=%d pending=%d returned=%d drain=%d stream=%d cmd=%d dbg=%d free=%d destroy=%d",
       d.start_sent, d.stopped, d.pending, d.buf_back, drain, stream, cmd, dbg, mem, destroy);
    d.h = d.dbg = d.cmd = d.strm = 0; d.have_mem = 0;
    lg("DSP closed");
}

/* ---------------- packet builder (MmInp* layout) ---------------- */
static struct { uint32_t dlen, n; } pk;
static unsigned char *P(void) { return d.mem.ptr; }
static void pkt_reset(void)
{
    unsigned char *p = P();
    memset(p, 0xff, PKT);
    memcpy(p, "MPEG", 4);
    memset(p + 0x8000, 0, 0x24);
    pk.dlen = pk.n = 0;
}
static int pkt_flush(void)
{
    unsigned char *p = P(); uint32_t v; struct { uint32_t n, flags; struct { uint32_t size, off; int id; } r[8]; } desc;
    struct timespec t; int rc, ok;
    if (!pk.n) return 0;
    v = pk.dlen; memcpy(p + 4, &v, 4);
    v = ENT_MAX; memcpy(p + 0x800c, &v, 4);
    memcpy(p + 0x8010, &pk.n, 4);
    v = ++d.mra; memcpy(p + 0x8014, &v, 4);
    memset(&desc, 0, sizeof desc);
    desc.n = 2; desc.flags = 1;
    desc.r[0].size = 0x8000; desc.r[0].off = 0; desc.r[0].id = d.mem.id;
    desc.r[1].size = 0x400;  desc.r[1].off = 0x8000; desc.r[1].id = d.mem.id;
    pthread_mutex_lock(&d.mu); d.buf_back = 0; pthread_mutex_unlock(&d.mu);
    rc = dspipc_senddata(d.strm, &desc);
    if (rc) { lg("senddata mra=%u rc=%d", (unsigned)d.mra, rc); return -1; }
    /* Check for a disconnect only on slow returns, off the normal frame path. */
    d.pending = 1;
    clock_gettime(CLOCK_REALTIME, &t);
    {
        int ticks;
        for (ticks = 0; ticks < 40; ++ticks) {
            t.tv_nsec += 250000000L;
            if (t.tv_nsec >= 1000000000L) { t.tv_nsec -= 1000000000L; ++t.tv_sec; }
            pthread_mutex_lock(&d.mu);
            rc = 0;
            while (!d.buf_back && !d.fatal && !rc)
                rc = pthread_cond_timedwait(&d.cv, &d.mu, &t);
            ok = d.buf_back;
            pthread_mutex_unlock(&d.mu);
            if (ok || d.fatal || rc != ETIMEDOUT || stop_requested()) break;
        }
        if (!ok) d.ack_timeout = ticks == 40 && rc == ETIMEDOUT && !d.fatal && !stop_requested();
    }
    if (!ok) {
        lg("buffer return %s mra=%u entries=%u data=%u wait_rc=%d",
           stop_requested() ? "STOP" : d.fatal ? "FATAL" : rc == ETIMEDOUT ? "TIMEOUT" : "ERROR",
           (unsigned)d.mra, (unsigned)pk.n, (unsigned)pk.dlen, rc);
        return -1;
    }
    d.pending = 0;
    if (d.mra <= 3 || d.mra % 300 == 0) lg("PKT mra=%u entries=%u data=%u", (unsigned)d.mra, (unsigned)pk.n, (unsigned)pk.dlen);
    pkt_reset();
    return 0;
}
static int ent(uint32_t a, uint32_t b)
{
    unsigned char *p = P();
    if (pk.n >= ENT_MAX && pkt_flush()) return -1;
    memcpy(p + 0x8024 + 8 * pk.n, &a, 4); memcpy(p + 0x8024 + 8 * pk.n + 4, &b, 4); pk.n++;
    return 0;
}
static int prop(unsigned type, unsigned sub, uint32_t val) { return ent(val, 0x80000000u | (type << 24) | (sub & 0xffffff)); }
static int data(const unsigned char *s, uint32_t len)
{
    while (len) {
        uint32_t room = DATA_MAX - pk.dlen, c;
        if (!room || pk.n >= ENT_MAX) { if (pkt_flush()) return -1; continue; }
        c = len < room ? len : room;
        memcpy(P() + 8 + pk.dlen, s, c);
        if (ent(pk.dlen, c)) return -1;      /* ent may flush only before writing; entry ok */
        pk.dlen += c; s += c; len -= c;
    }
    return 0;
}

#include "carmine.inc"

/* ---------------- 1 MiB boundary of the DSP video buffer ----------------
 * Car finding (2026-11): the DM642 firmware keeps the video elementary stream in a
 * 1 MiB ring. A NAL unit that straddles the 1 MiB wrap is decoded wrongly: freezes,
 * flicker or block artefacts, and in the log an AVP_EVENT_ERROR roughly every 1-2 min
 * with a static map (small P-frames, so the wrap is hit at regular intervals).
 * Fix: count the stream bytes the DSP stores (avcC + NAL data) and, when a frame ends
 * in the last 60 KB before a 1 MiB boundary, append an H.264 filler NAL (type 12,
 * ignored by the decoder) that runs 4 KB past the boundary. The next frame then always
 * starts behind the boundary, even if the count is a few bytes off. Frames larger than
 * 60 KB could still cross it; with AA at 800x480 none was seen. Result in the car:
 * zero DSP errors over long drives ("PAD <n> -> <pos>" lines in cicaalive.log).
 * The counting (only avcC and NAL bytes, reset at the first packet of a DSP session)
 * is exactly what was tested; it was found empirically, not from DSP documentation. */
#define VBUF_RING   0x100000u        /* DSP video ring size */
#define VBUF_GUARD  0xf000u          /* frame ends closer than this to the wrap -> pad */
#define VBUF_OVER   0x1000u          /* filler runs this far past the wrap */
static uint32_t g_vpos;              /* bytes stored in the DSP video ring this session */
static unsigned char g_filler[VBUF_GUARD + VBUF_OVER];
/* A large HD IDR can exceed the usual 60 KiB wrap guard. Move the
 * boundary into filler before sending it. Keep each filler below 64 KiB. */
static int video_pad(uint32_t rem)
{
    uint32_t left = rem + VBUF_OVER;
    while (left) {
        uint32_t pad = left > sizeof g_filler ? VBUF_GUARD - VBUF_OVER : left;
        memset(g_filler, 0xff, pad);
        g_filler[0] = g_filler[1] = 0;
        g_filler[2] = (unsigned char)((pad - 4) >> 8);
        g_filler[3] = (unsigned char)(pad - 4);
        g_filler[4] = 12; g_filler[pad-1] = 0x80;
        if (data(g_filler, pad)) return -1;
        g_vpos += pad; left -= pad;
    }
    lg("PAD -> %u", (unsigned)g_vpos);
    return 0;
}
static int video_data(const unsigned char *s, uint32_t len)
{
    uint32_t rem = (0u - g_vpos) & (VBUF_RING - 1);
    if (rem && len > rem && video_pad(rem)) return -1;
    if (data(s, len)) return -1;
    g_vpos += len;
    rem = (0u - g_vpos) & (VBUF_RING - 1);
    return rem < VBUF_GUARD ? video_pad(rem) : 0;
}

static int send_header(const uint8_t *avcc, uint32_t n, unsigned w, unsigned h)
{
    /* exact 92-byte blob from capture (words LE); host pointers at 0x00/0x58 kept */
    static const uint32_t tpl[23] = {
        0x0805f258, 0, 0x00010000, 0, 0, 0, 0, 0x01e00320, 0x00480000, 0x00480000, 0, 1,
        0, 0, 0, 0, 0, 0, 0, 0x00180000, 0x0000ffff, 0x20, 0x0805e1a8 };
    unsigned char blob[92];
    memcpy(blob, tpl, sizeof blob);
    blob[0x1c] = (unsigned char)w; blob[0x1d] = (unsigned char)(w >> 8);
    blob[0x1e] = (unsigned char)h; blob[0x1f] = (unsigned char)(h >> 8);
    memcpy(blob + 0x54, &n, 4);
    if (prop(121, 3, 0) || prop(121, 0x20, 0x80000002u) || prop(121, 0x21, 0x41564331u) ||
        prop(121, 0x24, 0x1f) || prop(30, 0, 2) || data(blob, sizeof blob) ||
        prop(121, 3, 0) || data(avcc, n)) return -1;
    if (d.mra == 0) g_vpos = 0;      /* first packet of this DSP session: empty ring */
    g_vpos += n;
    lg("HEADER avcC=%u %ux%u", (unsigned)n, w, h);
    cm_session(w, h, avcc, n);
    return 0;
}

/* v52: v51 car: SEI prefill never starts the clock (DSP sits in waitForAudioData).
 * DVD sessions start via "Audio Pipe ES buffer is Full" -> AVPipeReady -> StartRefClk Audio.
 * So we add a silent AAC-LC 48 kHz stereo track (format exactly as writer_dm642 capture
 * car_logs/v46: 0x79/4 select, 0x79/0x20=0x80000004, 0x21='M4AC', 0x22=2, 0x23=48000,
 * 0x1e=1 + 5-byte ASC; frames 0x79/4 + 0x0f PTS us). Frames padded with FIL to 546 B. */
#include "live.inc"

int main(int argc, char **argv)
{
    const char *logp = argc > 2 && argv[2][0] ? argv[2] : 0; int rc;
    clock_gettime(CLOCK_MONOTONIC, &g_t0);
    g_log = logp ? fopen(logp, "a") : 0;
    signal(SIGPIPE, SIG_IGN);
    if (g_log) { fflush(g_log); g_logfd = fileno(g_log); alog_open(g_log); }
    {   /* the CarPlay port's priority for this loop (its rtprio.txt): 13, SCHED_RR, above HmiMain's
           threads and the log thread (10); the threads made below inherit it */
        struct sched_param sp; int pol, rc;
        pthread_getschedparam(pthread_self(), &pol, &sp);
        sp.sched_priority = 13;
        rc = pthread_setschedparam(pthread_self(), SCHED_RR, &sp);
        pthread_getschedparam(pthread_self(), &pol, &sp);
        g_prio_rc = rc; g_prio = sp.sched_priority;
    }
    { struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = on_fault; sa.sa_flags = SA_SIGINFO;
      sigaction(SIGSEGV, &sa, 0); sigaction(SIGBUS, &sa, 0); sigaction(SIGILL, &sa, 0); sigaction(SIGFPE, &sa, 0); }
    signal(SIGTERM, on_term); signal(SIGINT, on_term); signal(SIGHUP, on_term);
    atexit(cm_emergency);
    { pthread_t lt; pthread_create(&lt, 0, logger, 0); }
    lg("cicaalive " AAP_VERSION " start pid=%d priority %d%s, log %s", getpid(), g_prio, g_prio_rc ? " (13 refused)" : "",
       g_alog.on ? "async" : "direct");
    g_dsp_c13 = argc > 3 && !strcmp(argv[3], "c13");
    rc = live(0);
    cm_stop();
    g_quit = 1; usleep(120000); mq_drain();
    lg("cicaalive exit rc=%d", rc);
    alog_close();
    if (g_log) fclose(g_log);
    return rc;
}
