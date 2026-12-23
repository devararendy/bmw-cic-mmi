/* libcicaa.so - Android Auto head-unit protocol for the BMW CIC (QNX 6.3.2 / SH4).
 *
 * Loaded on demand (dlopen) by the AAPlugin HMI plugin from /mnt/hbdebug/aap/.
 * cicaa_start() spawns one worker (512 KB stack):
 *   USB (io-usb client) -> AOA switch -> accessory bulk pipes -> AA version ->
 *   TLS 1.2 (head unit = client) -> service discovery -> video/audio/input channels.
 * Video and audio are handed to the cicaalive process through shared-memory rings
 * (/cicaa_live, /cicaa_audio). Nothing is written to disk.
 *
 * Head-unit certificate/key: /mnt/hbdebug/aap/hu.crt + hu.key (PEM). They are NOT
 * part of this project: the installer copies them from the USB stick (AAHU.CRT,
 * AAHU.KEY). Without them the phone rejects the TLS handshake.
 *
 * Logging: only when /mnt/hbdebug/aap/logs.on exists (toggled by the plugin's
 * "Logs" button). Then lines go to /mnt/hbdebug/aap/logs/cicaa.log. */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>
#include <pthread.h>
#include <sched.h>
#include "aa_core.h"
#include "aa_usb.h"
#include "cic_entropy.h"
#include "aap_paths.h"

static char g_status[128] = "not started";
static char g_result[192] = "";
static volatile int g_busy = 0;
static int g_logon = 0;

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}
static double g_t0;
static void lg(const char *fmt, ...)
{
    char line[320];
    int p, fd;
    va_list ap;
    if (!g_logon) return;
    p = snprintf(line, sizeof line, "[%7.2f] ", now_s() - g_t0);
    va_start(ap, fmt);
    vsnprintf(line + p, sizeof line - p, fmt, ap);
    va_end(ap);
    fd = open(AAP_LOGDIR "/cicaa.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return;
    write(fd, line, strlen(line)); write(fd, "\n", 1); close(fd);
}
static void st(const char *s) { snprintf(g_status, sizeof g_status, "%s", s); lg("STATUS %s", s); }

int cicaa_entropy(void *d, unsigned char *o, size_t n, size_t *olen)
{
    int fd;
    ssize_t r;
    (void)d;
    *olen = 0;
    fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0) fd = open("/dev/random", O_RDONLY);
    /* The CIC has no random device: timing jitter, chained through a RAM-only seed. */
    if (fd < 0) return cic_jitter_entropy(AAP_SEED, o, n, olen);
    r = read(fd, o, n);
    close(fd);
    if (r <= 0) return -0x003C;
    *olen = (size_t)r;
    return 0;
}

/* load whole file + NUL (PEM parser wants the terminator counted) */
static unsigned char *slurp(const char *path, size_t *n)
{
    int fd = open(path, O_RDONLY);
    unsigned char *b;
    long sz;
    if (fd < 0) return 0;
    sz = lseek(fd, 0, SEEK_END);
    lseek(fd, 0, SEEK_SET);
    if (sz <= 0 || sz > 65536) { close(fd); return 0; }
    b = malloc((size_t)sz + 1);
    if (!b) { close(fd); return 0; }
    if (read(fd, b, (size_t)sz) != sz) { free(b); close(fd); return 0; }
    close(fd);
    b[sz] = 0;
    *n = (size_t)sz + 1;
    return b;
}

/* The session thread (USB read, TLS decrypt, video and audio to the rings) as the CarPlay port's
 * screen receive thread (bmw-cic-mmi cicplay.c): at a flat high priority, decrypting heavy video can
 * starve HmiMain's priority-9 executor (watchdog resets); at a flat low one it stalls behind busy
 * tasks. SCHED_SPORADIC: priority 11 for 10 ms per 50 ms (20 % of the CPU), 8 beyond that;
 * round-robin at 8 if the kernel refuses it. */
