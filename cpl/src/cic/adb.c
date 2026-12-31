/* See adb.h. */
#include "adb.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "mbedtls/base64.h"
#include "mbedtls/bignum.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/pk.h"
#include "mbedtls/rsa.h"

#include "cp_log.h"
#include "wired/rsa_keygen.h"
#ifdef __QNXNTO__
#include <pthread.h>
#include <sched.h>
#define KEYGEN_PRIO 8   /* as lockdown.c: below io-usb and HmiMain, whose watchdog restarts the CIC otherwise */
#endif

#define TAG "adb"

#define A_CNXN 0x4e584e43u
#define A_AUTH 0x48545541u
#define A_OPEN 0x4e45504fu
#define A_OKAY 0x59414b4fu
#define A_CLSE 0x45534c43u
#define A_WRTE 0x45545257u
#define AUTH_TOKEN 1
#define AUTH_SIGNATURE 2
#define AUTH_PUBLICKEY 3
#define A_VERSION 0x01000001u
#define HEADER 24
#define USB_PACKET 512u       /* header transfers are asked for as one packet: a short one ends them */
#define RSA_BYTES 256
#define RSA_WORDS (RSA_BYTES / 4)
#define ANSWER_MS 5000        /* the phone's answer to anything but the question to its user */
#define STALL_MS 2000         /* the rest of a message whose header came */

enum st { S_FREE, S_OPENING, S_OPEN };
struct stream {
    enum st st;
    uint32_t local, remote;
    int busy;                 /* our last WRTE has no OKAY yet */
    adb_handler h;
    void *user;
};

struct adb {
    struct adb_usb usb;
    char key_file[128];
    int (*cancelled)(void);
    int have_key;
    mbedtls_pk_context pk;
    struct stream s[ADB_STREAMS];
    uint32_t next_id;
    uint32_t max_write;
    int dead;
    /* the message being received */
    uint8_t hdr[USB_PACKET];
    uint32_t cmd, arg0, arg1, len, got;
    int in_payload;
    long long payload_ms;
    uint8_t payload[ADB_MAX_PAYLOAD + 1]; /* + a 0 after it */
};

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static int is_cancelled(const struct adb *a) { return a->cancelled && a->cancelled(); }

/* ---- the key ---- */

struct rng {
    mbedtls_ctr_drbg_context drbg;
    int (*cancelled)(void);
};

/* Making a key takes long and mbed TLS cannot be stopped in it, but it asks for random numbers all the time. */
static int rng_get(void *ctx, unsigned char *out, size_t len)
{
    struct rng *r = ctx;
    if (r->cancelled && r->cancelled())
        return MBEDTLS_ERR_CTR_DRBG_REQUEST_TOO_BIG;
    return mbedtls_ctr_drbg_random(&r->drbg, out, len);
}

static int key_read(struct adb *a)
{
    unsigned char pem[4096];
    int fd = open(a->key_file, O_RDONLY), rc;
    ssize_t n;
    if (fd < 0)
        return -1;
    n = read(fd, pem, sizeof(pem) - 1);
    close(fd);
    if (n <= 0)
        return -1;
    pem[n] = 0;
    rc = mbedtls_pk_parse_key(&a->pk, pem, (size_t)n + 1, NULL, 0, NULL, NULL);
    memset(pem, 0, sizeof(pem));
    if (rc != 0 || mbedtls_pk_get_type(&a->pk) != MBEDTLS_PK_RSA || mbedtls_pk_get_len(&a->pk) != RSA_BYTES) {
        LOGW(TAG, "the key file is not a 2048 bit RSA key (%d): a new one is made", rc);
        mbedtls_pk_free(&a->pk);
        mbedtls_pk_init(&a->pk);
        return -1;
    }
    return 0;
}

static int key_write(struct adb *a)
{
    unsigned char pem[4096];
    char tmp[sizeof(a->key_file) + 8];
    size_t n;
    int fd, ok;
    if (mbedtls_pk_write_key_pem(&a->pk, pem, sizeof(pem)) != 0)
        return -1;
    n = strlen((char *)pem);
    snprintf(tmp, sizeof(tmp), "%s.new", a->key_file);
    fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    ok = fd >= 0 && write(fd, pem, n) == (ssize_t)n && fsync(fd) == 0;
    if (fd >= 0)
        close(fd);
    memset(pem, 0, sizeof(pem));
    return ok && rename(tmp, a->key_file) == 0 ? 0 : -1;
}

