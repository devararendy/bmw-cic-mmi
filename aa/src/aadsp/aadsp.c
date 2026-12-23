/* aadsp: AAPlugin's helper for the CIC music DSP (dra300).
 *
 *   aadsp aux probe|dec2|aux1 [log]   AUX-in connection 0x80 -> dra300 decoder 3 and back
 *   aadsp ring <decoder 1..3> [log]   session writer: AA media PCM (aring ch0) with the system
 *                                     sounds mixed in -> decoder, silence while idle, until SIGTERM
 *   aadsp tone <decoder> <beeps> <seconds> [log]   test: beeps, then a 660 Hz tone
 *
 * Writer protocol = BMW mmipc_writer.so (car-proven 2026-12-04, issue 41): dspipc_create
 * dra300.0, two 0x8000 shm buffers, command channel + stream channel per decoder, 112-byte
 * commands (F0, decoder, id, type 2, length, payload, word sum), ResetConsumedBytes / Stop /
 * PushPull / Start(1, WAVE), then packs: 32-byte header (00 00 01 BA 80 00, length,
 * 01 89 C3 F8, WAVE, first, 2 ch, 16 bit, rate, timestamp) + LE stereo samples.
 * tone: push mode, 40 ms packs. ring: pull mode as the CarPlay port (see "ring mode" below).
 *
 * AUX-in: CicHighEceUsaSecond (the audio manager) keeps its source table as BMW
 * reference-counted strings on its heap. The AUX-in source names its input "AUX1" (analog line
 * in). Writing "DEC2" over it (same length: dra300 decoder index 2 = decoder 3) makes 0x80 play
 * what "ring 3" streams: a path to the speakers no CIC player uses (0x9A + decoder 1 is shared
 * with the CIC's own HDD player).
 * String body (4-byte aligned) H: u32 H+0 references 2..256 (1 = temporary copy, left alone),
 * u32 H+4 capacity 4..256, u32 H+8 length == 4, u32 H+12 length again, u8 H+16 flags (kept),
 * H+17 "AUX1\0". Only private writable heap after Second's ELF image is searched, in 256 KB
 * reads with a pause between them: CicHighEceUsaSecond is watchdog supervised.
 *   dec2  AUX1 -> DEC2, addresses to /dev/shmem/aap.aux (RAM: gone after a reset)
 *   aux1  AUX1 back at those addresses (only where DEC2 still is)
 *   probe counts AUX1 / DEC2 bodies, changes nothing
 * Exit codes of aux: 0 ok, 2 usage, 3 no CicHighEceUsaSecond, 4 no AUX1 body, 5 too many
 * bodies, 6 I/O error, 7 state file does not fit the memory. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <dirent.h>
#include <errno.h>
#include <devctl.h>
#include <sys/mman.h>
#include <sys/procfs.h>
#include <stdint.h>
#include <pthread.h>
#include <sched.h>
#include "../libcicaa/aa_aring.h"
#include "../common/aap_paths.h"
#include "../common/aap_alog.h"

static FILE *g_log;
static struct timespec g_t0;
static unsigned now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (unsigned)((t.tv_sec - g_t0.tv_sec) * 1000 + (t.tv_nsec - g_t0.tv_nsec) / 1000000);
}
/* async (aap_alog.h) once alog_open ran (ring mode); direct before that and in the short modes */
static void lg(const char *f, ...)
{
    va_list a; char b[512]; int n, k;
    if (!g_log) return;
    n = snprintf(b, sizeof b, "%6u ", now_ms());
    va_start(a, f); k = vsnprintf(b + n, sizeof b - n - 1, f, a); va_end(a);
    n = k < 0 ? n : n + k > (int)sizeof b - 2 ? (int)sizeof b - 2 : n + k;
    b[n++] = '\n';
    if (g_alog.on) alog_line(b, (unsigned)n);
    else { fwrite(b, 1, (size_t)n, g_log); fflush(g_log); }
}

/* ======================= dra300 writer ======================= */
typedef int (*cmd_cb)(void *ch, unsigned size, const unsigned char *data, void *user);
typedef int (*buf_cb)(void *ch, unsigned x, void *user);
typedef struct { int fd; unsigned char *ptr; int id; } dsp_mem;
int dspipc_create(const char *path, void **h);
int dspipc_destroy(void **h);
int dspipc_alloc(void *h, unsigned size, dsp_mem *m);
int dspipc_free(void *h, dsp_mem *m);
int dspipc_opencommandchannel_prio(void *h, int chan, cmd_cb cb, void *user, void **ch, int prio);
int dspipc_openstreamchannel_prio(void *h, int chan, cmd_cb msg, buf_cb buf, void *user, void **ch, int prio);
int dspipc_closechannel(void *ch);
int dspipc_sendmessage(void *ch, unsigned size, void *msg);
int dspipc_senddata(void *ch, void *desc);
int dspipc_drain(void *ch);

#define RATE 48000u
#define FRAMES_PER_PACK 1920u      /* 40 ms */
#define SLOT 0x2000u               /* 4 slots per 0x8000 buffer, 8 in flight */

static void lhex(const char *tag, const unsigned char *p, unsigned n)
{
    unsigned i;
    char b[192]; int k;
    if (!g_log) return;
    k = snprintf(b, sizeof b, "%6u %s n=%u", now_ms(), tag, n);
    for (i = 0; i < n && i < 48; ++i) k += snprintf(b + k, sizeof b - k, "%s%02x", (i & 3) ? "" : " ", p[i]);
    b[k++] = '\n';
    if (g_alog.on) alog_line(b, (unsigned)k);
    else { fwrite(b, 1, (size_t)k, g_log); fflush(g_log); }
}

/* DSP callbacks run on libdspipc threads: only counters here, the replies are logged as they come. */
static volatile unsigned g_returned, g_replies;
/* Ring mode: replies to commands we did not send = somebody else (the CIC's own HDD
 * player, car test: ResetConsumedBytes + Stop on dec 1 18 s / 2 s after 0x9A) took
 * the decoder; the main loop then starts it again. */
static volatile unsigned g_expect, g_kicked;
static int on_msg(void *ch, unsigned size, const unsigned char *data, void *user)
{
    (void)ch; (void)user;
    g_replies++;
    if (data && size >= 8 && data[4] == 0xf0) {
        unsigned id = data[6] | (data[7] << 8);
        if (id == g_expect) g_expect = 0;
        else if (id == 0xa4 || id == 0xd0) g_kicked++;
    }
    if (data) lhex((const char *)"DSP<", data, size);
    return 0;
}
static int on_buf(void *ch, unsigned x, void *user) { (void)ch; (void)x; (void)user; g_returned++; return 0; }