#ifdef __QNXNTO__
static void session_prio(void)
{
    struct sched_param sp; int pol, rc;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = 11;
    sp.sched_ss_low_priority = 8;
    sp.sched_ss_max_repl = 32;              /* many short reads per frame: replenishments last a key frame */
    sp.sched_ss_repl_period.tv_sec = 0; sp.sched_ss_repl_period.tv_nsec = 50 * 1000000L;
    sp.sched_ss_init_budget.tv_sec = 0; sp.sched_ss_init_budget.tv_nsec = 10 * 1000000L;
    rc = pthread_setschedparam(pthread_self(), SCHED_SPORADIC, &sp);
    if (rc) {
        memset(&sp, 0, sizeof sp); sp.sched_priority = 8;
        lg("session thread: SCHED_SPORADIC refused (%d): round-robin 8 rc=%d", rc,
           pthread_setschedparam(pthread_self(), SCHED_RR, &sp));
    }
    pthread_getschedparam(pthread_self(), &pol, &sp);
    lg("session thread priority %d policy %d%s", sp.sched_priority, pol, pol == SCHED_SPORADIC ? " (sporadic 11/8, 10 ms per 50 ms)" : "");
}
#else
static void session_prio(void) {}
#endif

static void *worker(void *arg)
{
    aa_transport_t t;
    aa_pki_t pki;
    unsigned char *crt, *key;
    size_t cn = 0, kn = 0;
    char sum[160];
    int stage;
    (void)arg;
    g_t0 = now_s();
    /* Installer diagnostics: record the library actually running this boot. */
    {
        static const char version[] = AAP_VERSION "\n";
        int fd = open("/dev/shmem/aap.runtime", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) { write(fd, version, sizeof(version) - 1); close(fd); }
    }
    g_logon = access(AAP_LOGS_ON, F_OK) == 0;
    if (g_logon) mkdir(AAP_LOGDIR, 0755);
    lg("=== libcicaa " AAP_VERSION " ===");
    session_prio();
    crt = slurp(AAP_DIR "/hu.crt", &cn);
    key = slurp(AAP_DIR "/hu.key", &kn);
    if (!crt || !key) {
        free(crt); free(key);
        snprintf(g_result, sizeof g_result, "hu.crt/hu.key missing (put AAHU.CRT/AAHU.KEY on the USB stick and reinstall)");
        st("AA certificate missing");
        g_busy = 0;
        return 0;
    }
    pki.crt = crt; pki.crt_len = cn; pki.key = key; pki.key_len = kn; pki.origin = "hu.crt/hu.key";
    st("Waiting for phone on USB...");
    /* 30 s instead of 120 s: a Connect without phone used to stay armed for two minutes
       and then connected by surprise when the phone was plugged in later. */
    {
        extern int g_aa_stale_frames;
        extern int g_aa_lost;
        int tries;
        g_aa_lost = 0;
        for (tries = 0; tries < 2; ++tries) {
            g_aa_stale_frames = 0;
            if (aa_usb_open(lg, st, 30, &t) != 0) {
                snprintf(g_result, sizeof g_result, "no Android Auto phone detected");
                st("No phone");
                aa_usb_close();
                break;
            }
            stage = aa_session(&t, &pki, lg, st, sum, sizeof sum);
            snprintf(g_result, sizeof g_result, "stage %d/7: %s", stage, sum);
            /* V61 (issue 45): version answered, TLS not, and frames of an old session seen:
               the phone is stuck in the session that broke. USB reset of the phone and one
               more attempt (it enumerates again and starts AA afresh). */
            if (tries == 0 && stage == 1 && g_aa_stale_frames > 0) {
                lg("V61 phone stuck in an old session (%d stale frames) -> USB reset, retry", g_aa_stale_frames);
                st("AA: resetting the phone's USB");
                aa_usb_reset();
                aa_usb_close();
                sleep(3);
                continue;
            }
            st(stage >= 7 ? "Session ended" : "Session ended with error");
            aa_usb_close();
            break;
        }
    }
    free(crt); free(key);
    lg("RESULT %s", g_result);
    g_busy = 0;
    return 0;
}

int cicaa_start(void)
{
    pthread_attr_t a;
    pthread_t t;
    if (g_busy) return 1;
    g_busy = 1;
    g_result[0] = 0;
    snprintf(g_status, sizeof g_status, "starting...");
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&a, 512 * 1024);
    if (pthread_create(&t, &a, worker, 0) != 0) {
        g_busy = 0;
        snprintf(g_status, sizeof g_status, "error creating thread");
        return -1;
    }
    return 0;
}
const char *cicaa_status(void) { return g_status; }
const char *cicaa_result(void) { return g_result; }
int cicaa_busy(void) { return g_busy; }