enum adb_end adb_key_prepare(struct adb *a)
{
    mbedtls_entropy_context ent;
    struct rng r;
    long long t0 = now_ms();
    int rc;
    if (a->have_key)
        return ADB_OK;
    if (key_read(a) == 0) {
        a->have_key = 1;
        return ADB_OK;
    }
    LOGI(TAG, "no key yet: making one");
#ifdef __QNXNTO__
    int policy = 0, lowered = 0;
    struct sched_param was;
    if (pthread_getschedparam(pthread_self(), &policy, &was) == 0 && was.sched_priority > KEYGEN_PRIO) {
        struct sched_param low = was;
        low.sched_priority = KEYGEN_PRIO;
        lowered = pthread_setschedparam(pthread_self(), policy, &low) == 0;
    }
#endif
    mbedtls_entropy_init(&ent);
    mbedtls_ctr_drbg_init(&r.drbg);
    r.cancelled = a->cancelled;
    rc = mbedtls_ctr_drbg_seed(&r.drbg, mbedtls_entropy_func, &ent, (const unsigned char *)"cpl-adb", 7);
    if (rc == 0)
        rc = mbedtls_pk_setup(&a->pk, mbedtls_pk_info_from_type(MBEDTLS_PK_RSA));
    if (rc == 0)
        rc = cp_rsa_gen_key_2048(mbedtls_pk_rsa(a->pk), rng_get, &r);
#ifdef __QNXNTO__
    if (lowered)
        (void)pthread_setschedparam(pthread_self(), policy, &was);
#endif
    mbedtls_ctr_drbg_free(&r.drbg);
    mbedtls_entropy_free(&ent);
    if (rc != 0) {
        mbedtls_pk_free(&a->pk);
        mbedtls_pk_init(&a->pk);
        if (is_cancelled(a))
            return ADB_CANCELLED;
        LOGE(TAG, "[adb.key] no key: -0x%04x", (unsigned)-rc);
        return ADB_KEY;
    }
    LOGI(TAG, "key made in %ld ms", (long)(now_ms() - t0));
    if (key_write(a) != 0)
        LOGW(TAG, "the key could not be stored: the phone will ask again next time");
    a->have_key = 1;
    return ADB_OK;
}

/* Android's own public key format (libcrypto_utils' RSAPublicKey: little-endian words, n0inv and R^2 mod n worked out),
 * base64, a name after it, a 0 at the end. The length with the 0, or 0. */
static size_t key_public(struct adb *a, char *out, size_t cap)
{
    static const char name[] = " cpl@cic";
    uint8_t raw[4 + 4 + RSA_BYTES * 2 + 4];
    mbedtls_mpi n, e, r, t;
    uint32_t n0, inv = 1;
    size_t len = 0;
    int i, rc;
    mbedtls_mpi_init(&n);
    mbedtls_mpi_init(&e);
    mbedtls_mpi_init(&r);
    mbedtls_mpi_init(&t);
    wr32(raw, RSA_WORDS);
    rc = mbedtls_rsa_export(mbedtls_pk_rsa(a->pk), &n, NULL, NULL, NULL, &e);
    if (rc == 0)
        rc = mbedtls_mpi_write_binary_le(&n, raw + 8, RSA_BYTES);
    if (rc == 0) {
        n0 = rd32(raw + 8);
        for (i = 0; i < 5; i++) /* Newton: inv = n0^-1 mod 2^32 */
            inv *= 2u - n0 * inv;
        wr32(raw + 4, 0u - inv);
        rc = mbedtls_mpi_lset(&t, 1);
    }
    if (rc == 0)
        rc = mbedtls_mpi_shift_l(&t, RSA_BYTES * 8 * 2);
    if (rc == 0)
        rc = mbedtls_mpi_mod_mpi(&r, &t, &n);
    if (rc == 0)
        rc = mbedtls_mpi_write_binary_le(&r, raw + 8 + RSA_BYTES, RSA_BYTES);
    if (rc == 0) {
        wr32(raw + 8 + 2 * RSA_BYTES, 65537);
        rc = mbedtls_base64_encode((unsigned char *)out, cap - sizeof(name), &len, raw, sizeof(raw));
    }
    mbedtls_mpi_free(&n);
    mbedtls_mpi_free(&e);
    mbedtls_mpi_free(&r);
    mbedtls_mpi_free(&t);
    if (rc != 0)
        return 0;
    memcpy(out + len, name, sizeof(name));
    return len + sizeof(name);
}