static void *g_h, *g_cmd, *g_strm;
static dsp_mem g_mem[2];
static int g_nmem;
static unsigned char g_dec;

static void sleep_ms(unsigned ms) { usleep(ms * 1000u); }

static int command(const char *name, unsigned id, const unsigned char *pl, unsigned len)
{
    unsigned int w[28];
    unsigned char *c = (unsigned char *)w;
    unsigned aligned = (len + 3u) & ~3u, i, sum = 0;
    int rc;
    memset(w, 0, sizeof w);
    c[2] = 0xff; c[3] = 0xff; c[4] = 0xf0; c[5] = g_dec;
    c[6] = (unsigned char)id; c[7] = (unsigned char)(id >> 8);
    c[8] = 2;
    c[10] = (unsigned char)len; c[11] = (unsigned char)(len >> 8);
    if (len) memcpy(c + 12, pl, len);
    for (i = 0; i < (12u + aligned) / 4u; ++i) sum += w[i];
    memcpy(c + 12 + aligned, &sum, 4);
    g_expect = id;
    rc = dspipc_sendmessage(g_cmd, sizeof w, w);
    lg("CMD %s 0x%02x rc=%d", name, id, rc);
    sleep_ms(200);
    return rc;
}

static int dsp_open_cb(int dec, buf_cb bcb)
{
    static const int chans[3][2] = {{0x12, 0x20}, {0x14, 0x21}, {0x15, 0x22}};
    int rc, i, t;
    g_dec = (unsigned char)(dec - 1);
    rc = dspipc_create("/dev/dspipc/dra300.0/", &g_h);
    lg("create rc=%d", rc);
    if (rc) { g_h = 0; return -1; }
    for (i = 0; i < 2; ++i) {
        rc = dspipc_alloc(g_h, 0x8000, &g_mem[i]);
        lg("alloc[%d] rc=%d id=%d", i, rc, g_mem[i].id);
        if (rc) return -1;
        g_nmem = i + 1;
    }
    rc = dspipc_opencommandchannel_prio(g_h, chans[dec - 1][0], on_msg, 0, &g_cmd, 17);
    lg("command channel 0x%02x rc=%d", chans[dec - 1][0], rc);
    if (rc) { g_cmd = 0; return -1; }
    for (t = 0; t < 10; ++t) {
        rc = dspipc_openstreamchannel_prio(g_h, chans[dec - 1][1], on_msg, bcb, 0, &g_strm, 17);
        lg("stream channel 0x%02x rc=%d try=%d", chans[dec - 1][1], rc, t);
        if (!rc) return 0;
        g_strm = 0; sleep_ms(200);
    }
    return -1;
}
static int dsp_open(int dec) { return dsp_open_cb(dec, on_buf); }
static void dsp_close(void)
{
    if (g_cmd) command("Stop", 0xa4, 0, 0);
    if (g_strm) { lg("drain rc=%d", dspipc_drain(g_strm)); lg("close stream rc=%d", dspipc_closechannel(g_strm)); }
    if (g_cmd) lg("close command rc=%d", dspipc_closechannel(g_cmd));
    while (g_nmem) { --g_nmem; lg("free rc=%d", dspipc_free(g_h, &g_mem[g_nmem])); }
    if (g_h) lg("destroy rc=%d", dspipc_destroy(&g_h));
    g_cmd = g_strm = g_h = 0;
}

/* 0.25 s beeps separated by 0.25 s, 0.5 s pause, then the tone. Quarter-wave table, 64 steps. */
static const short kQuarter[65] = {
    0, 402, 804, 1205, 1606, 2006, 2404, 2801, 3196, 3590, 3981, 4370, 4756, 5139, 5520, 5897,
    6270, 6639, 7005, 7366, 7723, 8076, 8423, 8765, 9102, 9434, 9760, 10080, 10394, 10702, 11003, 11297,
    11585, 11866, 12140, 12406, 12665, 12916, 13160, 13395, 13623, 13842, 14053, 14256, 14449, 14635, 14811, 14978,
    15137, 15286, 15426, 15557, 15679, 15791, 15893, 15986, 16069, 16143, 16207, 16261, 16305, 16340, 16364, 16379, 16384};
static short sine(unsigned phase)          /* phase: 0..2^32 = one period; amplitude ~ -6 dBFS */
{
    unsigned i = (phase >> 24) & 255u, q = i >> 6, k = i & 63u;
    short v = kQuarter[(q & 1u) ? 64u - k : k];
    return (q & 2u) ? (short)-v : v;
}
static unsigned g_pos, g_phase, g_inc, g_beeps;
static short sample(void)
{
    unsigned seg = RATE / 4u, quarter = g_pos / seg;
    short v = 0;
    if (quarter < 2u * g_beeps) { if (!(quarter & 1u)) v = sine(g_phase); }
    else if (quarter >= 2u * g_beeps + 2u) v = sine(g_phase);
    g_phase += g_inc; g_pos++;
    return v;
}
static void be32(unsigned char *p, unsigned v) { p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16); p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v; }
static unsigned pack(unsigned char *p, unsigned ts, int first)
{
    unsigned i, len = FRAMES_PER_PACK * 4u;
    static const unsigned char head[] = {0x00, 0x00, 0x01, 0xba, 0x80, 0x00};
    memset(p, 0, 32);
    memcpy(p, head, sizeof head);
    be32(p + 6, len);
    p[10] = 0x01; p[11] = 0x89; p[12] = 0xc3; p[13] = 0xf8;
    p[14] = 0x50;                       /* WAVE */
    p[15] = first ? 1 : 0;
    p[17] = 0x01; p[18] = 2; p[19] = 16;
    be32(p + 20, RATE);
    be32(p + 24, ts);
    for (i = 0; i < FRAMES_PER_PACK; ++i) {
        short s = sample();
        unsigned char *d = p + 32 + i * 4u;
        d[0] = d[2] = (unsigned char)s; d[1] = d[3] = (unsigned char)((unsigned short)s >> 8);
    }
    return 32u + len;
}

