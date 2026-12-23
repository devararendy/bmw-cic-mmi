/* c64avc route: src/c64avc (the CarPlay port's DSP decoder + our CAVLC) with our own host side.
 *
 * Contract (docs/CPL_INTEGRATION.md, from the port's libcicplay.so, contract version 2):
 *  - Mailbox: one 4 KiB physically contiguous, uncached page of host RAM; the DSP reaches it
 *    as a PCI bus master at its physical address (1:1).
 *  - Host block at mailbox +0 (written by us):
 *      +0 magic "CPRH" 0x48525043   +4 version 2        +8 cfg_seq      +12 enable (0 while written)
 *      +16 fmt (0x1010: UYVY)        +20 width 1280      +24 height 480  +28 stride (bytes)
 *      +32 buf_bus[0] +36 buf_bus[1] +56 buf_bus[2]     +40 ack_seq     +44 session
 *      +48 0                          +52 DSP flags (0)
 *  - DSP block at mailbox +64 (written by the DSP):
 *      +0 magic "CPRD" 0x44525043     +4 done_seq         +8 buffer index (0..2)
 *      +40 session echo               +44 cfg echo        +56 colour info  +60 contract version (2)
 *      +0x70 decoded picture count
 *    The host flips L1 to buf_bus[index] when done_seq is ack+1 or ack+2, then writes ack_seq.
 *  - In the stream, before every IDR: SEI user data unregistered, UUID "bmw-cic-rgb-mbx1",
 *    payload "CPRB:01:<session %08X>:<mailbox bus %08X>" (41 bytes in all).
 * The DSP writes UYVY 1280x480 into the buffers; L1 is the video capture layer (YUV). */

#define CPR_HOST_MAGIC 0x48525043u     /* "CPRH" */
#define CPR_DSP_MAGIC  0x44525043u     /* "CPRD" */
#define CPR_VERSION    2u
#define CPR_FMT_UYVY   0x1010u

static struct {
    volatile uint32_t *mbx;            /* host block; DSP block at word 16 */
    uint32_t bus, session, cfg_seq, ack;
    unsigned long flips, stale, jumps, badbuf;
    uint32_t sent;                     /* AUs sent in this session (live.inc) */
    uint64_t rx_us[64], sent_us[64];              /* their send times, by sent & 63: latency to the flip */
    uint32_t sei_n;                    /* bytes of the session SEI alone at the start of cm.sei (periodic resend) */
    uint32_t dec_base; int have_base;
} cpr;

static const uint8_t cpr_uuid[16] = { 'b','m','w','-','c','i','c','-','r','g','b','-','m','b','x','1' };

static int cpr_mailbox(void)
{
    off64_t off = 0; size_t contig = 0; void *p;
    if (cpr.mbx) return 0;
    p = mmap(0, 4096, PROT_READ | PROT_WRITE | PROT_NOCACHE, MAP_PHYS | MAP_ANON | MAP_SHARED, NOFD, 0);
    if (p == MAP_FAILED) { lg("CPR mailbox mmap errno %d", errno); return -1; }
    if (mem_offset64(p, NOFD, 4096, &off, &contig) != 0 || contig < 4096 || off < 0x1000 || off + 0x1000 > 0x60000000) {
        lg("CPR mailbox phys 0x%llx contig %u: not usable (errno %d)", (unsigned long long)off, (unsigned)contig, errno);
        munmap(p, 4096); return -1;
    }
    memset(p, 0, 4096);
    cpr.mbx = (volatile uint32_t *)p; cpr.bus = (uint32_t)off;
    lg("CPR mailbox 4 KiB uncached at %p, phys = bus 0x%08x", p, (unsigned)cpr.bus);
    return 0;
}

/* new stream session: host block, SEI. Buffers: the plugin's L1 surfaces. */
/* SPS and PPS of an avcC record as 4-byte-length NALs at o (max room); returns bytes or 0.
   Car run 8: SPS/PPS only as the stream header -> the port's DSP rejected the PPS (libavc
   0x204, insufficient data: nothing after it in the buffer) and every slice after it. */
