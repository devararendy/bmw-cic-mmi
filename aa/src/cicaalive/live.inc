/* ---------------- audio + video live loop ----------------
 * Audio: phone AAC-LC access units from ring channel 0 -> DSP M4AC stream.
 * Silent AAC frames are sent whenever the phone has no audio queued, because the
 * DSP only starts its clock on "Audio Pipe ES buffer is Full".
 * (PCM PCMA/DVDA code paths are kept but unused: the DSP refused them in the car.) */
#include "aa_aring.h"
#define AFR_US 21333u
#define PFR_SAMPLES 960u                 /* 20 ms @ 48 kHz */
#define PFR_US 20000u
enum { FMT_PCMA = 1, FMT_DVDA = 2, FMT_AAC = 3, FMT_PCMB = 4 };  /* PCMB = PCMA byteswapped (manual only) */
static const char *fmt_name(int f) { return f == FMT_PCMA ? "PCMA" : f == FMT_DVDA ? "DVDA" : f == FMT_PCMB ? "PCMB" : "M4AC"; }
static int g_fmt = FMT_AAC;
static int g_vmode;                /* 0 PTS+vlead, 1 no PTS, 2 PTS -1 (experimental) */
static unsigned long g_pts_clamped;   /* pictures whose PTS was pulled back to the DSP clock */
static int g_vonly = 1;                /* "vonly": no audio track; the DSP clock starts on video alone */
static uint64_t g_vonly_idr_us;    /* first IDR of this DSP session (0 = not yet) */
#define VONLY_WAIT_US 3000000u     /* no clock by then: silent audio track as before (fallback) */
#define LAG_MAX_US 400000u          /* a picture this late (since arrival) -> skip to a fresh IDR */
#define IDR_RETRY_US 2000000u       /* limit requests, not jumps to an IDR already available */
static unsigned long g_lag_drops;
static uint64_t g_vid_last_us;   /* last picture sent */
static unsigned long g_lag_jumps, g_lag_jump_pics;
/* PACE-style catch-up (the CarPlay port's "jumps"): the newest IDR already queued in the ring
   between rp and wp, so a late reader jumps to it at once instead of waiting a phone round
   trip for a new one. Returns its offset, or (uint32_t)-1; *skip = records before it. */
static uint32_t ring_newest_idr(const unsigned char *rbuf, uint32_t size, uint32_t rp, uint32_t wp, uint32_t *skip)
{
    uint32_t best = (uint32_t)-1, n = 0, guard = 0; ring_rec h;
    *skip = 0;
    while (rp != wp && guard++ < 4096) {
        if (size - rp < sizeof h) { rp = 0; continue; }
        memcpy(&h, rbuf + rp, sizeof h);
        if (h.kind == REC_WRAP) { rp = 0; continue; }
        if (h.kind != REC_FRAME || h.len > size / 2 || h.len > size - rp - sizeof h) break;
        if (h.idr && n) { best = rp; *skip = n; }
        n++;
        rp = (rp + (uint32_t)((sizeof h + h.len + 3) & ~3u)) % size;
    }
    return best;
}
static uint32_t g_rec_taken;        /* ring records consumed (frames_in counts the same) */
static uint64_t g_vid_gap_us;
static int g_flowctl = 1;             /* "flowctl": wait while the DSP has >= FC_LIMIT pictures pending */
#define FC_LIMIT   2u
#define FC_WAIT_US 250000u         /* longer: catch up (resync) instead of waiting more */
static unsigned long g_fc_waits, g_fc_sent;
/* Video flow control as the CarPlay port (cpl/src/dsp/cicaalive/live.inc vflow/vpics): a picture is done once the
 * DSP decoded it (mailbox +0x70) or once shown (clock block disp_pts), whichever comes first. The next picture waits
 * in the host ring while VF_PICS pictures or VF_KB are on the way; without progress for VF_SLOW_US the byte cap
 * relaxes, after VF_STUCK_US flow control is off until a picture completes again. Nothing is ever dropped here. */
#define VF_N 256u
#define VF_PICS 3u
#define VF_KB 600u
#define VF_FULL_KB 940u
#define VF_SLOW_US 1500000u
#define VF_STUCK_US 3000000u
#define CU_ASK_US 700000u            /* LAG: an IDR asked at most this often (pictures keep going meanwhile) */
static struct { uint32_t pts[VF_N]; uint64_t end[VF_N]; unsigned w, r; uint64_t sent, done, last_pop; uint32_t disp, dsess, ddec;
                int dok, off; unsigned long pops, holds, offs; uint64_t hold_max; } g_vf;