/* ---- ring mode: AA media PCM from /cicaa_audio ch0 (48 kHz stereo S16LE) ----
 * Same scheme as the CarPlay port's audio_dra300.c (bmw-cic-mmi 91ef794), car 2026-12-15: with
 * 120 ms of queue and 40 ms push packs the music stopped, made noise and came back whenever a big
 * screen update held the SH4 up.
 *   - the aring channel (256 KB = 1.37 s) is the FIFO; the level is held at TARGET (600 ms default,
 *     dra300_ms.txt) by dropping or inserting single frames (mean of two neighbours), at most one
 *     per pack; the level is smoothed between writes, evenly in time (EMA ~1.3 s);
 *   - pull mode (PushPull 0): two 32 KB buffers of 16 pseudo packs of 504 frames (168 ms each,
 *     dra300_packs.txt), so the DSP holds up to 336 ms that keep playing while the SH4 stands still;
 *     a buffer is filled when the DSP gives it back (its clock), never faster than 48015 frames/s;
 *   - underrun: what is left, then silence, the decoder keeps running; media again at TARGET;
 *   - a backlog far above TARGET (a burst after a gap) is cut back once, cleanly;
 *   - the writer runs at priority 13 (SCHED_RR), as the port's. */
static volatile int g_stop;
static void on_term(int s) { (void)s; g_stop = 1; }
static aring_hdr *g_ring;
static unsigned g_rpos, g_gen;
struct mono_mix { unsigned pos, gen, primed, bytes; short last; };
static struct mono_mix sys_mix, voice_mix;
static int mix_voice;
static void ring_attach(void)
{
    int fd; void *m;
    if (g_ring) return;
    fd = shm_open(ARING_NAME, O_RDONLY, 0);
    if (fd < 0) return;
    m = mmap(0, ARING_BYTES, PROT_READ, MAP_SHARED, fd, 0); close(fd);
    if (m == MAP_FAILED) return;
    g_ring = (aring_hdr *)m;
    if (g_ring->magic != ARING_MAGIC || g_ring->chsize != ARING_CH) { munmap(m, ARING_BYTES); g_ring = 0; return; }
    g_rpos = g_ring->wpos[0]; g_gen = g_ring->gen[0];
    voice_mix.pos = g_ring->wpos[1]; /* never replay a previous session */
    voice_mix.gen = g_ring->gen[1];
    lg("ring attached wpos=%u gen=%u", g_rpos, g_gen);
}

#define PF          504u            /* frames per pseudo pack: (0x800 - 32) / 4 */
#define PACK_BYTES  (32u + PF * 4u) /* 2048 */
#define BUF_BYTES   0x8000u
#define PACKS_MAX   (BUF_BYTES / PACK_BYTES)   /* 16 */
#define SG_MAX      7u              /* mmipc_writer sends at most 7 ranges; more packs extend the last one */
#define CEIL_RATE   48015           /* frames/s: CIC clock + 312 ppm */
#define TRIM_SETTLE_MS 400u
#define STALL_MS    2000u
#define EMA_SHIFT   7
#define RING_FRAMES (ARING_CH / 4u)

/* AA system sounds (ch6 -> ring 2, 16 kHz mono S16LE): PF/3 = 168 samples per pack, linear x3
 * upsample, added to both channels with saturation. */
static void mix_mono(short *out, int ch, struct mono_mix *q)
{
    enum { N = PF / 3u, NB = N * 2u };
    short v[N];
    unsigned avail, got = 0, i;
    if (!g_ring->active[ch] && (ch != 1 || q->pos == g_ring->wpos[ch])) { q->primed = 0; q->pos = g_ring->wpos[ch]; return; }
    if (g_ring->gen[ch] != q->gen) { q->gen = g_ring->gen[ch];
        if (ch != 1) q->pos = g_ring->wpos[ch];
        q->primed = 0; q->last = 0; }
    avail = g_ring->wpos[ch] - q->pos;
    if (avail > ARING_CH || avail > 30u * NB) { q->pos = g_ring->wpos[ch] - 6u * NB; avail = 6u * NB; }
    if (!q->primed && (avail >= 6u * NB || (ch == 1 && avail && !g_ring->active[ch]))) q->primed = 1;   /* 63 ms */
    if (!q->primed) return;
    got = avail < NB ? avail & ~1u : NB;
    memset(v, 0, sizeof v);
    {
        const uint8_t *d = aring_data(g_ring, ch);
        unsigned o = q->pos & (ARING_CH - 1), k = ARING_CH - o;
        if (k > got) k = got;
        memcpy(v, d + o, k);
        if (got > k) memcpy((uint8_t *)v + k, d, got - k);
    }
    q->pos += got; q->bytes += got;
    if (got < NB) q->primed = 0;
    for (i = 0; i < PF; ++i) {
        unsigned j = i / 3u, k = i % 3u;
        int a = j ? v[j - 1] : q->last, b = v[j], x = a + (b - a) * (int)(k + 1u) / 3;
        int l = out[2 * i] + x, r = out[2 * i + 1] + x;
        out[2 * i] = (short)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
        out[2 * i + 1] = (short)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
    }
    q->last = v[N - 1];
}

static struct {
    unsigned target, burst, band, over;     /* frames */
    int primed, reprime_under, adj_n;
    unsigned settle_at;                     /* ms, 0 = off */
    int32_t ema;                            /* level << 8 */
    /* counters (total / since the last STAT) */
    unsigned long under, drops, inserts, trims, silence, under_p, drops_p, inserts_p, trims_p, silence_p, waits_p;
    unsigned lmin, lmax; unsigned long long lsum, ln;
    unsigned wait_max, media_peak, signal_seen;
} F;

static unsigned ms_fr(unsigned ms) { return ms * (RATE / 1000u); }
static unsigned fr_ms(unsigned f) { return (unsigned)((unsigned long long)f * 1000u / RATE); }
static int media_on(void) { return g_ring && g_ring->active[0] && g_ring->codec0 != 2; }

/* frames queued; also follows stream restarts and a writer that lapped us */
static unsigned level_now(void)
{
    unsigned lv;
    if (!g_ring) ring_attach();
    if (!media_on()) { if (g_ring) g_rpos = g_ring->wpos[0]; F.primed = 0; return 0; }
    if (g_ring->gen[0] != g_gen) {
        g_gen = g_ring->gen[0]; g_rpos = g_ring->wpos[0]; F.primed = 0; F.reprime_under = 0; F.settle_at = 0;
        lg("ring new stream gen=%u: primes %u ms", g_gen, fr_ms(F.target));
    }
    lv = (g_ring->wpos[0] - g_rpos) / 4u;
    if (lv > RING_FRAMES - PF) {            /* the phone's writer lapped us: keep the newest target */
        g_rpos = g_ring->wpos[0] - F.target * 4u; F.trims++; F.trims_p++;
        lg("ring overflow (%u ms): newest %u ms kept", fr_ms(lv), fr_ms(F.target));
        lv = F.target; F.ema = (int32_t)(F.target << 8);
    }
    return lv;
}
static void drop(unsigned n) { g_rpos += n * 4u; }
static void get_frame(unsigned i, short *lr)
{
    const uint8_t *d = aring_data(g_ring, 0);
    unsigned o = (g_rpos + i * 4u) & (ARING_CH - 1);
    memcpy(lr, d + o, 4);
}
/* between writes, evenly in time: the smoothed level, and a late burst far above the target cut back */
static void level_sample(void)
{
    unsigned lv = level_now();
    if (!F.primed) return;
    F.ema += ((int32_t)(lv << 8) - F.ema) >> EMA_SHIFT;
    if (lv > F.target + F.burst + F.over) {
        drop(lv - F.target); F.trims++; F.trims_p++; F.ema = (int32_t)(F.target << 8);
        F.settle_at = now_ms() + TRIM_SETTLE_MS; if (!F.settle_at) F.settle_at = 1;
        if (F.trims <= 10 || F.trims % 50 == 0)
            lg("late burst: %u ms queued, over target %u + %u: oldest %u ms dropped (trim %lu)",
               fr_ms(lv), fr_ms(F.target), fr_ms(F.burst + F.over), fr_ms(lv - F.target), F.trims);
    }
}