/* The phone's 20 byte token stands in the place of a SHA-1 digest. */
static int key_sign(struct adb *a, const uint8_t token[20], uint8_t sig[RSA_BYTES])
{
    mbedtls_entropy_context ent;
    struct rng r;
    int rc;
    mbedtls_entropy_init(&ent);
    mbedtls_ctr_drbg_init(&r.drbg);
    r.cancelled = NULL;
    rc = mbedtls_ctr_drbg_seed(&r.drbg, mbedtls_entropy_func, &ent, NULL, 0);
    if (rc == 0)
        rc = mbedtls_rsa_pkcs1_sign(mbedtls_pk_rsa(a->pk), rng_get, &r, MBEDTLS_MD_SHA1, 20, token, sig);
    mbedtls_ctr_drbg_free(&r.drbg);
    mbedtls_entropy_free(&ent);
    if (rc != 0)
        LOGE(TAG, "[adb.sign] -0x%04x", (unsigned)-rc);
    return rc;
}

/* ---- messages ---- */

static int send_msg(struct adb *a, uint32_t cmd, uint32_t arg0, uint32_t arg1, const uint8_t *data, size_t len)
{
    uint8_t h[HEADER];
    uint32_t sum = 0;
    size_t i, n;
    if (a->dead)
        return -1;
    for (i = 0; i < len; i++)
        sum += data[i];
    wr32(h, cmd);
    wr32(h + 4, arg0);
    wr32(h + 8, arg1);
    wr32(h + 12, (uint32_t)len);
    wr32(h + 16, sum);
    wr32(h + 20, cmd ^ 0xffffffffu);
    if (a->usb.out(a->usb.ctx, h, sizeof(h), 0) != 0)
        goto fail;
    for (i = 0; i < len; i += n) {
        n = len - i < ADB_USB_CHUNK ? len - i : ADB_USB_CHUNK;
        if (a->usb.out(a->usb.ctx, data + i, n, i + n == len) != 0)
            goto fail;
    }
    return 0;
fail:
    a->dead = 1;
    LOGW(TAG, "USB writing failed");
    return -1;
}

/* 1: a whole message is in cmd, arg0, arg1, payload, len. 0: not yet. -1: USB gone. */
static int recv_msg(struct adb *a, int timeout_ms)
{
    long long end = now_ms() + timeout_ms;
    for (;;) {
        int left = (int)(end - now_ms()), n;
        if (left < 1)
            left = 1;
        if (!a->in_payload) {
            n = a->usb.in(a->usb.ctx, a->hdr, USB_PACKET, left);
            if (n < 0)
                goto gone;
            if (n == 0)
                return 0;
            if (n != HEADER || (rd32(a->hdr) ^ rd32(a->hdr + 20)) != 0xffffffffu) {
                LOGD(TAG, "%d bytes that are no message: skipped", n); /* the rest of an earlier connection */
                if (now_ms() >= end)
                    return 0;
                continue;
            }
            a->cmd = rd32(a->hdr);
            a->arg0 = rd32(a->hdr + 4);
            a->arg1 = rd32(a->hdr + 8);
            a->len = rd32(a->hdr + 12);
            a->got = 0;
            if (a->len > ADB_MAX_PAYLOAD) {
                LOGE(TAG, "[adb.length] a message of %lu bytes", (unsigned long)a->len);
                goto gone;
            }
            if (a->len == 0)
                break;
            a->in_payload = 1;
            a->payload_ms = now_ms();
        } else {
            uint32_t want = a->len - a->got;
            want = (want + USB_PACKET - 1) & ~(USB_PACKET - 1);
            if (want > ADB_USB_CHUNK)
                want = ADB_USB_CHUNK;
            /* Rounded up it may pass the buffer's end by less than a packet only when len is the maximum, which is
             * itself a multiple of a packet. */
            n = a->usb.in(a->usb.ctx, a->payload + a->got, want, left);
            if (n < 0)
                goto gone;
            if (n == 0) {
                if (now_ms() - a->payload_ms > STALL_MS) {
                    LOGE(TAG, "[adb.stall] %lu of %lu bytes came", (unsigned long)a->got, (unsigned long)a->len);
                    goto gone;
                }
                if (now_ms() >= end)
                    return 0;
                continue;
            }
            a->got += (uint32_t)n;
            if (a->got > a->len) {
                LOGE(TAG, "[adb.length] %lu bytes for %lu", (unsigned long)a->got, (unsigned long)a->len);
                goto gone;
            }
            if (a->got == a->len)
                break;
        }
    }
    a->in_payload = 0;
    a->payload[a->len] = 0;
    return 1;
gone:
    a->dead = 1;
    return -1;
}