static void vf_reset(uint64_t now) { memset(&g_vf, 0, sizeof g_vf); g_vf.last_pop = now; }
static void vf_sent(uint32_t pts_us, uint32_t bytes, uint64_t now)
{
    g_vf.sent += bytes;
    if (g_vf.w - g_vf.r >= VF_N) { g_vf.done = g_vf.end[g_vf.r % VF_N]; g_vf.r++; }
    if (g_vf.w == g_vf.r) g_vf.last_pop = now;
    g_vf.pts[g_vf.w % VF_N] = (uint32_t)((uint64_t)pts_us * 45u / 1000u); g_vf.end[g_vf.w % VF_N] = g_vf.sent; g_vf.w++;
}
static void vf_done(unsigned r, uint64_t now)
{
    g_vf.done = g_vf.end[(r - 1) % VF_N]; g_vf.r = r; g_vf.last_pop = now; g_vf.pops++;
    if (g_vf.off) { g_vf.off = 0; lg("VFLOW on again: the DSP completes pictures"); }
}
static void vf_poll(uint64_t now)
{
    uint32_t dec, q;
    if (cm.ready && !cpr_decoded(&dec)) {
        if (!g_vf.dok || g_vf.dsess != cpr.session) { g_vf.dok = 1; g_vf.dsess = cpr.session; g_vf.ddec = dec; }
        else {
            uint32_t nd = dec - g_vf.ddec;
            if (nd && nd <= 2u * VF_N) { q = g_vf.w - g_vf.r; if (q) vf_done(g_vf.r + (nd < q ? nd : q), now); }
            g_vf.ddec = dec;
        }
    }
    if (cpr.mbx) {   /* clock block disp_pts (45 kHz): that picture and all before it are shown */
        volatile uint32_t *k = cpr.mbx + 0xa0 / 4;
        uint32_t disp = k[11];
        if (k[0] == 0x44435043u && k[14] == cpr.session && disp != 0xffffffffu && disp != g_vf.disp) {
            unsigned i;
            g_vf.disp = disp;
            for (i = g_vf.w; i != g_vf.r; ) {
                int32_t df = (int32_t)(g_vf.pts[--i % VF_N] - disp);
                if (df < -1 || df > 1) continue;
                vf_done(i + 1, now);
                break;
            }
        }
    }
}
/* 1: the next picture (len bytes) waits */
static int vf_wait(uint32_t len, uint64_t now)
{
    unsigned np = g_vf.w - g_vf.r; uint64_t fl, lim = VF_KB;
    vf_poll(now);
    np = g_vf.w - g_vf.r; fl = g_vf.sent - g_vf.done;
    if (g_vf.off || !g_vf.pops || !np) return 0;
    if (now - g_vf.last_pop > VF_SLOW_US) lim = VF_FULL_KB;
    if ((np >= VF_PICS && now - g_vf.last_pop <= VF_SLOW_US) || fl + len > lim * 1024u) {
        if (now - g_vf.last_pop <= VF_STUCK_US) return 1;
        g_vf.off = 1; g_vf.offs++;
        lg("VFLOW off: nothing decoded or shown for %u ms with %u pictures / %u KB on the way",
           (unsigned)((now - g_vf.last_pop) / 1000u), np, (unsigned)(fl / 1024u));
    }
    return 0;
}
static uint64_t g_apts;            /* next audio PTS (us, DSP timeline) */
static unsigned long g_aframes, g_amix_media, g_amix_voice, g_aunder;
static aring_hdr *g_ar;
static struct { uint32_t rpos, gen; int primed; int16_t last; } g_ac[3];