/* one pack of media (or silence) into out; the port's media_take */
static void media_take(short *out)
{
    unsigned lv = level_now(), need, i, n, k;
    int adj = 0;
    memset(out, 0, PF * 4u);
    if (lv < F.lmin) F.lmin = lv;
    if (lv > F.lmax) F.lmax = lv;
    F.lsum += lv; F.ln++;
    if (!F.primed) {
        if (!media_on() || lv < F.target) { F.silence += PF; F.silence_p += PF; return; }
        lg("media prime gen=%u queue=%u ms after_under=%d", g_gen, fr_ms(lv), (int)F.reprime_under);
        if (lv > F.target + F.burst + F.band) {
            unsigned cut = lv - (F.target + F.burst / 2u);
            drop(cut); F.trims++; F.trims_p++;
            if (F.trims <= 10 || F.trims % 50 == 0)
                lg("late burst: %u ms queued at the start: oldest %u ms dropped (trim %lu)", fr_ms(lv), fr_ms(cut), F.trims);
            lv -= cut;
            F.settle_at = now_ms() + TRIM_SETTLE_MS; if (!F.settle_at) F.settle_at = 1;
        } else if (F.reprime_under) { F.settle_at = now_ms() + TRIM_SETTLE_MS; if (!F.settle_at) F.settle_at = 1; }
        F.primed = 1; F.reprime_under = 0; F.adj_n = 0; F.ema = (int32_t)(F.target << 8);
    }
    if (F.settle_at && (int)(now_ms() - F.settle_at) >= 0) {
        F.settle_at = 0;
        if (lv > F.target + F.burst / 2u + 5u * F.band) {
            unsigned keep = F.target + F.burst / 2u;
            drop(lv - keep); F.trims++; F.trims_p++; F.ema = (int32_t)(F.target << 8); F.adj_n = 0;
            if (F.trims <= 10 || F.trims % 50 == 0)
                lg("late burst: %u ms queued after it settled: oldest %u ms dropped (trim %lu)", fr_ms(lv), fr_ms(lv - keep), F.trims);
            lv = keep;
        }
    }
    {   /* drift: hold the smoothed level at the target */
        int32_t err = (F.ema >> 8) - (int32_t)F.target, mag = err < 0 ? -err : err, every;
        if (mag > (int32_t)F.band) {
            every = mag > 4 * (int32_t)F.band ? 1 : mag > 2 * (int32_t)F.band ? 4 : 16;
            if (++F.adj_n >= every) { F.adj_n = 0; adj = err > 0 ? 1 : -1; }
        } else F.adj_n = 0;
    }
    need = PF + (unsigned)adj;
    if (lv < need) {                        /* underrun: what is there, then silence; primes again */
        for (i = 0; i < lv; i++) get_frame(i, out + 2 * i);
        drop(lv);
        F.primed = 0; F.reprime_under = 1; F.settle_at = 0;
        F.under++; F.under_p++; F.silence += PF - lv; F.silence_p += PF - lv;
        if (F.under <= 20 || F.under % 50 == 0)
            lg("underrun: FIFO dry (%u frames for a pack of %u): silence until %u ms are queued (underrun %lu)",
               lv, PF, fr_ms(F.target), F.under);
        return;
    }
    k = PF / 2u;
    for (i = 0, n = 0; n < PF; i++, n++) {
        short s[2], t[2];
        get_frame(i, s);
        if (adj > 0 && i == k) {
            get_frame(i + 1, t);
            out[2 * n] = (short)(((int)s[0] + t[0]) >> 1); out[2 * n + 1] = (short)(((int)s[1] + t[1]) >> 1);
            i++; continue;
        }
        out[2 * n] = s[0]; out[2 * n + 1] = s[1];
        if (adj < 0 && i == k && n + 1 < PF) {
            get_frame(i + 1, t); n++;
            out[2 * n] = (short)(((int)s[0] + t[0]) >> 1); out[2 * n + 1] = (short)(((int)s[1] + t[1]) >> 1);
        }
    }
    drop(i);
    if (adj > 0) { F.drops++; F.drops_p++; } else if (adj < 0) { F.inserts++; F.inserts_p++; }
}

/* Car test: after the AA assistant spoke, the DSP took 8 packs per restart and then
 * stopped returning buffers (conn 0x9A no longer pulling). Restarting the decoder alone never
 * recovered, so after 2 dry restarts in a row ask the plugin to rebuild 0x9A via this flag. */
#define DRA_STALL_FLAG "/dev/shmem/aadra_stall"
static void flag_stall(void)
{
    int fd = open(DRA_STALL_FLAG, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) close(fd);
    lg("stall: asked plugin to rebuild the connection");
}
static volatile int g_busy[2];
static volatile unsigned g_unknown_ret;
/* libdspipc's buffer return: the list sent with dspipc_senddata; the buffer is known by the memory
 * id of its first range (count, flags, {size, offset, id} ...) */