/* ---- connection ---- */

struct adb *adb_new(const struct adb_usb *usb, const char *key_file, int (*cancelled)(void))
{
    struct adb *a = calloc(1, sizeof(*a));
    if (!a)
        return NULL;
    a->usb = *usb;
    a->cancelled = cancelled;
    a->next_id = 1;
    a->max_write = 4096;
    snprintf(a->key_file, sizeof(a->key_file), "%s", key_file);
    mbedtls_pk_init(&a->pk);
    return a;
}

void adb_free(struct adb *a)
{
    int i;
    if (!a)
        return;
    for (i = 0; i < ADB_STREAMS; i++)
        adb_close(a, i);
    if (a->usb.close)
        a->usb.close(a->usb.ctx);
    mbedtls_pk_free(&a->pk);
    free(a);
}

enum adb_end adb_connect(struct adb *a, int allow_ms, void (*asking)(void *user), void *user)
{
    static const char banner[] = "host::features=shell_v2";
    long long end;
    int rc, signed_once = 0, offered = 0;
    enum adb_end e = adb_key_prepare(a);
    if (e != ADB_OK)
        return e;
    if (send_msg(a, A_CNXN, A_VERSION, ADB_MAX_PAYLOAD, (const uint8_t *)banner, sizeof(banner) - 1) != 0)
        return ADB_GONE;
    end = now_ms() + ANSWER_MS;
    while (now_ms() < end) {
        if (is_cancelled(a))
            return ADB_CANCELLED;
        rc = recv_msg(a, 100);
        if (rc < 0)
            return ADB_GONE;
        if (rc == 0)
            continue;
        if (a->cmd == A_CNXN) {
            char id[96];
            a->max_write = a->arg1 < ADB_MAX_PAYLOAD ? a->arg1 : ADB_MAX_PAYLOAD;
            if (a->max_write < 256)
                return ADB_NO_ANSWER;
            snprintf(id, sizeof(id), "%s", (char *)a->payload);
            LOGI(TAG, "connected: version %08lx, up to %lu bytes, \"%s\"", (unsigned long)a->arg0,
                 (unsigned long)a->arg1, id);
            return ADB_OK;
        }
        if (a->cmd != A_AUTH || a->arg0 != AUTH_TOKEN || a->len != 20)
            continue;
        if (!signed_once) {
            uint8_t sig[RSA_BYTES];
            signed_once = 1;
            if (key_sign(a, a->payload, sig) != 0)
                return ADB_KEY;
            if (send_msg(a, A_AUTH, AUTH_SIGNATURE, 0, sig, sizeof(sig)) != 0)
                return ADB_GONE;
            end = now_ms() + ANSWER_MS;
        } else if (!offered) {
            char pub[1024];
            size_t n = key_public(a, pub, sizeof(pub));
            offered = 1;
            if (!n)
                return ADB_KEY;
            if (send_msg(a, A_AUTH, AUTH_PUBLICKEY, 0, (const uint8_t *)pub, n) != 0)
                return ADB_GONE;
            LOGI(TAG, "the phone does not know our key: its user is asked");
            if (asking)
                asking(user);
            end = now_ms() + allow_ms;
        }
    }
    return offered ? ADB_NOT_ALLOWED : ADB_NO_ANSWER;
}

/* ---- streams ---- */