static aring_hdr *aring_open(void)
{
    int fd = shm_open(ARING_NAME, O_RDWR | O_CREAT, 0666); void *m; aring_hdr *h;
    if (fd < 0) return 0;
    if (ftruncate(fd, (off_t)ARING_BYTES)) { close(fd); return 0; }
    m = mmap(0, ARING_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); close(fd);
    if (m == MAP_FAILED) return 0;
    h = m;
    if (h->magic != ARING_MAGIC || h->chsize != ARING_CH) { memset(h, 0, sizeof *h); h->chsize = ARING_CH; h->magic = ARING_MAGIC; }
    return h;
}
/* read n bytes of channel c into out (zero-filled on underrun); returns bytes of real data */
static uint32_t aring_take(int c, uint8_t *out, uint32_t n, uint32_t prime, uint32_t maxlag)
{
    aring_hdr *h = g_ar; uint32_t w, avail, got, k = 0; uint8_t *d;
    memset(out, 0, n);
    if (!h) return 0;
    w = h->wpos[c];
    if (g_ac[c].gen != h->gen[c]) { g_ac[c].gen = h->gen[c]; g_ac[c].primed = 0; }
    avail = w - g_ac[c].rpos;
    if (avail > ARING_CH - 8192u || avail > maxlag) {       /* too far behind: keep newest 'prime' bytes */
        g_ac[c].rpos = w - (prime & ~3u); avail = w - g_ac[c].rpos;
    }
    if (!g_ac[c].primed) { if (avail < prime) return 0; g_ac[c].primed = 1; }
    d = aring_data(h, c);
    got = avail < n ? avail : n;
    while (k < got) {
        uint32_t o = (g_ac[c].rpos + k) & (ARING_CH - 1), m = ARING_CH - o;
        if (m > got - k) m = got - k;
        memcpy(out + k, d + o, m); k += m;
    }
    g_ac[c].rpos += got;
    if (got < n) { g_ac[c].primed = 0; g_aunder++; }
    return got;
}
static int16_t sat16(int v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v; }
static void mix_frame(int16_t *out /* PFR_SAMPLES*2 */)
{
    static int16_t med[PFR_SAMPLES * 2]; static int16_t v1[PFR_SAMPLES / 3], v2[PFR_SAMPLES / 3];
    uint32_t gm, g1, g2, i; int voice, gain;
    gm = aring_take(0, (uint8_t *)med, sizeof med, 48000u * 4u / 10u, 48000u * 4u * 4u / 10u);   /* prime 100 ms, max lag 400 ms */
    g1 = aring_take(1, (uint8_t *)v1, sizeof v1, 16000u * 2u / 10u, 16000u * 2u * 4u / 10u);
    g2 = aring_take(2, (uint8_t *)v2, sizeof v2, 16000u * 2u / 10u, 16000u * 2u * 4u / 10u);
    voice = g1 || g2; gain = voice ? 77 : 256;               /* duck media to 30 % under voice */
    if (gm) g_amix_media++;
    if (voice) g_amix_voice++;
    for (i = 0; i < PFR_SAMPLES; i++) {
        uint32_t j = i / 3, k = i % 3; int a, b, v;
        a = (j ? v1[j - 1] : g_ac[1].last); b = v1[j]; v = a + (b - a) * (int)(k + 1) / 3;
        a = (j ? v2[j - 1] : g_ac[2].last); b = v2[j]; v += a + (b - a) * (int)(k + 1) / 3;
        out[2 * i]     = sat16(med[2 * i] * gain / 256 + v);
        out[2 * i + 1] = sat16(med[2 * i + 1] * gain / 256 + v);
    }
    g_ac[1].last = v1[PFR_SAMPLES / 3 - 1]; g_ac[2].last = v2[PFR_SAMPLES / 3 - 1];
}
static int send_audio_header(void)
{
    static const unsigned char asc[5] = {0x11, 0x90, 0x56, 0xe5, 0x00};
    if (g_fmt == FMT_AAC) {
        if (prop(121, 4, 0) || prop(121, 0x20, 0x80000004u) || prop(121, 0x21, 0x4d344143u) ||
            prop(121, 0x22, 2) || prop(121, 0x23, 48000) || prop(30, 0, 1) || data(asc, 5)) return -1;
    } else {
        uint32_t fc = g_fmt == FMT_DVDA ? 0x44564441u : 0x50434d41u;   /* DVDA : PCMA */
        if (prop(121, 4, 0) || prop(121, 0x20, 0x80000004u) || prop(121, 0x21, fc) ||
            prop(121, 0x22, 2) || prop(121, 0x23, 48000)) return -1;
    }
    lg("AUDIO HEADER %s 48k 2ch", fmt_name(g_fmt));
    return 0;
}
/* v55: one 2048-byte DVD pack: 14 pack hdr + 6 PES hdr + 8 PTS/ext + 4 private hdr + 3 LPCM hdr + 1920 PCM + padding PES */
#define PACK_BYTES (PFR_SAMPLES * 2u)   /* half a 20 ms frame: 480 stereo 16-bit samples */
static unsigned g_lpcm_fn;
static void put_ts(unsigned char *p, unsigned pre, uint64_t t)   /* 33-bit PTS, 5 bytes */
{
    p[0] = (unsigned char)(pre | ((t >> 29) & 0x0e) | 1); p[1] = (unsigned char)(t >> 22);
    p[2] = (unsigned char)(((t >> 14) & 0xfe) | 1); p[3] = (unsigned char)(t >> 7); p[4] = (unsigned char)(((t << 1) & 0xfe) | 1);
}
static int dvd_lpcm_pack(const unsigned char *pcm, uint64_t pts_us)
{
    static unsigned char pb[2048]; unsigned char *p = pb; uint64_t pts = pts_us * 9u / 100u;   /* 90 kHz, same base as prop(15) / video PTS 0 */
    uint64_t scr = pts > 18000u ? pts - 18000u : 0; unsigned plen, pad;
    memset(pb, 0xff, sizeof pb);
    /* pack header MPEG-2 */
    p[0] = 0; p[1] = 0; p[2] = 1; p[3] = 0xba;
    p[4] = (unsigned char)(0x44 | ((scr >> 27) & 0x38) | ((scr >> 28) & 3));
    p[5] = (unsigned char)(scr >> 20);
    p[6] = (unsigned char)(((scr >> 12) & 0xf8) | 4 | ((scr >> 13) & 3));
    p[7] = (unsigned char)(scr >> 5);
    p[8] = (unsigned char)(((scr << 3) & 0xf8) | 4); p[9] = 1;            /* SCR ext 0 */
    p[10] = 0x01; p[11] = 0x89; p[12] = 0xc3;                             /* mux rate 10.08 Mbps */
    p[13] = 0xf8;                                                         /* no stuffing */
    p += 14;
    /* PES private_stream_1 */
    plen = 3 + 5 + 4 + 3 + PACK_BYTES;
    p[0] = 0; p[1] = 0; p[2] = 1; p[3] = 0xbd; p[4] = (unsigned char)(plen >> 8); p[5] = (unsigned char)plen;
    p[6] = 0x81; p[7] = 0x80; p[8] = 5; put_ts(p + 9, 0x20, pts);
    p += 14;
    /* private header: substream A0, 1 frame header, first AU ptr, LPCM hdr */
    p[0] = 0xa0; p[1] = 1; p[2] = 0; p[3] = 4;
    p[4] = (unsigned char)(g_lpcm_fn++ & 0x1f); p[5] = 0x01; p[6] = 0x80;   /* 16 bit, 48 kHz, 2 ch, DRC neutral */
    p += 7;
    memcpy(p, pcm, PACK_BYTES); p += PACK_BYTES;
    pad = (unsigned)(pb + sizeof pb - p);
    if (pad >= 6) { p[0] = 0; p[1] = 0; p[2] = 1; p[3] = 0xbe; p[4] = (unsigned char)((pad - 6) >> 8); p[5] = (unsigned char)(pad - 6); }
    if (DATA_MAX - pk.dlen < sizeof pb && pkt_flush()) return -1;   /* keep each pack whole in one buffer */
    return data(pb, sizeof pb);
}
/* v56: next AAC access unit from ch0 records [u16 LE len][AU]. 0 = none (send silence). */
static unsigned long g_aac_real, g_aac_sil, g_aac_skip;
static uint32_t ar_u16(uint32_t pos) { uint8_t *d = aring_data(g_ar, 0); return d[pos & (ARING_CH - 1)] | (uint32_t)d[(pos + 1) & (ARING_CH - 1)] << 8; }
static uint32_t aac_take(uint8_t *out, uint32_t max)
{
    aring_hdr *h = g_ar; uint32_t w, avail, len, k = 0; uint8_t *d;
    if (!h || h->codec0 != 2) return 0;
    w = h->wpos[0];
    if (g_ac[0].gen != h->gen[0]) { g_ac[0].gen = h->gen[0]; g_ac[0].rpos = w; g_ac[0].primed = 0; return 0; }
    avail = w - g_ac[0].rpos;
    if (avail > ARING_CH - 16384u) { g_ac[0].rpos = w; g_ac[0].primed = 0; g_aac_skip++; return 0; }   /* overrun: restart at boundary */
    /* lag control: keep at most ~16 KB (~0.3 s at 128 kbps... ~0.6 s at 256) queued */
    while (avail > 98304u) { len = ar_u16(g_ac[0].rpos); if (len + 2 > avail) break; g_ac[0].rpos += len + 2; avail -= len + 2; g_aac_skip++; }
    if (!g_ac[0].primed) { if (avail < 24000u) return 0; g_ac[0].primed = 1; }   /* v57b ~0.35 s cushion; was ~3 AUs of jitter cushion */
    if (avail < 2) { g_ac[0].primed = 0; g_aunder++; return 0; }
    len = ar_u16(g_ac[0].rpos);
    if (len + 2 > avail) { g_ac[0].primed = 0; g_aunder++; return 0; }
    if (!len || len > max) { g_ac[0].rpos += len + 2; return 0; }
    d = aring_data(h, 0);
    while (k < len) { uint32_t o = (g_ac[0].rpos + 2 + k) & (ARING_CH - 1), m = ARING_CH - o; if (m > len - k) m = len - k; memcpy(out + k, d + o, m); k += m; }
    g_ac[0].rpos += len + 2;
    if (len > 7 && out[0] == 0xff && (out[1] & 0xf6) == 0xf0) {   /* ADTS -> raw AU */
        uint32_t hl = (out[1] & 1) ? 7 : 9; if (len <= hl) return 0; memmove(out, out + hl, len - hl); len -= hl;
    }
    return len;
}
/* v57b: 1 if a real AU can be taken now (or no AAC stream), without consuming */
static int aac_has_au(void)
{
    aring_hdr *h = g_ar; uint32_t avail;
    if (!h || h->codec0 != 2) return 1;
    if (g_ac[0].gen != h->gen[0]) return 0;
    avail = h->wpos[0] - g_ac[0].rpos;
    if (!g_ac[0].primed) return avail >= 24000u;
    return avail >= 2 && ar_u16(g_ac[0].rpos) + 2 <= avail;
}
/* silent != 0: prefill silence */
static int send_audio_frame(int silent)
{
    if (prop(121, 4, 0)) return -1;
    if (!g_aframes && prop(9, 0, 0x8fa5)) return -1;
    if (prop(15, 0, (uint32_t)g_apts)) return -1;
    if (g_fmt == FMT_AAC) {
        static uint8_t au[4096]; uint32_t n = silent ? 0 : aac_take(au, sizeof au);
        if (n) { if (data(au, n)) return -1; if (!g_aac_real++) lg("V56 first real AAC AU %u bytes: %02x %02x %02x %02x", (unsigned)n, au[0], au[1], au[2], au[3]); }
        else { if (data(aac_sil, sizeof aac_sil)) return -1; g_aac_sil++; }
        g_apts += AFR_US;
    } else {
        static int16_t pcm[PFR_SAMPLES * 2]; uint32_t i;
        if (silent) memset(pcm, 0, sizeof pcm); else mix_frame(pcm);
        if (g_fmt == FMT_DVDA || g_fmt == FMT_PCMB) for (i = 0; i < PFR_SAMPLES * 2; i++) { uint16_t x = (uint16_t)pcm[i]; pcm[i] = (int16_t)((x >> 8) | (x << 8)); }
        if (g_fmt == FMT_DVDA) {   /* v55: DVD-Video LPCM packs (CheckForAudioPack: BA pack + BD PES + substream A0) */
            uint32_t h;
            for (h = 0; h < 2; h++) if (dvd_lpcm_pack((const unsigned char *)pcm + h * PACK_BYTES, g_apts + h * (PFR_US / 2))) return -1;
        } else if (data((const unsigned char *)pcm, sizeof pcm)) return -1;
        g_apts += PFR_US;
    }
    g_aframes++;
    return 0;
}