static int on_buf_ring(void *ch, unsigned x, void *user)
{
    const unsigned *sg = (const unsigned *)(uintptr_t)x;
    int i;
    (void)ch; (void)user;
    g_returned++;
    if (sg) for (i = 0; i < 2; i++) if (g_busy[i] && (int)sg[4] == g_mem[i].id) { g_busy[i] = 0; return 0; }
    g_unknown_ret++;
    return 0;
}
static unsigned read_num(const char *path, unsigned def, unsigned lo, unsigned hi)
{
    FILE *f = fopen(path, "r"); unsigned v;
    if (!f) return def;
    if (fscanf(f, "%u", &v) != 1 || v < lo || v > hi) v = def;
    fclose(f);
    return v;
}
static void set_prio(int prio)
{
    struct sched_param sp; int pol, rc;
    pthread_getschedparam(pthread_self(), &pol, &sp);
    sp.sched_priority = prio;
    rc = pthread_setschedparam(pthread_self(), SCHED_RR, &sp);
    pthread_getschedparam(pthread_self(), &pol, &sp);
    lg("writer priority %d (policy %d)%s", sp.sched_priority, pol, rc ? " (requested one refused)" : "");
}
static void stat_line(unsigned span)
{
    lg("STAT %u ms: queue avg %u ms (min %u max %u, target %u, smoothed %d); underruns %lu silence %u ms; drift -%lu/+%lu; "
       "trims %lu; buffer waits %lu (longest %u ms); returned %u unknown %u; sys %u bytes; media_peak=%u",
       span, F.ln ? fr_ms((unsigned)(F.lsum / F.ln)) : 0, F.ln ? fr_ms(F.lmin) : 0, fr_ms(F.lmax), fr_ms(F.target),
       (int)fr_ms((unsigned)(F.ema > 0 ? F.ema >> 8 : 0)), F.under_p, fr_ms((unsigned)F.silence_p), F.drops_p,
       F.inserts_p, F.trims_p, F.waits_p, F.wait_max, g_returned, g_unknown_ret, sys_mix.bytes, F.media_peak);
    F.media_peak = 0;
    F.under_p = F.drops_p = F.inserts_p = F.trims_p = F.silence_p = F.waits_p = 0;
    F.lmin = 0xffffffffu; F.lmax = 0; F.lsum = F.ln = 0; F.wait_max = 0;
}

static int ring_main(int dec)
{
    unsigned restarts = 0, dry = 0, packs_per, pos_ms_frames = 0, stat_at, sent_bufs = 0, ret0;
    long long tok, ceil_cap, burst_tok;
    unsigned tok_at, signal_reported = 0;
    int rc, first = 1, cur = 0;
    signal(SIGTERM, on_term); signal(SIGINT, on_term); signal(SIGPIPE, SIG_IGN);
    if (g_log) alog_open(g_log);
    packs_per = read_num(AAP_DIR "/dra300_packs.txt", PACKS_MAX, 1, PACKS_MAX);
    memset(&F, 0, sizeof F);
    F.target = ms_fr(read_num(AAP_DIR "/dra300_ms.txt", 600, 60, 1000));
    F.burst = packs_per * PF; F.band = ms_fr(15); F.over = ms_fr(100); F.lmin = 0xffffffffu;
    lg("ring dec=%d pull: %u packs of %u frames per 32 KB buffer (%u ms), target %u ms", dec, packs_per, PF,
       fr_ms(F.burst), fr_ms(F.target));
    set_prio(13);
    /* Snapshot the live writer before the five DSP commands. Keep PCM
     * received during setup, never rewind into a previous session. */
    ring_attach();
    if (dsp_open_cb(dec, on_buf_ring)) { lg("RESULT open failed"); dsp_close(); alog_close(); return 3; }
restart:
    command("ResetConsumedBytes", 0xd0, 0, 0);
    command("Stop", 0xa4, 0, 0);
    { unsigned char pull = 0; command("PushPull", 0xc8, &pull, 1); }
    { unsigned char st[3] = {1, 0x50, 0}; command("Start", 0xa0, st, 3); }
    command("Resume", 0xa3, 0, 0);
    g_kicked = 0; g_busy[0] = g_busy[1] = 0; cur = 0; first = 1; pos_ms_frames = 0;
    F.primed = 0; F.reprime_under = 0; F.settle_at = 0;
    burst_tok = (long long)F.burst * 1000000; ceil_cap = 4 * burst_tok + (long long)PF * 1000000;
    tok = ceil_cap; tok_at = now_ms(); stat_at = now_ms(); ret0 = g_returned;
    lg("READY (restarts=%u)", restarts);
    while (!g_stop) {
        unsigned now = now_ms(), b, p, fill = 0, wait0;
        unsigned sg[2 + 3 * 8];
        unsigned char *base;
        if (g_kicked) {
            lg("decoder taken by another client (kicked=%u) -> start again", g_kicked);
            if (++restarts > 500u) { lg("RESULT too many restarts"); goto out; }
            goto restart;
        }
        if (sent_bufs >= 375u) { restarts = 0; dry = 0; sent_bufs = 0; }   /* ~60 s clean */
        /* a free buffer: the DSP's clock */
        wait0 = now;
        while (g_busy[cur] && !g_stop && !g_kicked) {
            if (now_ms() - wait0 > STALL_MS) {
                lg("buffer timeout: none back in %u ms (returned=%u) -> start again", STALL_MS, g_returned);
                if (g_returned == ret0) { if (++dry >= 2u) flag_stall(); } else dry = 0;
                if (++restarts > 500u) { lg("RESULT too many restarts"); goto out; }
                goto restart;
            }
            level_sample();
            sleep_ms(5);
        }
        if (g_stop) break;
        if (g_kicked) continue;
        if (now_ms() - wait0 > F.wait_max) F.wait_max = now_ms() - wait0;
        if (now_ms() - wait0 > 1u) F.waits_p++;
        /* ceiling: never faster than the CIC clock + 312 ppm (startup credit 4 buffers + 1 pack) */
        for (;;) {
            now = now_ms();
            tok += (long long)(now - tok_at) * CEIL_RATE * 1000; tok_at = now;
            if (tok > ceil_cap) tok = ceil_cap;
            if (tok >= burst_tok || g_stop) break;
            level_sample();
            sleep_ms(5);
        }
        /* fill the buffer: packs_per pseudo packs */
        b = (unsigned)cur; base = g_mem[b].ptr;
        memset(sg, 0, sizeof sg);
        for (p = 0; p < packs_per; p++) {
            unsigned char *h = base + fill;
            static const unsigned char head[] = {0x00, 0x00, 0x01, 0xba, 0x80, 0x00};
            memset(h, 0, 32);
            memcpy(h, head, sizeof head);
            be32(h + 6, PF * 4u);
            h[10] = 0x01; h[11] = 0x89; h[12] = 0xc3; h[13] = 0xf8;
            h[14] = 0x50; h[15] = first ? 1 : 0;
            h[17] = 0x01; h[18] = 2; h[19] = 16;
            be32(h + 20, RATE); be32(h + 24, (unsigned)((unsigned long long)pos_ms_frames * 1000u / RATE));
            media_take((short *)(h + 32));
            /* Measure music before voice/system mixing. */
            {
                unsigned peak = aring_peak(h + 32, PF * 4u);
                if (peak > F.media_peak) F.media_peak = peak;
                if (!F.signal_seen && peak > 64) {
                    F.signal_seen = 1;
                    lg("media first signal peak=%u", peak);
                }
            }
            if (g_ring) {
                mix_mono((short *)(h + 32), 2, &sys_mix);
                if (mix_voice) mix_mono((short *)(h + 32), 1, &voice_mix);
            }
            if (sg[0] < SG_MAX) {
                sg[2 + 3 * sg[0]] = PACK_BYTES; sg[3 + 3 * sg[0]] = fill; sg[4 + 3 * sg[0]] = (unsigned)g_mem[b].id;
                sg[0]++;
            } else sg[2 + 3 * (sg[0] - 1)] += PACK_BYTES;
            fill += PACK_BYTES; first = 0; pos_ms_frames += PF;
        }
        g_busy[b] = 1;                      /* before senddata: the return can come at once */
        rc = dspipc_senddata(g_strm, sg);
        if (rc) { g_busy[b] = 0; lg("RESULT senddata failed rc=%d", rc); goto out; }
        /* One event per writer. Only publish after successful submission of
         * a buffer with media above the noise threshold, before voice mixing. */
        if (F.signal_seen && !signal_reported) {
            int fd = open("/dev/shmem/aadra_signal", O_WRONLY | O_CREAT | O_TRUNC, 0666);
            if (fd >= 0) close(fd);
            signal_reported = 1;
        }
        tok -= burst_tok; sent_bufs++; cur ^= 1;
        if (now_ms() - stat_at >= 5000u) { stat_line(now_ms() - stat_at); stat_at = now_ms(); }
    }
    if (mix_voice) lg("ASN ch5 mixed bytes=%u", voice_mix.bytes);
    lg("RESULT stopped: underruns %lu, drift -%lu/+%lu, trims %lu, silence %u ms", F.under, F.drops, F.inserts, F.trims,
       fr_ms((unsigned)F.silence));
out:
    dsp_close();
    alog_close();
    if (g_log) fclose(g_log);
    return 0;
}