static uint32_t cpr_avcc_nals(unsigned char *o, uint32_t room, const uint8_t *c, uint32_t n)
{
    uint32_t i = 6, p = 0, k, j, cnt;
    if (!c || n < 7 || c[0] != 1) return 0;
    for (k = 0; k < 2; k++) {
        cnt = k ? c[i++] : (c[5] & 31u);
        for (j = 0; j < cnt; j++) {
            uint32_t len;
            if (i + 2 > n) return 0;
            len = (uint32_t)c[i] << 8 | c[i + 1]; i += 2;
            if (i + len > n) return 0;
            if (j == 0) {                          /* only the first of each (as the port does) */
                uint32_t m = len;
                if (p + 4 + len > room) return 0;
                memcpy(o + p + 4, c + i, len);
                o[p] = 0; o[p + 1] = 0; o[p + 2] = (unsigned char)(m >> 8); o[p + 3] = (unsigned char)m;
                p += 4 + m;
            }
            i += len;
        }
        if (!k && i >= n) return 0;
    }
    return p;
}

/* keep: same picture size as the running session -> only the SEI (with the new SPS/PPS) is rebuilt, the session,
 * the host block and the DSP block stay (car 2026-12-15: every IDR request brings a new avcC; a new session each time
 * reset rgbout's staging and its picture counters, and the picture crawled) */
static uint32_t cpr_session(unsigned char *sei, uint32_t room, const uint8_t *avcc, uint32_t avcc_n, int keep)
{
    volatile uint32_t *h;
    uint32_t b[3], i, p = 4;
    if (cpr_mailbox()) return 0;
    h = cpr.mbx;
    if (keep && cpr.session) goto sei_only;
    do cpr.session = (uint32_t)now_us() * 0x19660du + 0x3c6ef35fu; while (!cpr.session);
    /* picture centred in the 1280 px surfaces: the DSP writes at an offset (car 2026-12-15: cutting the L1 window
       to 800 px showed only part of it) */
    for (i = 0; i < 3; i++) b[i] = cm.bus[i < cm.nbuf ? i : 0] + ((CM_W - cm.w) / 2u & ~15u) * 2u;
    h[3] = 0;                                    /* enable 0 while written */
    for (i = 16; i < 32; i++) h[i] = 0;          /* DSP block */
    cpr.cfg_seq++; if (!cpr.cfg_seq) cpr.cfg_seq = 1;
    cpr.ack = 0; cpr.have_base = 0; cpr.sent = 0;
    h[0] = CPR_HOST_MAGIC; h[1] = CPR_VERSION; h[2] = cpr.cfg_seq;
    h[4] = CPR_FMT_UYVY; h[5] = CM_W; h[6] = CM_H; h[7] = cm.stride;
    h[8] = b[0]; h[9] = b[1]; h[14] = b[2];
    h[10] = 0; h[11] = cpr.session; h[12] = 0;
    /* segt.on: the DSP's PCI segment-size / host-RAM rate tests (rgb: segt lines, PCIM_SEG_TIMING builds) */
    h[13] = access("/mnt/hbdebug/aap/segt.on", F_OK) == 0 ? 0x400u : 0u;
    /* clock control (+0x080, src/c64avc/shim/clkpub.h): the DSP publishes its A/V clock at +0x0a0 every 20 ms */
    h[0x80 / 4 + 3] = 0;
    for (i = 0xa0 / 4; i < 0xe0 / 4; i++) h[i] = 0;
    h[0x80 / 4 + 0] = 0x48435043u; h[0x80 / 4 + 1] = 1; h[0x80 / 4 + 2] = cpr.session; h[0x80 / 4 + 4] = 20;
    h[0x80 / 4 + 3] = 1;
    h[3] = 1;
    lg("CPR host block: version %u cfg_seq %u session %08X fmt 0x%x %ux%u stride %u buf_bus %08x %08x %08x, mailbox bus %08X",
       CPR_VERSION, (unsigned)cpr.cfg_seq, (unsigned)cpr.session, CPR_FMT_UYVY, CM_W, CM_H, (unsigned)cm.stride,
       (unsigned)b[0], (unsigned)b[1], (unsigned)b[2], (unsigned)cpr.bus);
sei_only:
    /* SEI NAL with a 4-byte length (the stream to the DSP is AVC) */
    sei[p++] = 0x06; sei[p++] = 0x05; sei[p++] = 41;
    memcpy(sei + p, cpr_uuid, 16); p += 16;
    sprintf((char *)sei + p, "CPRB:01:%08X:%08X", (unsigned)cpr.session, (unsigned)cpr.bus); p += 25;
    sei[p++] = 0x80;
    sei[0] = 0; sei[1] = 0; sei[2] = 0; sei[3] = (unsigned char)(p - 4);
    cpr.sei_n = p;
    {   /* then SPS + PPS in band, so the IDR follows them in the DSP's stream */
        uint32_t q = cpr_avcc_nals(sei + p, room - p, avcc, avcc_n);
        if (!q) lg("CPR avcC (%u bytes) not usable: SPS/PPS not sent in band", (unsigned)avcc_n);
        p += q;
    }
    return p;
}