/* ---------------- ring reader ---------------- */
static ring_hdr *ring_open(void)
{
    int fd = shm_open(RING_NAME, O_RDWR | O_CREAT, 0666); void *m; ring_hdr *r;
    if (fd < 0) return 0;
    if (ftruncate(fd, (off_t)RING_BYTES)) { close(fd); return 0; }
    m = mmap(0, RING_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); close(fd);
    if (m == MAP_FAILED) return 0;
    r = m;
    if (r->magic != RING_MAGIC) { memset(r, 0, sizeof *r); r->size = RING_DATA; r->magic = RING_MAGIC; }
    return r;
}

/* PERF line (every STAT, ~5 s): host CPU busy (100 - idle thread of procnto, pid 1 tid 1),
 * our own CPU (cicaalive), DSP load from its debug lines (last/max in the window).
 * Reads only pid 1 and ourselves: never HmiMain (its watchdog resets the CIC). Off: perf.off */
static int perf_ns(const char *path, int tid, uint64_t *ns)
{
    int fd = open(path, O_RDONLY), rc = -1;
    if (fd < 0) return -1;
    if (tid) {
        procfs_status st; memset(&st, 0, sizeof st); st.tid = tid;
        if (devctl(fd, DCMD_PROC_TIDSTATUS, &st, sizeof st, 0) == EOK && st.tid == tid) { *ns = st.sutime; rc = 0; }
    } else {
        procfs_info in; memset(&in, 0, sizeof in);
        if (devctl(fd, DCMD_PROC_INFO, &in, sizeof in, 0) == EOK) { *ns = in.utime + in.stime; rc = 0; }
    }
    close(fd);
    return rc;
}
static void perf_log(void)
{
    static int off = -1; static uint64_t t0, idle0, self0; static int have;
    uint64_t t = now_us(), idle, self; int ok;
    if (off < 0) off = access(AAP_DIR "/perf.off", F_OK) == 0;
    if (off) return;
    ok = !perf_ns("/proc/1/as", 1, &idle) && !perf_ns("/proc/self/as", 0, &self);
    if (ok && have && t > t0) {
        uint64_t dt = (t - t0) * 1000u;   /* ns */
        unsigned busy = idle - idle0 >= dt ? 0 : (unsigned)(100u - (idle - idle0) * 100u / dt);
        unsigned ours = (unsigned)((self - self0) * 1000u / dt);   /* per mille */
        lg("PERF host cpu %u%% | cicaalive %u.%u%% | dsp %d%% (max %d%%, %lu lines)",
           busy, ours / 10u, ours % 10u, g_dsp_load, g_dsp_load_max, g_dsp_load_n);
    } else if (!ok && !have) lg("PERF host cpu not readable (errno %d)", errno);
    if (ok) { t0 = t; idle0 = idle; self0 = self; have = 1; }
    g_dsp_load_max = g_dsp_load; g_dsp_load_n = 0;
}