static struct stream *by_local(struct adb *a, uint32_t id)
{
    int i;
    for (i = 0; i < ADB_STREAMS; i++)
        if (a->s[i].st != S_FREE && a->s[i].local == id)
            return &a->s[i];
    return NULL;
}

int adb_open(struct adb *a, const char *service, adb_handler h, void *user)
{
    int i;
    for (i = 0; i < ADB_STREAMS && a->s[i].st != S_FREE; i++)
        ;
    if (i == ADB_STREAMS || strlen(service) + 1 > a->max_write)
        return -1;
    memset(&a->s[i], 0, sizeof(a->s[i]));
    a->s[i].st = S_OPENING;
    a->s[i].local = a->next_id++;
    a->s[i].h = h;
    a->s[i].user = user;
    if (send_msg(a, A_OPEN, a->s[i].local, 0, (const uint8_t *)service, strlen(service) + 1) != 0) {
        a->s[i].st = S_FREE;
        return -1;
    }
    return i;
}

size_t adb_max_write(const struct adb *a) { return a->max_write; }

int adb_write(struct adb *a, int stream, const uint8_t *data, size_t len)
{
    struct stream *s;
    if (stream < 0 || stream >= ADB_STREAMS || len == 0 || len > a->max_write)
        return -1;
    s = &a->s[stream];
    if (s->st != S_OPEN)
        return -1;
    if (s->busy)
        return 0;
    if (send_msg(a, A_WRTE, s->local, s->remote, data, len) != 0)
        return -1;
    s->busy = 1;
    return 1;
}

void adb_close(struct adb *a, int stream)
{
    struct stream *s;
    if (stream < 0 || stream >= ADB_STREAMS || a->s[stream].st == S_FREE)
        return;
    s = &a->s[stream];
    if (s->st == S_OPEN)
        (void)send_msg(a, A_CLSE, s->local, s->remote, NULL, 0);
    s->st = S_FREE; /* one still opening is closed when the phone's OKAY finds nobody (adb_poll) */
}

enum adb_end adb_poll(struct adb *a, int timeout_ms)
{
    struct stream *s;
    int rc;
    if (a->dead)
        return ADB_GONE;
    rc = recv_msg(a, timeout_ms);
    if (rc < 0)
        return ADB_GONE;
    if (rc == 0)
        return ADB_OK;
    s = by_local(a, a->arg1);
    switch (a->cmd) {
    case A_OKAY:
        if (!s) {
            (void)send_msg(a, A_CLSE, a->arg1, a->arg0, NULL, 0);
        } else if (s->st == S_OPENING) {
            s->st = S_OPEN;
            s->remote = a->arg0;
            s->h(s->user, ADB_EV_OPEN, NULL, 0);
        } else {
            s->busy = 0;
        }
        break;
    case A_WRTE:
        if (!s || s->st != S_OPEN) {
            (void)send_msg(a, A_CLSE, a->arg1, a->arg0, NULL, 0);
            break;
        }
        /* The OKAY first: the phone fills its next message while this one is handled. */
        if (send_msg(a, A_OKAY, s->local, s->remote, NULL, 0) == 0)
            s->h(s->user, ADB_EV_DATA, a->payload, a->len);
        break;
    case A_CLSE:
        if (s) {
            adb_handler h = s->h;
            void *user = s->user;
            s->st = S_FREE;
            h(user, ADB_EV_CLOSED, NULL, 0);
        }
        break;
    case A_CNXN:
    case A_AUTH:
        LOGW(TAG, "the phone started the connection again");
        a->dead = 1;
        break;
    default:
        break;
    }
    return a->dead ? ADB_GONE : ADB_OK;
}

/* ---- pushing a file ---- */

struct sync {
    int open, closed;
    uint8_t in[256];
    size_t n;
};

static void on_sync(void *user, enum adb_event ev, const uint8_t *data, size_t len)
{
    struct sync *y = user;
    if (ev == ADB_EV_OPEN)
        y->open = 1;
    else if (ev == ADB_EV_CLOSED)
        y->closed = 1;
    else {
        if (len > sizeof(y->in) - y->n)
            len = sizeof(y->in) - y->n;
        memcpy(y->in + y->n, data, len);
        y->n += len;
    }
}

