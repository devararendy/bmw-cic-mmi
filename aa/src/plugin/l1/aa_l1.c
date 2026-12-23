/* aa_l1.c: the AA plugin's L1 route, as the bmw-cic-mmi CarPlay port does it (its l1_layer.c, unchanged,
 * owns L1 inside HmiMain).
 *
 *  - aal1_start (HMI thread, before cicaalive starts): Carmine's BARs (PCI 10cf:202b), l1_setup (libgf objects,
 *    the lmgrShowDisplayables hook, three 1280x480 UYVY surfaces on gf 6, zone 2 first), their bus addresses and
 *    stride into AAP_L1_SHM for cicaalive's config SEI, then the flip thread. Done once per process; the
 *    surfaces stay (the DSP may still write into them after a session).
 *  - flip thread (FIFO 30, 1 ms): cicaalive publishes its DSP status block (VRAM offset + session) in AAP_ST_SHM;
 *    each new picture (status seq / buf) -> l1_flip (registers, at a vsync); a new picture width -> l1_set_width
 *    (L1's window cut to it and centred); l1_timer every poll.
 *  - the plugin shows {29} and calls aal1_take / aal1_assert; menu, camera, end -> aal1_handback. The hook hands
 *    back by itself before HmiMain's own lists with cid 28 (camera). */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#ifdef __QNXNTO__
#include <hw/pci.h>
#include <sys/neutrino.h>
#endif

#include "aa_l1.h"
#include "aap_paths.h"
#include "cp_log.h"
#include "l1_layer.h"
#include "rgb_mailbox.h"

#undef TAG
#define TAG "aal1"
#define ST_MAGIC 0x53524141u          /* "AARS": src/aargb status block */

volatile int aal1_logs;

void aal1_logf(char lvl, const char *tag, const char *fmt, ...)
{
    char b[400];
    int n, f;
    struct timespec t;
    va_list ap;
    if (!aal1_logs)
        return;
    clock_gettime(CLOCK_MONOTONIC, &t);
    n = snprintf(b, sizeof b, "%lu.%03lu %c/%s: ", (unsigned long)t.tv_sec, (unsigned long)(t.tv_nsec / 1000000L),
                 lvl, tag);
    va_start(ap, fmt);
    n += vsnprintf(b + n, sizeof b - (size_t)n - 1, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof b - 2)
        n = (int)sizeof b - 2;
    b[n++] = '\n';
    f = open(AAP_LOGDIR "/plugin.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (f < 0)
        return;
    write(f, b, (size_t)n);
    close(f);
}

/* ---------------- Carmine BARs (rgb_mailbox.h) ---------------- */
static struct cpr_bar g_bar2, g_bar3;

void cpr_bar2(struct cpr_bar *b) { *b = g_bar2; }
void cpr_bar3(struct cpr_bar *b) { *b = g_bar3; }

int cpr_vram_bus(uint64_t paddr, uint64_t len, uint32_t *bus)
{
    uint64_t v;
    if (!g_bar2.valid || paddr < g_bar2.cpu || len > g_bar2.size || paddr - g_bar2.cpu > g_bar2.size - len)
        return -1;
    v = g_bar2.pci + (paddr - g_bar2.cpu);
    if (v + len > 0x100000000ULL)
        return -1;
    *bus = (uint32_t)v;
    return 0;
}

static int bars_read(void)
{
#ifdef __QNXNTO__
    struct pci_dev_info inf;
    int pci;
    void *dev;
    memset(&inf, 0, sizeof inf);
    inf.VendorId = 0x10cf;
    inf.DeviceId = 0x202b;
    if (ThreadCtl(_NTO_TCTL_IO, 0) == -1) {
        LOGE(TAG, "ThreadCtl(IO) errno %d", errno);
        return -1;
    }
    if ((pci = pci_attach(0)) == -1) {
        LOGE(TAG, "pci_attach failed");
        return -1;
    }
    if (!(dev = pci_attach_device(NULL, PCI_SHARE | PCI_SEARCH_VENDEV, 0, &inf))) {
        LOGE(TAG, "Carmine not on PCI");
        return -1;
    }
    g_bar2.cpu = PCI_MEM_ADDR(inf.CpuBaseAddress[2]);
    g_bar2.pci = PCI_MEM_ADDR(inf.PciBaseAddress[2]);
    g_bar2.size = inf.BaseAddressSize[2];
    g_bar2.valid = g_bar2.size != 0;
    g_bar3.cpu = PCI_MEM_ADDR(inf.CpuBaseAddress[3]);
    g_bar3.pci = PCI_MEM_ADDR(inf.PciBaseAddress[3]);
    g_bar3.size = inf.BaseAddressSize[3];
    g_bar3.valid = g_bar3.size != 0;
    LOGI(TAG, "Carmine BAR2 cpu 0x%llx bus 0x%llx size 0x%llx, BAR3 cpu 0x%llx size 0x%llx",
         (unsigned long long)g_bar2.cpu, (unsigned long long)g_bar2.pci, (unsigned long long)g_bar2.size,
         (unsigned long long)g_bar3.cpu, (unsigned long long)g_bar3.size);
    return g_bar2.valid && g_bar3.valid ? 0 : -1;
#else
    return g_bar2.valid && g_bar3.valid ? 0 : -1;
#endif
}

/* ---------------- flip thread ---------------- */
static struct l1_surface g_s[L1_NSURF];
static int g_started;                 /* 1 ok, -1 failed for good */
static pthread_t g_th;
static volatile unsigned long g_flips;   /* pictures flipped onto L1 (flip thread) */

/* AAP_ST_SHM: "AAST off session" (hex) */
static int st_read(uint32_t *off, uint32_t *session)
{
    char b[64];
    unsigned o, s;
    int n, f = open(AAP_ST_SHM, O_RDONLY);
    if (f < 0)
        return -1;
    n = (int)read(f, b, sizeof b - 1);
    close(f);
    if (n <= 0)
        return -1;
    b[n] = 0;
    if (sscanf(b, "AAST %x %x", &o, &s) != 2)
        return -1;
    *off = o;
    *session = s;
    return 0;
}

/* Monotonic low word, modulo 2^32 us. Intervals rounded up to ms,
 * bin 101 means >100 ms. Keep the last timestamp across five-second reports. */
typedef struct {
    uint32_t last, start, hist[102], maxgap, n, over45, over50, over60;
    uint32_t wait_sum, wait_max, ready_sum, ready_max, tagged, timeouts, missing;
    int active;
} flip_stats_t;

static uint32_t flip_clock(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)ts.tv_sec * 1000000u + (uint32_t)ts.tv_nsec / 1000u;
}