/* one DSP session with format g_fmt. 0 normal end, 1 error, 2 audio format refused (try next) */
/* A torn clock sample must not let one host PTS jump seconds into
   the future. Keep the last coherent DSP time within this session. */
typedef struct { uint32_t session, ref; unsigned valid, fallback; } pts_limit;
static uint32_t limit_video_pts(pts_limit *lim, uint32_t pts, uint32_t lead)
{
    uint32_t v[40], ceiling;
    if (lim->session != cpr.session) {
        lim->session = cpr.session;
        lim->valid = 0;
    }
    if (cpr_clock(v) == 0 && v[33] != 0xffffffffu) {
        lim->ref = (uint32_t)((uint64_t)v[33] * 1000u / 45u);
        lim->valid = 1;
    } else if (lim->valid) lim->fallback++;
    else return pts;
    ceiling = lim->ref + lead;
    if ((int32_t)(pts - ceiling) <= 0) return pts;
    g_pts_clamped++;
    return ceiling;
}

static int live_once(ring_hdr *r, uint32_t vlead)
{
    pts_limit limit = {0};
    uint32_t cfg_gen = 0, last_cfg_n = 0; uint8_t last_cfg[RING_CFGMAX]; int have_hdr = 0, waiting_idr = 1, rc = 0, prefilled = 0, dbg_low = 0, fc_skip = 0, vid_only = 0, cpr_prefix = 0;
    uint64_t alead = 300000u, last_idr_req = 0, last_stat = 0; unsigned long frames = 0, bytes = 0, skipped = 0;
    unsigned char *rbuf = (unsigned char *)(r + 1);
    pid_t parent = getppid();
    d.h = d.dbg = d.cmd = d.strm = 0; d.have_mem = 0;
    d.buf_back = d.started = d.stopped = d.errors = d.fatal = 0; d.mra = 0;
    d.start_sent = d.pending = d.stream_exhausted = d.ack_timeout = d.recovery = 0;
    g_vonly_idr_us = 0;
    g_vid_gap_us = 33333u; g_vid_last_us = 0; fc.have = 0; vf_reset(now_us());
    g_clk = 0; g_afull = 0; g_apts = 0; g_aframes = 0;
    memset(g_ac, 0, sizeof g_ac);
    if (g_ar) { int c; for (c = 0; c < 3; c++) { g_ac[c].rpos = g_ar->wpos[c]; g_ac[c].gen = g_ar->gen[c]; } }
    r->rpos = r->wpos; r->want_idr = 1;
    lg("=== DSP session audio=%s ===", fmt_name(g_fmt));
    if (dsp_open() || dsp_start()) { lg("DSP init failed"); dsp_close(); return 1; }
    pkt_reset();
    while (!stop_requested() && !d.fatal) {
        uint32_t rp, wp; ring_rec h; uint64_t now;
        if (getppid() != parent) { lg("parent gone -> exit"); break; }
        rp = r->rpos; wp = r->wpos; now = now_us();
        /* 1.0.1: debug level 10 is only needed to see the clock start (~11 msgs/s cost
           DSP cycles). 1 s after the clock runs, drop it to 1 (events/errors still arrive
           as 0xe7 messages). Each new session re-opens the DSP at level 10.
           1.0.2: with logs ON (g_log open) the level stays at 10 for full diagnostics. */
        if (!g_log && g_clk && !dbg_low && now - g_clk_us > 1000000u) {
            unsigned char lvl[4] = {1, 0, 0, 0};
            dbg_low = 1; send_cmd("SetDbgLvl(low)", 0x82, lvl, 4);
        }
        /* 1.0.3 diagnostic "dbg100": level 100 shows the DSP's per-frame PTS math
           ("Property video 45k pts", "Vid Late ... ref,a,v"). It floods, so only for
           the first 8 s of the clock, then back to 10. */
        if (g_log && g_dbglvl > 10 && g_clk && !dbg_low && now - g_clk_us > 8000000u) {
            unsigned char lvl[4] = {10, 0, 0, 0};
            dbg_low = 1; send_cmd("SetDbgLvl(10)", 0x82, lvl, 4);
        }
        /* video-only libavc run (vid_only): no audio header was ever sent, so no audio frames
           either. Car log 2026-12-12: silent AAC sent here anyway stalled each loop ~7 s
           (frames 57 -> 60 in 20 s while the phone kept sending) and the picture froze. */
        if (g_clk && prefilled && !vid_only) {          /* audio at real-time rate, lead alead */
            int na = 0;
            while (g_apts < (now - g_clk_us) + alead && na < 40) {
                /* v57b: no real AU yet -> wait while DSP still has >80 ms queued (no silence holes / drift) */
                if (g_fmt == FMT_AAC && g_aac_real && !aac_has_au() && g_apts > (now - g_clk_us) + 80000u) break;
                if (send_audio_frame(0)) { rc = 1; break; } na++; }
            if (rc) break;
            if (na && pkt_flush()) { rc = 1; break; }
        }
        if (r->cfg_len && r->cfg_gen != cfg_gen) {          /* new SPS/PPS */
            uint8_t cfg[RING_CFGMAX]; uint32_t n = r->cfg_len, g = r->cfg_gen;
            if (n <= RING_CFGMAX) {
                memcpy(cfg, r->cfg, n); cfg_gen = g;
            }
            /* Car 2026-12-15: every key frame asked by LAG came with the same SPS/PPS; the header made the
               DSP set its decoder up again ("processProperty: Video FourCC") = the odd IDRs. Same avcC: keep
               the decoder, the IDR continues from the last picture (issue 45). */
            if (n <= RING_CFGMAX && have_hdr && n == last_cfg_n && !memcmp(cfg, last_cfg, n)) {
                lg("HEADER same avcC (gen %u): decoder kept", (unsigned)g);
            } else if (n <= RING_CFGMAX) {
                memcpy(last_cfg, cfg, n); last_cfg_n = n;
                if (send_header(cfg, n, r->width ? r->width : 800, r->height ? r->height : 480) || pkt_flush()) { rc = 1; break; }
                fc_first = (uint32_t)g_fc_sent; fc.have = 0; vf_reset(now_us());
                have_hdr = 1; waiting_idr = 1;
            }
        }
        if (now - last_stat > 5000000u) {
            last_stat = now;
            lg("STAT frames=%lu bytes=%lu skipped=%lu ring_in=%u ring_drop=%u dsp_err=%d | audio %s fr=%lu media=%lu voice=%lu under=%lu aw=%u/%u/%u act=%u%u%u | aac codec=%u real=%lu sil=%lu skip=%lu",
               frames, bytes, skipped, (unsigned)r->frames_in, (unsigned)r->frames_drop, d.errors, fmt_name(g_fmt),
               g_aframes, g_amix_media, g_amix_voice, g_aunder,
               g_ar ? (unsigned)g_ar->wpos[0] : 0, g_ar ? (unsigned)g_ar->wpos[1] : 0, g_ar ? (unsigned)g_ar->wpos[2] : 0,
               g_ar ? (unsigned)g_ar->active[0] : 0, g_ar ? (unsigned)g_ar->active[1] : 0, g_ar ? (unsigned)g_ar->active[2] : 0,
               g_ar ? (unsigned)g_ar->codec0 : 0, g_aac_real, g_aac_sil, g_aac_skip);
            perf_log();
            lg("PTS pulled back to the DSP clock: %lu pictures fallback=%u", g_pts_clamped, limit.fallback);
        }
        {   /* pacing for libcicaa's video ACKs: records taken off the ring minus pictures
               still queued in the DSP (libavc route); without a DSP count, records taken */
            int inf = cm_inflight(g_fc_sent);
            /* ring empty: everything put is taken -> resync the count (session start skips
               records with rpos = wpos, a corrupt record too; a drift would hold every ACK) */
            if (rp == wp) g_rec_taken = r->frames_in - r->frames_drop;
            r->frames_done = g_rec_taken - (uint32_t)(inf > 0 ? inf : 0);
        }
        if (rp == wp) {
            if (waiting_idr && now - last_idr_req > 3000000u) { r->want_idr = 1; last_idr_req = now; }
            usleep(2000); continue;
        }
        if (r->size - rp < sizeof h) { r->rpos = 0; continue; }
        memcpy(&h, rbuf + rp, sizeof h);
        if (h.kind == REC_WRAP) { r->rpos = 0; continue; }
        if (h.kind != REC_FRAME || h.len > r->size / 2 || h.len > r->size - rp - sizeof h) { lg("ring corrupt kind=%u len=%u; resync", (unsigned)h.kind, (unsigned)h.len); r->rpos = r->wpos; waiting_idr = 1; continue; }
        /* Discard stale references only when we can reach a fresh random access point. */
        if (have_hdr && !waiting_idr && frames && now > h.pts_us && now - h.pts_us > LAG_MAX_US) {
            uint32_t skip, at = ring_newest_idr(rbuf, r->size, rp, wp, &skip);
            if (at != (uint32_t)-1) {
                r->rpos = at; g_rec_taken += skip; g_lag_jumps++; g_lag_jump_pics += skip;
                if (g_lag_jumps <= 10 || !(g_lag_jumps % 50u))
                    lg("LAG picture %u ms old -> jump %u pictures to the queued IDR (jumps %lu, pictures %lu)",
                       (unsigned)((now - h.pts_us) / 1000u), (unsigned)skip, g_lag_jumps, g_lag_jump_pics);
                continue;
            }
            if (!h.idr && (!last_idr_req || now - last_idr_req >= CU_ASK_US)) {
                /* as the CarPlay port: ask for a key frame and keep feeding (no freeze); the jump above drops the
                   backlog once the IDR is queued */
                g_lag_drops++;
                r->want_idr = 1; last_idr_req = now;
                if (g_lag_drops <= 10 || !(g_lag_drops % 50u))
                    lg("LAG picture %u ms old -> key frame asked (%lu)", (unsigned)((now - h.pts_us) / 1000u), g_lag_drops);
            }
        }
        if (!have_hdr || (waiting_idr && !h.idr)) skipped++;
        else {
            uint32_t pts = (g_clk && h.pts_us > g_clk_us) ? (uint32_t)(h.pts_us - g_clk_us) + vlead : 0;
            pts = limit_video_pts(&limit, pts, vlead);
            if (frames == 0) { if (prop(121, 3, 0) || prop(9, 0, 0x8fa5) || prop(14, 0, 0)) { rc = 1; break; } }
            else if (g_vmode == 1 && g_clk) { if (prop(121, 3, 0)) { rc = 1; break; } }          /* free-run: no PTS */
            else if (prop(121, 3, 0) || prop(14, 0, g_vmode == 2 && g_clk ? 0xffffffffu : pts)) { rc = 1; break; }
            if (cm.ready && cpr.sei_n && !h.idr && now - cm_sei_us > 2000000u) {
                /* c64avc: the session SEI alone every 2 s (same session: no reset on the DSP), so a DSP that
                   restarted finds its mailbox again without waiting for an IDR */
                cm_sei_us = now;
                if (video_data(cm.sei, cpr.sei_n)) { rc = 1; break; }
            }
            if (cm.ready && cm.sei_n && h.idr) {   /* session SEI + SPS + PPS in the IDR's buffer (sent below) */
                cm_sei_us = now;
                cpr_prefix = 1;
            }
            if (g_flowctl && frames) {     /* vflow/vpics as the CarPlay port: wait, never drop */
                uint64_t w0 = now_us();
                while (vf_wait(h.len, now_us()) && !stop_requested() && !d.fatal) usleep(2000);
                {
                    uint64_t wu = now_us() - w0;
                    if (wu > 2000u) { g_fc_waits++; if (wu > g_vf.hold_max) g_vf.hold_max = wu; }
                    if (g_fc_waits && g_fc_waits % 500u == 1u && wu > 2000u)
                        lg("VFLOW waits %lu, longest %u ms, off %lu", g_fc_waits, (unsigned)(g_vf.hold_max / 1000u), g_vf.offs);
                }
            }
            if (cpr_prefix) {
                static unsigned char combo[512 * 1024];
                cpr_prefix = 0;
                if (cm.sei_n + h.len <= sizeof combo) {
                    memcpy(combo, cm.sei, cm.sei_n); memcpy(combo + cm.sei_n, rbuf + rp + sizeof h, h.len);
                    if (video_data(combo, cm.sei_n + h.len) || pkt_flush()) { rc = 1; break; }
                    goto sent;
                }
                if (video_data(cm.sei, cm.sei_n)) { rc = 1; break; }
            }
            if (video_data(rbuf + rp + sizeof h, h.len) || pkt_flush()) { rc = 1; break; }
sent:
            g_fc_sent++;
            vf_sent(frames ? pts : 0, h.len, now_us());
            cpr.rx_us[cpr.sent & 63u] = h.pts_us;
            cpr.sent_us[cpr.sent & 63u] = now_us();
            ++cpr.sent;
            if (waiting_idr) lg("FIRST IDR sent len=%u", (unsigned)h.len);
            if (g_vonly && !g_vonly_idr_us) {
                g_vonly_idr_us = now_us();
                lg("VONLY first picture sent: no audio track, waiting up to %u ms for the DSP clock", VONLY_WAIT_US / 1000u);
            }
            if (g_vonly && !g_clk && ck.started && !prefilled) {   /* clock block says it runs */
                uint64_t hn = now_us(), dus;
                if (ck_dsp_us(hn, &dus)) {
                    g_clk_us = hn - dus; g_clk = 1;
                    lg("VONLY DSP clock started %u ms after the first IDR (%lu pictures): no audio sent",
                       (unsigned)((hn - g_vonly_idr_us) / 1000u), frames + 1);
                }
            }
            if (!g_clk && !prefilled && g_vonly && now_us() - g_vonly_idr_us < VONLY_WAIT_US) {
                /* video only: no prefill yet */
            } else if (!g_clk && !prefilled && g_vonly && cm.ready) {
                /* libavc + L1 shows every picture as soon as it is decoded: the BMW clock is not
                   needed (car run 3: it never starts on video alone). No silent track, no wait. */
                prefilled = 1; vid_only = 1; g_clk_us = now_us(); g_clk = 1;
                lg("VONLY no DSP clock after %u ms: libavc route, going on without it (no audio track)",
                   (unsigned)((g_clk_us - g_vonly_idr_us) / 1000u));
            } else if (!g_clk && !prefilled) {
                uint64_t tw;
                if (g_vonly) lg("VONLY no DSP clock %u ms after the first IDR -> silent audio track (fallback)",
                                (unsigned)((now_us() - g_vonly_idr_us) / 1000u));
                prefilled = 1;
                /* audio prefill (silence) until audio pipe full / clock start (cap 8 s PTS) */
                if (send_audio_header()) { rc = 1; break; }
                while (!g_clk && !d.fatal && g_apts < 8000000u && !stop_requested()) {
                    int k;
                    for (k = 0; k < 10; k++) if (send_audio_frame(1)) { rc = 1; break; }
                    if (rc || pkt_flush()) { rc = 1; break; }
                    if (g_afull) usleep(20000);
                }
                tw = now_us();
                while (!g_clk && !d.fatal && now_us() - tw < 2000000u) usleep(20000);
                lg("PREFILL AUDIO %s frames=%lu apts=%u ms afull=%d clock=%d fatal=%d errors=%d rc=%d", fmt_name(g_fmt), g_aframes,
                   (unsigned)(g_apts / 1000), g_afull, g_clk, d.fatal, d.errors, rc);
                if (!g_clk) {
                    if (g_fmt != FMT_AAC) { lg("audio %s refused (no clock) -> next format", fmt_name(g_fmt)); rc = 2; break; }
                    if (rc) break;
                    g_clk_us = now_us(); g_clk = 1; lg("no clock msg -> assume started now");
                }
            }
            waiting_idr = 0; frames++; bytes += h.len;
            {
                uint64_t stamp = now_us(), gap = stamp - g_vid_last_us;
                if (g_vid_last_us && gap >= 16000u && gap <= 50000u)
                    g_vid_gap_us = (3u * g_vid_gap_us + gap) / 4u;
                g_vid_last_us = stamp;
            }
            if (fc_skip) { fc_skip = 0; waiting_idr = 1; }   /* flow control catch-up: P frames skipped until the IDR */
        }
        __asm__ __volatile__("" ::: "memory");
        r->rpos = (rp + (uint32_t)((sizeof h + h.len + 3) & ~3u)) % r->size;
        g_rec_taken++;
    }
    lg("LIVE end stop=%d fatal=%d frames=%lu bytes=%lu skipped=%lu rc=%d", stop_requested(), d.fatal, frames, bytes, skipped, rc);
    dsp_close();
    return rc;
}