/* Polls until the stream is open and need answer bytes are there. */
static enum adb_end sync_wait(struct adb *a, struct sync *y, size_t need)
{
    long long end = now_ms() + ANSWER_MS;
    while (!y->open || y->n < need) {
        enum adb_end e;
        if (y->closed)
            return ADB_REFUSED;
        if (is_cancelled(a))
            return ADB_CANCELLED;
        if (now_ms() >= end)
            return ADB_NO_ANSWER;
        if ((e = adb_poll(a, 50)) != ADB_OK)
            return e;
    }
    return ADB_OK;
}

static enum adb_end sync_send(struct adb *a, struct sync *y, int st, const uint8_t *data, size_t len)
{
    long long end = now_ms() + ANSWER_MS;
    int rc;
    while ((rc = adb_write(a, st, data, len)) == 0) {
        enum adb_end e = adb_poll(a, 50);
        if (e != ADB_OK)
            return e;
        if (is_cancelled(a))
            return ADB_CANCELLED;
        if (now_ms() >= end)
            return ADB_NO_ANSWER;
    }
    return rc > 0 ? ADB_OK : y->closed ? ADB_REFUSED : ADB_GONE;
}

enum adb_end adb_push(struct adb *a, const char *local, const char *remote, uint32_t mtime)
{
    struct sync y;
    struct stat sb;
    uint8_t *buf = NULL;
    size_t cap = a->max_write < 32768 ? a->max_write : 32768, rl = strlen(remote);
    enum adb_end e = ADB_REFUSED;
    int fd, st = -1;
    ssize_t n;
    memset(&y, 0, sizeof(y));
    fd = open(local, O_RDONLY);
    if (fd < 0 || fstat(fd, &sb) != 0 || !(buf = malloc(cap)) || rl + 32 > cap) {
        LOGE(TAG, "[adb.push] %s cannot be read", local);
        goto out;
    }
    if ((st = adb_open(a, "sync:", on_sync, &y)) < 0) {
        e = ADB_GONE;
        goto out;
    }
    if ((e = sync_wait(a, &y, 0)) != ADB_OK)
        goto out;
    memcpy(buf, "STAT", 4);
    wr32(buf + 4, (uint32_t)rl);
    memcpy(buf + 8, remote, rl);
    if ((e = sync_send(a, &y, st, buf, 8 + rl)) != ADB_OK || (e = sync_wait(a, &y, 16)) != ADB_OK)
        goto out;
    if (memcmp(y.in, "STAT", 4) == 0 && rd32(y.in + 8) == (uint32_t)sb.st_size && rd32(y.in + 12) == mtime) {
        LOGI(TAG, "%s is on the phone already", remote);
        goto quit;
    }
    y.n = 0;
    n = snprintf((char *)buf + 8, cap - 8, "%s,33188", remote); /* 0100644 */
    memcpy(buf, "SEND", 4);
    wr32(buf + 4, (uint32_t)n);
    if ((e = sync_send(a, &y, st, buf, 8 + (size_t)n)) != ADB_OK)
        goto out;
    while ((n = read(fd, buf + 8, cap - 8)) > 0) {
        memcpy(buf, "DATA", 4);
        wr32(buf + 4, (uint32_t)n);
        if ((e = sync_send(a, &y, st, buf, 8 + (size_t)n)) != ADB_OK)
            goto out;
        if (y.n)
            break; /* a FAIL before the end */
    }
    if (n < 0) {
        e = ADB_REFUSED;
        goto out;
    }
    memcpy(buf, "DONE", 4);
    wr32(buf + 4, mtime);
    if ((e = sync_send(a, &y, st, buf, 8)) != ADB_OK || (e = sync_wait(a, &y, 8)) != ADB_OK)
        goto out;
    if (memcmp(y.in, "OKAY", 4) != 0) {
        LOGE(TAG, "[adb.push] refused: %.*s", (int)(y.n > 8 ? y.n - 8 : 0), (char *)y.in + 8);
        e = ADB_REFUSED;
        goto out;
    }
    LOGI(TAG, "%s: %lu bytes sent", remote, (unsigned long)sb.st_size);
quit:
    memcpy(buf, "QUIT\0\0\0\0", 8);
    (void)sync_send(a, &y, st, buf, 8);
out:
    adb_close(a, st);
    free(buf);
    if (fd >= 0)
        close(fd);
    return e;
}