static int tone_main(int dec, unsigned beeps, unsigned secs)
{
    unsigned total, n = 0, start;
    int rc;
    g_beeps = beeps;
    g_inc = 660u * 89478u;              /* 2^32 / 48000 per Hz */
    total = (2u * g_beeps + 2u + 4u * secs) * (RATE / 4u);
    lg("tone dec=%d beeps=%u secs=%u", dec, g_beeps, secs);
    sleep_ms(1500);                     /* the connection request was sent just before us */
    if (dsp_open(dec)) { lg("RESULT open failed"); dsp_close(); return 3; }
    command("ResetConsumedBytes", 0xd0, 0, 0);
    command("Stop", 0xa4, 0, 0);
    { unsigned char one = 1; command("PushPull", 0xc8, &one, 1); }
    { unsigned char st[3] = {1, 0x50, 0}; command("Start", 0xa0, st, 3); }
    start = now_ms();
    while (g_pos < total) {
        unsigned slot = n & 7u, off = (slot & 3u) * SLOT, size, desc[26], wait;
        dsp_mem *m = &g_mem[slot >> 2];
        if (n >= 8u) {
            wait = now_ms();
            while (g_returned < n - 7u) {
                if (now_ms() - wait > 3000u) { lg("RESULT buffer timeout after %u packs", n); goto out; }
                sleep_ms(5);
            }
        }
        size = pack(m->ptr + off, n * 40u, n == 0);
        memset(desc, 0, sizeof desc);
        desc[0] = 1; desc[1] = 1; desc[2] = size; desc[3] = off; desc[4] = (unsigned)m->id;
        rc = dspipc_senddata(g_strm, desc);
        if (rc || n < 4u || (n & 63u) == 0) lg("data %u rc=%d returned=%u", n, rc, g_returned);
        if (rc) { lg("RESULT senddata failed rc=%d", rc); goto out; }
        n++;
        while ((int)(n * 40u - (now_ms() - start)) > 300) sleep_ms(10);
    }
    sleep_ms(600);
    lg("RESULT streamed %u ms, %u packs, %u returned, %u DSP replies", n * 40u, n, g_returned, g_replies);
out:
    dsp_close();
    if (g_log) fclose(g_log);
    return 0;
}

/* ======================= AUX-in source name ======================= */
/* Issue 44: the audio manager is CicHighEceUsaSecond on ECE/USA units and CicHighAsnSecond
 * on Japan/Asia units. Any executable named CicHigh*Second is taken. */
#define PROC_NAME   "CicHigh*Second"
#define SECOND_FILE "/dev/shmem/aap_second"
#define PROC_HEAD   "CicHigh"
#define PROC_TAIL   "Second"
static int proc_match(const char *path)
{
    const char *b = strrchr(path, '/');
    size_t k, h = sizeof PROC_HEAD - 1, t = sizeof PROC_TAIL - 1;
    b = b ? b + 1 : path; k = strlen(b);
    return k > h + t && !strncmp(b, PROC_HEAD, h) && !strcmp(b + k - t, PROC_TAIL);
}
#define STATE_FILE  "/dev/shmem/aap.aux"
#define FIND_FILE   "/dev/shmem/aap.auxfind"   /* "aux find" cache: AUX1 bodies, not renamed */
#define MAX_BODIES  4
#define CHUNK       0x40000u
#define WINDOW      0x10000000u      /* heap search: 256 MB after Second's image */
#define MAX_MAP     0x04000000u      /* skip mappings larger than 64 MB */
#define MAX_MAPS    512

static unsigned le32(const unsigned char *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24); }

/* pid of CicHighEceUsaSecond, by asking each process for the path of its executable
 * (DCMD_PROC_MAPDEBUG_BASE on /proc/<pid>/as, read-only). Car test: reading
 * /proc/<pid>/exefile found nothing; the MAPDEBUG_BASE way was run over every process of
 * this car before (CicProcDiagnostic, "usr/HBproject/CicHighEceUsaSecond", no leading
 * slash) without disturbing anything. 0 = not found, -1 = more than one. */
