/* Asynchronous log for cicaalive and aadsp (as the CarPlay port's file_writer, bmw-cic-mmi 91ef794):
 * a line only goes into a 256 KB buffer; a writer thread at priority 10 (below the 13 of the
 * real-time loops) writes it to the file. A write to the HDD or flash can take tens to hundreds
 * of ms; with fprintf + fflush per line that stalled the video and audio loops (car 2026-12-15:
 * pictures read 1-2 s late, music gaps). Lines that do not fit are counted and the count is
 * logged once there is room again. Header-only: each program includes it once.
 *
 *   alog_open(FILE *f)     start (f = 0: logging off, alog_line drops everything)
 *   alog_line(s, n)        append n bytes (one or more whole lines), any thread
 *   alog_close()           write the rest, stop the thread (the FILE stays open)
 *   alog_crash(fd)         async-signal context: write what is buffered straight to fd */
#ifndef AAP_ALOG_H
#define AAP_ALOG_H
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define ALOG_BUF  (256u << 10)          /* power of two */
#define ALOG_PRIO 10

static struct {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    pthread_t tid;
    FILE *f;
    char buf[ALOG_BUF];
    volatile unsigned r, w;             /* monotonic byte counters */
    unsigned long lost;
    int on, quit;
} g_alog = { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER };

static void alog_put_locked(const char *s, unsigned n)
{
    unsigned o = g_alog.w & (ALOG_BUF - 1), k = ALOG_BUF - o;
    if (k > n) k = n;
    memcpy(g_alog.buf + o, s, k);
    if (n > k) memcpy(g_alog.buf, s + k, n - k);
    g_alog.w += n;
}

static void alog_line(const char *s, unsigned n)
{
    if (!g_alog.on || !n) return;
    pthread_mutex_lock(&g_alog.mu);
    if (g_alog.lost) {
        char m[64];
        int k = snprintf(m, sizeof m, "LOG %lu lines lost (buffer full)\n", g_alog.lost);
        if (k > 0 && (unsigned)k + n <= ALOG_BUF - (g_alog.w - g_alog.r)) { alog_put_locked(m, (unsigned)k); g_alog.lost = 0; }
    }
    if (n <= ALOG_BUF - (g_alog.w - g_alog.r)) alog_put_locked(s, n);
    else g_alog.lost++;
    pthread_cond_signal(&g_alog.cv);
    pthread_mutex_unlock(&g_alog.mu);
}

static void *alog_main(void *u)
{
    static char chunk[16u << 10];
    (void)u;
    {
        struct sched_param sp; int pol;
        pthread_getschedparam(pthread_self(), &pol, &sp);
        sp.sched_priority = ALOG_PRIO;
        pthread_setschedparam(pthread_self(), SCHED_RR, &sp);
    }
    pthread_mutex_lock(&g_alog.mu);
    for (;;) {
        unsigned n, o, k;
        while (g_alog.r == g_alog.w && !g_alog.quit) pthread_cond_wait(&g_alog.cv, &g_alog.mu);
        if (g_alog.r == g_alog.w && g_alog.quit) break;
        n = g_alog.w - g_alog.r;
        if (n > sizeof chunk) n = sizeof chunk;
        o = g_alog.r & (ALOG_BUF - 1); k = ALOG_BUF - o;
        if (k > n) k = n;
        memcpy(chunk, g_alog.buf + o, k);
        if (n > k) memcpy(chunk + k, g_alog.buf, n - k);
        g_alog.r += n;
        pthread_mutex_unlock(&g_alog.mu);
        fwrite(chunk, 1, n, g_alog.f);       /* the slow part, no lock held */
        if (g_alog.r == g_alog.w) fflush(g_alog.f);
        pthread_mutex_lock(&g_alog.mu);
    }
    pthread_mutex_unlock(&g_alog.mu);
    fflush(g_alog.f);
    return 0;
}

static int alog_open(FILE *f)
{
    if (!f || g_alog.on) return -1;
    g_alog.f = f; g_alog.r = g_alog.w = 0; g_alog.lost = 0; g_alog.quit = 0;
    if (pthread_create(&g_alog.tid, 0, alog_main, 0) != 0) return -1;
    g_alog.on = 1;
    return 0;
}

static void alog_close(void)
{
    if (!g_alog.on) return;
    pthread_mutex_lock(&g_alog.mu);
    g_alog.quit = 1;
    pthread_cond_signal(&g_alog.cv);
    pthread_mutex_unlock(&g_alog.mu);
    pthread_join(g_alog.tid, 0);
    g_alog.on = 0;
}

/* Signal handler: no locks. Whatever is buffered and not yet taken by the writer. */
static void alog_crash(int fd) __attribute__((unused));
static void alog_crash(int fd)
{
    unsigned r = g_alog.r, w = g_alog.w, o, k, n;
    if (fd < 0 || !g_alog.on || w - r > ALOG_BUF) return;
    n = w - r; o = r & (ALOG_BUF - 1); k = ALOG_BUF - o;
    if (k > n) k = n;
    write(fd, g_alog.buf + o, k);
    if (n > k) write(fd, g_alog.buf, n - k);
}
#endif