/* live_once until stopped: a fatal DSP error (see on_cmd) starts a new DSP session
 * instead of ending cicaalive, so the picture comes back by itself. */
static int live_session(ring_hdr *r, uint32_t vlead)
{
    for (;;) {
        int rc = live_once(r, vlead);
        if (d.recovery) {
            if (stop_requested()) return 0;
            if (d.recovery < 0) return 3;
            lg("DM642 rebooted: reopen once and request IDR");
            continue;
        }
        if (d.reboot_used && rc) return stop_requested() ? 0 : 3;
        if (d.stream_exhausted) {
            lg("DSP stream 0x20 rc=29 after 20 attempts; skip AAC retries");
            return 3;
        }
        if (d.pending && stop_requested()) return 0;
        if (!d.fatal || stop_requested()) return rc;
        lg("DSP error -> new DSP session");
    }
}

static int live(int secs_unused)
{
    ring_hdr *r; int rc = 1, f, order[4], n = 0, i; uint32_t vlead = AAP_VLEAD_MS * 1000u;
    (void)secs_unused;
    /* vlead_ms.txt: a number (50..2000 ms), or EXPERIMENTAL "nopts" / "pts-1";
     * optional 2nd word "dbg100" (diagnostic, logs ON only matters).
     * NOTE (car 2026-11-10): nopts -> frames skipped at output, pts-1 -> frames held
     * (prop 14 takes microseconds, DSP does /1000*45, so 0xffffffff is far future).
     * once the clock runs, video frames carry no PTS (or PTS -1). The DSP then takes
     * avSyncShowFrame's "Show Vid no pts" path (pts == -1 -> shown as soon as decoded,
     * never "late"/skipped): lowest latency, no A/V sync (AA does not need it). */
    { FILE *fp = fopen(AAP_VLEAD_TXT, "r"); char w[16]; unsigned v;
      if (fp) {
          if (fscanf(fp, "%15s", w) == 1) {
              char w2[16];
              if (!strcmp(w, "pts")) g_vmode = 0;
              else if (!strcmp(w, "nopts")) g_vmode = 1;
              else if (!strcmp(w, "pts-1")) g_vmode = 2;
              else if (sscanf(w, "%u", &v) == 1 && v >= 50 && v <= 2000) lg("vlead_ms.txt: %u ms ignored, %u ms used", v, (unsigned)(vlead / 1000u));
              while (fscanf(fp, "%15s", w2) == 1) {          /* optional words, any order */
                  if (!strcmp(w2, "dbg100")) g_dbglvl = 100;
                  else if (!strcmp(w2, "flowctl")) g_flowctl = 1;
                  else if (!strcmp(w2, "vonly")) g_vonly = 1;
              }
              if (!strcmp(w, "flowctl")) g_flowctl = 1;
              if (!strcmp(w, "vonly")) g_vonly = 1;
          }
          fclose(fp);
      } }
    /* C13 DSP 3.40: "StartRefClk: avSync:Clk Start ..." is printed at level 60 and
     * "Video first PTS" at 30 (E9x 4.05: all at 10). At level 10 the clock start is never
     * seen, the prefill falls back to "assume started now" seconds late and every video
     * PTS is off -> black screen (car 2026-11-27). */
    if (g_dsp_c13 && g_dbglvl < 60) g_dbglvl = 60;
    lg("video lead %u ms dsp_dbg=%u mode=%s%s%s", (unsigned)(vlead / 1000), g_dbglvl, g_vmode == 1 ? "nopts" : g_vmode == 2 ? "pts-1" : "pts",
       g_flowctl ? " +flowctl" : "", g_vonly ? " +vonly" : "");
    r = ring_open(); if (!r) { lg("ring open failed errno=%d", errno); return 1; }
    r->reader_pid = (uint32_t)getpid();
    g_ring = r;
    g_ar = aring_open();
    lg("RING attached size=%u cfg_len=%u frames_in=%u drop=%u %ux%u audio_ring=%s", (unsigned)r->size, (unsigned)r->cfg_len,
       (unsigned)r->frames_in, (unsigned)r->frames_drop, (unsigned)r->width, (unsigned)r->height, g_ar ? "ok" : "FAILED");
    (void)f; order[n++] = FMT_AAC;   /* phone AAC passthrough (silent AAC until the phone sends audio) */
    if (!g_ar) { n = 0; order[n++] = FMT_AAC; }
    for (i = 0; i < n && !stop_requested(); i++) {
        g_fmt = order[i];
        rc = live_session(r, vlead);
        if (rc == 1 && g_fmt == FMT_AAC) {
            int k;
            for (k = 0; k < 3 && rc == 1 && !stop_requested(); k++) {
                lg("AAC init retry %d", k + 1);
                sleep(1);
                if (!stop_requested()) rc = live_session(r, vlead);
            }
        }
        if (rc != 2) break;
        usleep(300000);
    }
    r->reader_pid = 0;
    return rc == 2 ? 1 : rc;
}