static unsigned flip_pct(const flip_stats_t *s, unsigned pct)
{
    unsigned i, n = 0;
    for (i = 0; i <= 100; ++i) {
        n += s->hist[i];
        if (n * 100u >= s->n * pct) return i;
    }
    return 101;
}

/* Keep log file I/O off the FIFO flip thread. */
static pthread_mutex_t report_lock = PTHREAD_MUTEX_INITIALIZER;
static flip_stats_t report_stats;
static uint32_t report_seq;
static void flip_report(void)
{
    flip_stats_t copy, *s = &copy;
    uint32_t seq;
    pthread_mutex_lock(&report_lock);
    seq = report_seq;
    if (seq) copy = report_stats;
    report_seq = 0;
    pthread_mutex_unlock(&report_lock);
    if (!seq) return;
    LOGI(TAG, "flip seq=%u n=%u gap_ms p50=%u p95=%u p99=%u max_us=%u gt45=%u gt50=%u gt60=%u",
         seq, s->n, flip_pct(s,50), flip_pct(s,95), flip_pct(s,99), s->maxgap, s->over45, s->over50, s->over60);
    LOGI(TAG, "flip seq=%u ruf_us avg=%u max=%u timeouts=%u missing=%u ready_flip_us n=%u avg=%u max=%u",
         seq, s->wait_sum / s->n, s->wait_max, s->timeouts, s->missing, s->tagged,
         s->tagged ? s->ready_sum / s->tagged : 0u, s->ready_max);
}

static void flip_note(flip_stats_t *s, uint32_t now, uint32_t ready, unsigned wait, uint32_t seq)
{
    uint32_t gap = now - s->last, age = now - ready;
    s->last = now;
    if (!s->active) { s->active = 1; s->start = now; return; }
    ++s->n;
    ++s->hist[gap > 100000u ? 101 : (gap + 999u) / 1000u];
    if (gap > s->maxgap) s->maxgap = gap;
    s->over45 += gap > 45000u;
    s->over50 += gap > 50000u;
    s->over60 += gap > 60000u;
    s->wait_sum += wait;
    if (wait > s->wait_max) s->wait_max = wait;
    if (ready && age < 5000000u) {
        ++s->tagged;
        s->ready_sum += age;
        if (age > s->ready_max) s->ready_max = age;
    }
    if (now - s->start < 5000000u) return;
    if (aal1_logs && pthread_mutex_trylock(&report_lock) == 0) {
        report_stats = *s;
        report_seq = seq;
        pthread_mutex_unlock(&report_lock);
    }
    memset(s, 0, sizeof(*s));
    s->last = s->start = now;
    s->active = 1;
}

