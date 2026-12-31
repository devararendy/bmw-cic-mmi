#include "cp_log.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

enum cp_log_level cp_log_threshold = CP_LOG_INFO;
void (*cp_log_sink)(const char *line) = NULL;

static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;
static const char LEVEL_CHAR[] = {'E', 'W', 'I', 'D', 'T'};

/* Lines are built whole on the caller's stack (outside log_lock), then go to the sink or stderr
 * under log_lock: one write per line, no formatting contention between threads. */
static size_t prefix(char *line, size_t size, enum cp_log_level level, const char *tag)
{
    struct timespec ts;
    long sec, ms;
    char digits[24];
    size_t d = 0, n = 0, pad, tlen;
    unsigned long u;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    sec = (long)ts.tv_sec;
    ms = ts.tv_nsec / 1000000L;
    if (size < 24 || sec < 0 || ms < 0 || ms > 999) {
        int r = snprintf(line, size, "%6ld.%03ld %c %-8s ", sec, ms, LEVEL_CHAR[level], tag);
        return r < 0 ? 0 : (size_t)r < size ? (size_t)r : size - 1;
    }
    u = (unsigned long)sec;
    do {
        digits[d++] = (char)('0' + (u % 10u));
        u /= 10u;
    } while (u);
    for (pad = d < 6u ? 6u - d : 0u; pad > 0 && n + 1 < size; pad--)
        line[n++] = ' ';
    while (d > 0 && n + 1 < size)
        line[n++] = digits[--d];
    if (n + 6 < size) {
        line[n++] = '.';
        line[n++] = (char)('0' + (ms / 100));
        line[n++] = (char)('0' + ((ms / 10) % 10));
        line[n++] = (char)('0' + (ms % 10));
        line[n++] = ' ';
        line[n++] = LEVEL_CHAR[level];
        line[n++] = ' ';
    }
    tlen = strlen(tag);
    if (n + tlen + 1 < size) {
        memcpy(line + n, tag, tlen);
        n += tlen;
    } else if (n + 1 < size) {
        size_t take = size - 1 - n;
        memcpy(line + n, tag, take);
        n += take;
    }
    for (pad = tlen < 8u ? 8u - tlen : 0u; pad > 0 && n + 1 < size; pad--)
        line[n++] = ' ';
    if (n + 1 < size)
        line[n++] = ' ';
    line[n] = '\0';
    return n;
}

static void emit(const char *line)
{
    pthread_mutex_lock(&log_lock);
    if (cp_log_sink)
        cp_log_sink(line);
    else
        fprintf(stderr, "%s\n", line);
    pthread_mutex_unlock(&log_lock);
}

void cp_log(enum cp_log_level level, const char *tag, const char *fmt, ...)
{
    if (level > cp_log_threshold)
        return;
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    size_t n = prefix(line, sizeof(line), level, tag);
    vsnprintf(line + n, sizeof(line) - n, fmt, ap);
    va_end(ap);
    emit(line);
}

void cp_log_hex(enum cp_log_level level, const char *tag, const char *label,
                const uint8_t *data, size_t len, size_t max)
{
    static const char hex[] = "0123456789abcdef";
    if (level > cp_log_threshold)
        return;
    char line[1024];
    size_t n = prefix(line, sizeof(line), level, tag);
    int r = snprintf(line + n, sizeof(line) - n, "%s (%lu bytes):", label, (unsigned long)len);
    if (r > 0)
        n += (size_t)r < sizeof(line) - n ? (size_t)r : sizeof(line) - 1 - n;
    for (size_t i = 0; i < len && i < max && n + 4 < sizeof(line); i++) {
        line[n++] = ' ';
        line[n++] = hex[data[i] >> 4];
        line[n++] = hex[data[i] & 0x0fu];
    }
    if (len > max && n + 5 < sizeof(line)) {
        memcpy(line + n, " ...", 4);
        n += 4;
    }
    line[n] = '\0';
    emit(line);
}