static int find_pid(void)
{
    DIR *d = opendir("/proc");
    struct dirent *e;
    int pid = 0, n = 0, seen = 0, opened = 0, asked = 0;
    if (!d) { lg("opendir /proc failed errno=%d", errno); return 0; }
    while ((e = readdir(d)) != 0) {
        char path[64];
        union { procfs_debuginfo info; char bytes[512]; } dbg;
        int fd, p = atoi(e->d_name);
        const char *x;
        if (p <= 1) continue;
        seen++;
        snprintf(path, sizeof path, "/proc/%d/as", p);
        fd = open(path, O_RDONLY);
        if (fd < 0) continue;
        opened++;
        memset(&dbg, 0, sizeof dbg);
        if (devctl(fd, DCMD_PROC_MAPDEBUG_BASE, &dbg, sizeof dbg, 0) == EOK) {
            asked++;
            dbg.bytes[sizeof dbg.bytes - 1] = 0;
            x = dbg.info.path;
            if (proc_match(x)) {
                pid = p; n++;
                lg("process %s: pid %d path %s", PROC_NAME, p, x);
                {   /* the plugin picks the AA voice connection by it (Asn: 0x33) */
                    int sf = open(SECOND_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
                    if (sf >= 0) { write(sf, x, strlen(x)); close(sf); }
                }
            }
        }
        close(fd);
    }
    closedir(d);
    lg("process %s: pid %d (%d found; %d processes, %d opened, %d answered)", PROC_NAME, pid, n, seen, opened, asked);
    return n == 1 ? pid : n ? -1 : 0;
}

static int rd(int fd, unsigned long a, void *b, unsigned n)
{
    if (lseek(fd, (off_t)a, SEEK_SET) == (off_t)-1) return -1;
    return read(fd, b, n) == (int)n ? 0 : -1;
}
static int wr(int fd, unsigned long a, const void *b, unsigned n)
{
    if (lseek(fd, (off_t)a, SEEK_SET) == (off_t)-1) return -1;
    return write(fd, b, n) == (int)n ? 0 : -1;
}

/* Header check of a body at H for text t (4 chars). min_refs 2 when searching. */
static int body_ok(const unsigned char *h, const char *t, unsigned min_refs)
{
    unsigned refs = le32(h), cap = le32(h + 4), len = le32(h + 8);
    return refs >= min_refs && refs <= 256 && cap >= 4 && cap <= 256 && len == 4 && le32(h + 12) == 4 &&
           !memcmp(h + 17, t, 5);
}

/* End of Second's image: its ELF header at the process base, highest PT_LOAD end. */
static unsigned long image_end(int fd)
{
    procfs_info info;
    unsigned char eh[52], ph[32];
    unsigned long base, end = 0, phoff;
    unsigned i, phnum, phentsize;
    memset(&info, 0, sizeof info);
    if (devctl(fd, DCMD_PROC_INFO, &info, sizeof info, 0) != EOK) { lg("DCMD_PROC_INFO failed"); return 0; }
    base = (unsigned long)info.base_address;
    if (rd(fd, base, eh, sizeof eh) || memcmp(eh, "\177ELF", 4)) { lg("no ELF image at base 0x%08lx", base); return 0; }
    phoff = le32(eh + 28); phnum = eh[44] | (eh[45] << 8); phentsize = eh[42] | (eh[43] << 8);
    if (phentsize < 32 || phnum > 32) return 0;
    for (i = 0; i < phnum; ++i) {
        unsigned long e;
        if (rd(fd, base + phoff + i * phentsize, ph, sizeof ph)) return 0;
        if (le32(ph) != 1) continue;                        /* PT_LOAD */
        e = le32(ph + 8) + le32(ph + 20);                   /* p_vaddr + p_memsz */
        if (e > end) end = e;
    }
    lg("image base 0x%08lx end 0x%08lx", base, end);
    return end;
}

/* Search the heap window for bodies with text t. Fills a[] (up to MAX_BODIES), returns the
 * number found (> MAX_BODIES = too many), -1 on error. */
static int search(int fd, const char *t, unsigned long *a)
{
    static procfs_mapinfo maps[MAX_MAPS];
    static unsigned char buf[CHUNK + 24];
    unsigned long from = image_end(fd), to;
    int n = 0, i, nmaps = 0, skipped = 0;
    unsigned looked = 0, t0 = now_ms();
    if (!from) return -1;
    to = from + WINDOW;
    if (devctl(fd, DCMD_PROC_MAPINFO, maps, sizeof maps, &nmaps) != EOK) { lg("MAPINFO failed"); return -1; }
    if (nmaps > MAX_MAPS) { lg("%d mappings, %d looked at", nmaps, MAX_MAPS); nmaps = MAX_MAPS; }
    for (i = 0; i < nmaps; ++i) {
        unsigned long v = (unsigned long)maps[i].vaddr, s = (unsigned long)maps[i].size, off;
        unsigned fl = maps[i].flags;
        if (v < from || v >= to) continue;
        if ((fl & MAP_TYPE) != MAP_PRIVATE || !(fl & PROT_WRITE) || (fl & (MAP_PHYS | MAP_ELF)) || s > MAX_MAP) {
            lg("  mapping left out 0x%08lx size 0x%lx flags 0x%x", v, s, fl); continue;
        }
        for (off = 0; off < s; off += CHUNK) {
            unsigned want = s - off > CHUNK + 24 ? CHUNK + 24 : (unsigned)(s - off), p;
            if (rd(fd, v + off, buf, want)) { lg("  read failed 0x%08lx", v + off); break; }
            looked += want;
            for (p = 0; p + 22 <= want && p < CHUNK; p += 4) {
                if (buf[p + 17] != (unsigned char)t[0] || buf[p + 18] != (unsigned char)t[1]) continue;
                if (!body_ok(buf + p, t, 1)) continue;
                if (le32(buf + p) < 2) { skipped++; continue; }   /* refs 1: a temporary copy */
                if (n < MAX_BODIES) a[n] = v + off + p;
                lg("  %s at 0x%08lx refs %u cap %u flags 0x%02x", t, v + off + p, le32(buf + p), le32(buf + p + 4), buf[p + 16]);
                n++;
            }
            usleep(2000);                                   /* Second is watchdog supervised */
        }
    }
    lg("search %s: %d found, %d copies skipped, %u bytes in %u ms (window 0x%08lx..0x%08lx)", t, n, skipped, looked, now_ms() - t0, from, to);
    return n;
}

static int list_read(const char *path, int *pid, unsigned long *a)
{
    FILE *f = fopen(path, "r");
    int n = 0;
    if (!f) return -1;
    if (fscanf(f, "%d", pid) != 1) { fclose(f); return -1; }
    while (n < MAX_BODIES && fscanf(f, "%lx", &a[n]) == 1) n++;
    fclose(f);
    return n;
}
static int list_write(const char *path, int pid, const unsigned long *a, int n)
{
    FILE *f = fopen(path, "w");
    int i;
    if (!f) return -1;
    fprintf(f, "%d", pid);
    for (i = 0; i < n; ++i) fprintf(f, " %08lx", a[i]);
    fputc('\n', f);
    return fclose(f);
}
static int state_read(int *pid, unsigned long *a) { return list_read(STATE_FILE, pid, a); }
static int state_write(int pid, const unsigned long *a, int n) { return list_write(STATE_FILE, pid, a, n); }
/* AUX1 bodies from the "aux find" cache when they are all still AUX1 in this Second: the
 * heap search (1-1.5 s of /proc reads) then runs at plugin start, not while AA starts. */
static int find_cached(int fd, int pid, unsigned long *a)
{
    int cpid = 0, n = list_read(FIND_FILE, &cpid, a), i;
    unsigned char h[22];
    if (n <= 0) return -1;
    if (cpid != pid) { lg("find cache of pid %d (Second restarted): searched again", cpid); unlink(FIND_FILE); return -1; }
    for (i = 0; i < n; ++i)
        if (rd(fd, a[i], h, sizeof h) || !body_ok(h, "AUX1", 1)) { lg("find cache does not fit (body %d): searched again", i); unlink(FIND_FILE); return -1; }
    lg("find cache: %d AUX1 bodies, no search", n);
    return n;
}

/* Write text t over every body of a[] that still holds text from (same header). */
static int replace(int fd, const unsigned long *a, int n, const char *from, const char *t)
{
    int i, done = 0;
    for (i = 0; i < n; ++i) {
        unsigned char h[22];
        if (rd(fd, a[i], h, sizeof h) || !body_ok(h, from, 1)) { lg("  0x%08lx: no %s there any more, left alone", a[i], from); continue; }
        if (wr(fd, a[i] + 17, t, 4) || rd(fd, a[i], h, sizeof h) || !body_ok(h, t, 1)) { lg("  0x%08lx: write %s failed", a[i], t); continue; }
        lg("  0x%08lx: %s -> %s", a[i], from, t);
        done++;
    }
    return done;
}

static int aux_main(const char *mode)
{
    unsigned long a[MAX_BODIES], s[MAX_BODIES];
    int pid, fd, n, ns, spid = 0, rc = 0;
    if (strcmp(mode, "probe") && strcmp(mode, "dec2") && strcmp(mode, "aux1") && strcmp(mode, "find")) return 2;
    lg("aux %s", mode);
    pid = find_pid();
    if (pid <= 0) { lg("RESULT 3 no single %s", PROC_NAME); return 3; }
    ns = state_read(&spid, s);
    if (ns >= 0 && spid != pid) { lg("state file of pid %d (Second restarted): stale, removed", spid); unlink(STATE_FILE); ns = -1; }
    {
        char path[64];
        snprintf(path, sizeof path, "/proc/%d/as", pid);
        fd = open(path, strcmp(mode, "probe") && strcmp(mode, "find") ? O_RDWR : O_RDONLY);
        if (fd < 0) { lg("RESULT 6 open %s failed", path); return 6; }
    }
    if (!strcmp(mode, "find")) {
        if (ns > 0) { lg("RESULT 0 already DEC2 (state file): nothing to find"); close(fd); return 0; }
        n = find_cached(fd, pid, a);
        if (n < 0) {
            n = search(fd, "AUX1", a);
            if (n > 0 && n <= MAX_BODIES && list_write(FIND_FILE, pid, a, n)) lg("find cache not written");
        }
        rc = n < 0 ? 6 : n == 0 ? 4 : n > MAX_BODIES ? 5 : 0;
    } else if (!strcmp(mode, "aux1")) {
        if (ns < 0) { lg("RESULT 0 no state file: nothing to put back"); close(fd); return 0; }
        n = replace(fd, s, ns, "DEC2", "AUX1");
        if (n == ns) unlink(STATE_FILE); else lg("not all put back (%d of %d): state file kept", n, ns);
        rc = n == ns ? 0 : 7;
    } else if (!strcmp(mode, "dec2")) {
        if (ns > 0) {
            unsigned char h[22]; int i, ok = 0;
            for (i = 0; i < ns; ++i) ok += !rd(fd, s[i], h, sizeof h) && body_ok(h, "DEC2", 1);
            if (ok == ns) { lg("RESULT 0 already DEC2 (%d bodies)", ns); close(fd); return 0; }
            lg("state file does not fit the memory (%d of %d): searched again", ok, ns);
            replace(fd, s, ns, "DEC2", "AUX1");
            unlink(STATE_FILE);
        }
        n = find_cached(fd, pid, a);
        if (n < 0) n = search(fd, "AUX1", a);
        if (n <= 0) rc = n < 0 ? 6 : 4;
        else if (n > MAX_BODIES) rc = 5;
        else {
            if (state_write(pid, a, n)) lg("state file not written");
            ns = replace(fd, a, n, "AUX1", "DEC2");
            if (ns != n) { replace(fd, a, n, "DEC2", "AUX1"); unlink(STATE_FILE); rc = 6; }
        }
    } else {
        int d;
        n = search(fd, "AUX1", a);
        d = search(fd, "DEC2", s);
        lg("probe: AUX1 %d, DEC2 %d, state file %s", n, d, ns >= 0 ? "present" : "none");
        rc = n < 0 || d < 0 ? 6 : 0;
    }
    close(fd);
    lg("RESULT %d", rc);
    return rc;
}

int main(int argc, char **argv)
{
    const char *cmd = argc > 1 ? argv[1] : "";
    int rc = 2, logarg = !strcmp(cmd, "tone") ? 5 : 3;
    clock_gettime(CLOCK_MONOTONIC, &g_t0);
    if (argc > logarg && argv[logarg][0]) g_log = fopen(argv[logarg], "a");
    if (!strcmp(cmd, "aux") && argc > 2) rc = aux_main(argv[2]);
    else if (!strcmp(cmd, "ring") && argc > 2) {
        int dec = atoi(argv[2]);
        mix_voice = argc > 4 && !strcmp(argv[4], "mix-voice");
        if (mix_voice) lg("ASN: mixing AA ch5 into DSP media");
        if (dec >= 1 && dec <= 3) return ring_main(dec);        /* closes the log itself */
    } else if (!strcmp(cmd, "tone") && argc > 4) {
        int dec = atoi(argv[2]); unsigned beeps = (unsigned)atoi(argv[3]), secs = (unsigned)atoi(argv[4]);
        if (dec >= 1 && dec <= 3 && beeps <= 9 && secs <= 30) return tone_main(dec, beeps, secs);
    }
    if (rc == 2 && !g_log) fprintf(stderr, "usage: aadsp aux probe|find|dec2|aux1 [log] | ring <dec> [log] | tone <dec> <beeps> <s> [log]\n");
    if (g_log) fclose(g_log);
    return rc;
}