static void *flip_main(void *u)
{
    volatile uint32_t *stv = 0;
    uint32_t st_off = 0, session = 0, last_seq = 0, last_w = 0, t = 0;
    unsigned long flips = 0, late = 0;
    flip_stats_t stats = {0};
    struct sched_param sp;
    int pol;
    (void)u;
    pthread_getschedparam(pthread_self(), &pol, &sp);
    sp.sched_priority = 30;           /* above HmiMain's own threads: flips are not late while it animates */
    LOGI(TAG, "flip thread priority 30: rc %d", pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp));
    for (;; t++) {
        uint32_t seq, buf, w, ready;
        int wait_us = -1;
        int rc;
        usleep(1000);
        if (!(t % 50u)) {             /* the status block of cicaalive's session */
            uint32_t o, s;
            if (st_read(&o, &s) != 0)
                continue;
            if ((o != st_off || !stv) && g_bar2.valid && (uint64_t)o + 256u <= g_bar2.size) {
#ifdef __QNXNTO__
                void *p = mmap_device_memory(NULL, 4096, PROT_READ | PROT_NOCACHE, 0, g_bar2.cpu + (o & ~4095u));
                if (p != MAP_FAILED) {
                    if (stv)
                        munmap_device_memory((void *)((uintptr_t)stv & ~(uintptr_t)4095u), 4096);
                    stv = (volatile uint32_t *)((char *)p + (o & 4095u));
                    st_off = o;
                    LOGI(TAG, "DSP status block at VRAM 0x%08x", (unsigned)o);
                }
#endif
            }
            if (s != session) {
                session = s;
                last_seq = 0;
                memset(&stats, 0, sizeof stats);
                LOGI(TAG, "session %08x", (unsigned)s);
            }
        }
        l1_timer();
        if (!stv || stv[0] != ST_MAGIC || stv[4] != session)
            continue;
        w = stv[22] >> 16;
        if (w && w != last_w) {
            last_w = w;
            l1_set_width(w);
            LOGI(TAG, "picture width %u", (unsigned)w);
        }
        seq = stv[2];
        buf = stv[3];
        if (!seq || seq == last_seq || buf >= L1_NSURF || stv[2] != seq)
            continue;
        ready = stv[6];
        if (stv[5] != seq) ready = 0;
        rc = l1_flip_timed((int)buf, CPR_YCC_VALID, &wait_us);   /* the DSP repacks the stream's YCbCr (limited range) */
        if (rc == L1_FLIP_LATE) {
            ++stats.timeouts;
            late++;
            continue;                 /* again at the next poll */
        }
        if (!rc && wait_us >= 0) {
            if (last_seq && seq - last_seq > 1u) stats.missing += seq - last_seq - 1u;
            flip_note(&stats, flip_clock(), ready, (unsigned)wait_us, seq);
        } else memset(&stats, 0, sizeof stats);
        last_seq = seq;
        if (rc != 0 && rc != L1_FLIP_TAKE_FAILED)
            LOGW(TAG, "l1_flip(%u) rc %d", (unsigned)buf, rc);
        g_flips++;
        if (!flips++)
            LOGI(TAG, "first picture flipped (buffer %u, seq %u)", (unsigned)buf, (unsigned)seq);
        else if (!(flips % 3000u))
            LOGI(TAG, "flips %lu, late %lu", flips, late);
    }
    return 0;
}

int aal1_start(void)
{
    const char *code = 0;
    char b[96];
    int f, n;
    if (g_started)
        return g_started > 0 ? 0 : -1;
    g_started = -1;
    if (bars_read() != 0) {
        LOGE(TAG, "no Carmine BARs: no L1 route");
        return -1;
    }
    if (l1_setup(g_s, &code) != 0) {
        LOGE(TAG, "l1_setup failed: %s", code ? code : "?");
        return -1;
    }
    n = snprintf(b, sizeof b, "AAL1 %d %x %x %x %x\n", L1_NSURF, (unsigned)L1_STRIDE, (unsigned)g_s[0].bus,
                 (unsigned)g_s[1].bus, (unsigned)g_s[2].bus);
    f = open(AAP_L1_SHM, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (f < 0 || write(f, b, (size_t)n) != n) {
        LOGE(TAG, AAP_L1_SHM " not written (errno %d)", errno);
        if (f >= 0)
            close(f);
        return -1;
    }
    close(f);
    if (pthread_create(&g_th, 0, flip_main, 0) != 0) {
        LOGE(TAG, "flip thread not started");
        unlink(AAP_L1_SHM);
        return -1;
    }
    LOGI(TAG, "L1 route ready: %s", b);
    g_started = 1;
    return 0;
}

void aal1_take(void)
{
    if (g_started > 0 && l1_take() < 0)
        LOGE(TAG, "l1_take failed (capture unbind)");
}

void aal1_assert(void)
{
    if (g_started > 0)
        l1_assert("own show");
}

void aal1_handback(const char *why)
{
    if (g_started > 0)
        l1_handback(why);
}

void aal1_tick(void)
{
    if (g_started > 0)
        l1_tick();
    flip_report();
}

int aal1_hmi_list(int *cids, int max) { return l1_hmi_list(cids, max); }

int aal1_state(void)
{
    return g_started > 0 ? l1_state() : 0;
}

unsigned long aal1_flips(void)
{
    return g_flips;
}

unsigned long aal1_hmi_shows(void)
{
    return g_started > 0 ? l1_hmi_shows() : 0;
}