/* DSP block: buffer index to show now, or -1. Acks what it returns. */
static int cpr_poll(void)
{
    volatile uint32_t *d;
    uint32_t done, done2, buf, step;
    if (!cpr.mbx) return -1;
    d = cpr.mbx + 16;
    if (d[0] != CPR_DSP_MAGIC || d[10] != cpr.session || d[11] != cpr.cfg_seq) return -1;
    done = d[1]; buf = d[2]; done2 = d[1];
    if (done != done2 || done == cpr.ack) return -1;            /* torn or nothing new */
    if (d[15] != CPR_VERSION) {
        if (cpr.stale++ < 5) lg("CPR DSP contract version %u, ours %u: not flipped", (unsigned)d[15], CPR_VERSION);
        return -1;
    }
    if (buf > 2) { if (cpr.badbuf++ < 5) lg("CPR done_seq %u says buffer %u: not flipped", (unsigned)done, (unsigned)buf); return -1; }
    step = done - cpr.ack;
    if (step > 2 && cpr.jumps++ < 10) lg("CPR done_seq %u after ack %u (contract: +1/+2): taken anyway", (unsigned)done, (unsigned)cpr.ack);
    cpr.ack = done;
    cpr.mbx[10] = done;                                         /* ack_seq */
    if (!cpr.flips++) lg("CPR first picture: done_seq %u buffer %u colour 0x%08x", (unsigned)done, (unsigned)buf, (unsigned)d[14]);
    return (int)(buf < cm.nbuf ? buf : 0);
}

/* clkpub's clock block (+0x0a0, seqlock) as the words 32..39 of an aargb status block, for ck_poll:
 * 32/39 seq, 33 ref (45 kHz, -1 = not started), 35 mode (a change = rebase), 36 DSP tick, 37 valid, 38 rebases.
 * 0: a new consistent snapshot in v. */
static int cpr_clock(uint32_t v[40])
{
    volatile uint32_t *k;
    uint32_t s1, s2;
    if (!cpr.mbx) return -1;
    k = cpr.mbx + 0xa0 / 4;
    s1 = k[1];
    if (k[0] != 0x44435043u || (s1 & 1u) || k[14] != cpr.session) return -1;
    v[33] = k[5]; v[35] = k[6]; v[36] = k[2]; v[38] = k[13];
    s2 = k[1];
    if (s1 != s2) return -1;
    v[1] = 3; v[32] = v[39] = s1; v[34] = 0; v[37] = 1;
    return 0;
}

/* pictures the DSP skipped in this session (block +0x74) */
static uint32_t cpr_skipped(void)
{
    volatile uint32_t *d = cpr.mbx ? cpr.mbx + 16 : 0;
    return d && d[0] == CPR_DSP_MAGIC && d[10] == cpr.session ? cpr.mbx[0x74 / 4] : 0u;
}

/* pictures decoded by the DSP in this session (block +0x70), for the flow control */
static int cpr_decoded(uint32_t *n)
{
    volatile uint32_t *d;
    if (!cpr.mbx) return -1;
    d = cpr.mbx + 16;
    if (d[0] != CPR_DSP_MAGIC || d[10] != cpr.session) return -1;
    *n = cpr.mbx[0x70 / 4];   /* mailbox +0x70 (rgbout.c: DSP block words at +0x40, decoded at +0x70) */
    return 0;
}
