/*
 * An Android phone's ADB interface over QNX 6.3.2's io-usb. The pipe handling
 * follows usb_rtl8821cu_qnx.c: asynchronous URBs with our own timed wait
 * (CLOCK_MONOTONIC) and an abort, never a wait without an end.
 */
#include "usb_adb_qnx.h"

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cp_log.h"

#define TAG "usb-adb"

#ifdef __QNX__

#ifdef CP_USBDI_H /* the host test's fake io-usb */
#include CP_USBDI_H
#else
#include <sys/usbdi.h>
#endif

#define MAX_INST 32
#define OUT_TIMEOUT_MS 2000
#define ABORT_WAIT_MS 1000

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void sleep_ms(int ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

/* ---- io-usb connection and the interfaces it reported ---- */

static struct usbd_connection *g_conn;     /* the session thread's: one session at a time */
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER; /* the fields below: io-usb's callbacks */
static usbd_device_instance_t g_inst[MAX_INST];
static int g_ninst;
static usbd_device_instance_t g_open_dev;
static int g_has_open;
static volatile int g_gone;                /* the open phone was unplugged (or USB debugging turned off) */

static int same_dev(const usbd_device_instance_t *a, const usbd_device_instance_t *b)
{
    return a->path == b->path && a->devno == b->devno;
}

static int is_adb(const usbd_device_instance_t *in)
{
    return in->ident.dclass == 0xffu && in->ident.subclass == 0x42u && in->ident.protocol == 0x01u;
}

static void on_insert(struct usbd_connection *c, usbd_device_instance_t *in)
{
    (void)c;
    if (!is_adb(in))
        return;
    pthread_mutex_lock(&g_mx);
    if (g_ninst < MAX_INST)
        g_inst[g_ninst++] = *in;
    pthread_mutex_unlock(&g_mx);
    LOGI(TAG, "insert %04x:%04x path=%u devno=%u cfg=%u if=%u class=%02x/%02x/%02x",
         (unsigned)in->ident.vendor, (unsigned)in->ident.device, (unsigned)in->path, (unsigned)in->devno,
         (unsigned)in->config, (unsigned)in->iface, (unsigned)in->ident.dclass, (unsigned)in->ident.subclass,
         (unsigned)in->ident.protocol);
}

static void on_remove(struct usbd_connection *c, usbd_device_instance_t *in)
{
    int i;
    (void)c;
    pthread_mutex_lock(&g_mx);
    for (i = 0; i < g_ninst; i++)
        if (same_dev(&g_inst[i], in)) {
            g_inst[i] = g_inst[--g_ninst];
            i--;
        }
    if (g_has_open && same_dev(&g_open_dev, in))
        g_gone = 1;
    pthread_mutex_unlock(&g_mx);
}

static int conn_open(void)
{
    static usbd_funcs_t funcs = {_USBDI_NFUNCS, on_insert, on_remove, NULL};
    static usbd_device_ident_t wild = {USBD_CONNECT_WILDCARD, USBD_CONNECT_WILDCARD, USBD_CONNECT_WILDCARD,
                                       USBD_CONNECT_WILDCARD, USBD_CONNECT_WILDCARD};
    usbd_connect_parm_t cp;
    int rc;
    pthread_mutex_lock(&g_mx);
    g_ninst = 0;
    g_has_open = 0;
    g_gone = 0;
    pthread_mutex_unlock(&g_mx);
    memset(&cp, 0, sizeof(cp));
    cp.vusb = USB_VERSION;
    cp.vusbd = USBD_VERSION;
    cp.ident = &wild;
    cp.funcs = &funcs;
    cp.connect_wait = 5;
    rc = usbd_connect(&cp, &g_conn);
    if (rc != EOK) {
        g_conn = NULL;
        LOGE(TAG, "[usb.adb.connect] io-usb not reached: %d", rc);
        return -1;
    }
    return 0;
}

static void conn_close(void)
{
    if (g_conn)
        usbd_disconnect(g_conn);
    g_conn = NULL;
}

static int find_phone(usbd_device_instance_t *out)
{
    int found;
    pthread_mutex_lock(&g_mx);
    found = g_ninst > 0;
    if (found)
        *out = g_inst[0];
    pthread_mutex_unlock(&g_mx);
    return found;
}

/* ---- pipes ---- */

struct pipe {
    struct usbd_pipe *pipe;
    struct usbd_urb *urb;
    uint8_t *buf;
    size_t size;
    size_t mps;
    pthread_mutex_t m;
    pthread_cond_t c;
    int done;
    int pending;
};

struct adb_qnx {
    struct usbd_device *dev;
    struct pipe *in, *out;
    size_t in_want;           /* of the queued IN transfer */
};

static void pipe_cb(struct usbd_urb *urb, struct usbd_pipe *pipe, void *handle)
{
    struct pipe *p = handle;
    (void)urb;
    (void)pipe;
    pthread_mutex_lock(&p->m);
    p->done = 1;
    pthread_cond_broadcast(&p->c);
    pthread_mutex_unlock(&p->m);
}

static int pipe_wait(struct pipe *p, int ms)
{
    struct timespec ts;
    int done;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    ts.tv_sec += ms / 1000;
    ts.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec++;
        ts.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&p->m);
    while (!p->done && pthread_cond_timedwait(&p->c, &p->m, &ts) == 0)
        ;
    done = p->done;
    pthread_mutex_unlock(&p->m);
    return done;
}

static struct pipe *pipe_open(struct usbd_device *dev, usbd_descriptors_t *epd, size_t size)
{
    struct pipe *p = calloc(1, sizeof(*p));
    pthread_condattr_t ca;
    if (!p)
        return NULL;
    if (usbd_open_pipe(dev, epd, &p->pipe) != EOK || !(p->urb = usbd_alloc_urb(NULL)) ||
        !(p->buf = usbd_alloc(size))) {
        if (p->urb)
            usbd_free_urb(p->urb);
        if (p->pipe)
            usbd_close_pipe(p->pipe);
        free(p);
        return NULL;
    }
    p->size = size;
    p->mps = epd->endpoint.wMaxPacketSize ? epd->endpoint.wMaxPacketSize : 512;
    pthread_mutex_init(&p->m, NULL);
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&p->c, &ca);
    pthread_condattr_destroy(&ca);
    return p;
}

static void pipe_close(struct pipe *p)
{
    if (!p)
        return;
    if (p->pending) {
        usbd_abort_pipe(p->pipe);
        if (!pipe_wait(p, ABORT_WAIT_MS)) {
            LOGW(TAG, "pipe abort timed out: leaving it allocated"); /* its callback may still come */
            return;
        }
    }
    usbd_close_pipe(p->pipe);
    usbd_free_urb(p->urb);
    usbd_free(p->buf);
    pthread_cond_destroy(&p->c);
    pthread_mutex_destroy(&p->m);
    free(p);
}

static int pipe_submit(struct pipe *p, uint32_t dir, size_t n)
{
    pthread_mutex_lock(&p->m);
    p->done = 0;
    pthread_mutex_unlock(&p->m);
    usbd_setup_bulk(p->urb, dir, p->buf, (_uint32)n);
    if (usbd_io(p->urb, p->pipe, pipe_cb, p, USBD_TIME_INFINITY) != EOK)
        return -1;
    p->pending = 1;
    return 0;
}

/* The finished transfer's bytes, or -1. */
static int pipe_result(struct pipe *p)
{
    _uint32 st = 0, got = 0;
    p->pending = 0;
    usbd_urb_status(p->urb, &st, &got);
    if ((st & USBD_URB_STATUS_MASK) != USBD_STATUS_CMP)
        return -1;
    return (int)(got < p->size ? got : p->size);
}

/* ---- struct adb_usb ---- */

static int q_out(void *ctx, const uint8_t *data, size_t len, int zlp)
{
    struct pipe *p = ((struct adb_qnx *)ctx)->out;
    int pass;
    if (g_gone || len == 0 || len > p->size)
        return -1;
    if (p->pending) { /* aborted earlier and not ended then */
        if (!pipe_wait(p, 0))
            return -1;
        (void)pipe_result(p);
    }
    memcpy(p->buf, data, len);
    for (pass = 0; pass < 2; pass++) {
        size_t n = pass ? 0 : len;
        if (pass && (!zlp || len % p->mps != 0))
            break;
        if (pipe_submit(p, URB_DIR_OUT, n) != 0)
            return -1;
        if (!pipe_wait(p, OUT_TIMEOUT_MS)) {
            LOGW(TAG, "bulk OUT: %u bytes not taken in %d ms, aborted", (unsigned)n, OUT_TIMEOUT_MS);
            usbd_abort_pipe(p->pipe);
            if (pipe_wait(p, ABORT_WAIT_MS))
                p->pending = 0;
            return -1;
        }
        if (pipe_result(p) != (int)n)
            return -1;
    }
    return 0;
}

/* A transfer that has not come stays queued for the next call. Exactly want is asked for: the phone sends a message's
 * header and its payload as separate transfers, and what is a multiple of a packet need not end with a short one. */
static int q_in(void *ctx, uint8_t *buf, size_t want, int timeout_ms)
{
    struct adb_qnx *q = ctx;
    struct pipe *p = q->in;
    int n;
    if (g_gone || want > p->size)
        return -1;
    if (!p->pending) {
        if (pipe_submit(p, URB_DIR_IN | URB_SHORT_XFER_OK, want) != 0)
            return -1;
        q->in_want = want;
    } else if (q->in_want != want) {
        return -1;
    }
    if (!pipe_wait(p, timeout_ms > 0 ? timeout_ms : 1))
        return 0;
    n = pipe_result(p);
    if (n < 0 || (size_t)n > want)
        return -1;
    memcpy(buf, p->buf, (size_t)n);
    return n;
}

static void q_close(void *ctx)
{
    struct adb_qnx *q = ctx;
    if (!q)
        return;
    pthread_mutex_lock(&g_mx);
    g_has_open = 0;
    pthread_mutex_unlock(&g_mx);
    pipe_close(q->in);
    pipe_close(q->out);
    if (q->dev)
        usbd_detach(q->dev);
    free(q);
    conn_close();
    LOGI(TAG, "closed");
}

static struct adb_qnx *attach(usbd_device_instance_t *in)
{
    struct adb_qnx *q = calloc(1, sizeof(*q));
    struct usbd_desc_node *inode = NULL, *enode = NULL;
    usbd_descriptors_t *ed;
    int rc, i;
    if (!q) {
        conn_close();
        return NULL;
    }
    if ((rc = usbd_attach(g_conn, in, 0, &q->dev)) != EOK || !q->dev) {
        q->dev = NULL;
        LOGE(TAG, "[usb.adb.attach] interface %u: %d (taken by another driver?)", (unsigned)in->iface, rc);
        goto fail;
    }
    if (!usbd_interface_descriptor(q->dev, (_uint8)in->config, (_uint8)in->iface, 0, &inode)) {
        LOGE(TAG, "no descriptor for interface %u", (unsigned)in->iface);
        goto fail;
    }
    for (i = 0; (ed = usbd_parse_descriptors(q->dev, inode, USB_DESC_ENDPOINT, i, &enode)); i++) {
        if ((ed->endpoint.bmAttributes & 3) != USB_ATTRIB_BULK)
            continue;
        if (ed->endpoint.bEndpointAddress & USB_ENDPOINT_IN) {
            if (!q->in)
                q->in = pipe_open(q->dev, ed, ADB_USB_CHUNK);
        } else if (!q->out) {
            q->out = pipe_open(q->dev, ed, ADB_USB_CHUNK);
        }
    }
    if (!q->in || !q->out) {
        LOGE(TAG, "bulk endpoints: IN %s, OUT %s", q->in ? "ok" : "-", q->out ? "ok" : "-");
        goto fail;
    }
    LOGI(TAG, "phone %04x:%04x: ADB interface %u", (unsigned)in->ident.vendor, (unsigned)in->ident.device,
         (unsigned)in->iface);
    return q;
fail:
    q_close(q); /* the connection too */
    return NULL;
}

int cp_adb_qnx_open(struct adb_usb *usb, int64_t deadline_ms, int (*cancelled)(void))
{
    usbd_device_instance_t in;
    struct adb_qnx *q;
    memset(&in, 0, sizeof(in));
    if (conn_open() != 0)
        return -1;
    while (!find_phone(&in)) {
        if ((cancelled && cancelled()) || now_ms() >= deadline_ms) {
            conn_close();
            return 1;
        }
        sleep_ms(100);
    }
    pthread_mutex_lock(&g_mx);
    g_open_dev = in;
    g_has_open = 1;
    g_gone = 0;
    pthread_mutex_unlock(&g_mx);
    q = attach(&in);
    if (!q)
        return -1;
    usb->ctx = q;
    usb->out = q_out;
    usb->in = q_in;
    usb->close = q_close;
    return 0;
}

#else /* !__QNX__ */

int cp_adb_qnx_open(struct adb_usb *usb, int64_t deadline_ms, int (*cancelled)(void))
{
    (void)usb;
    (void)deadline_ms;
    (void)cancelled;
    LOGE(TAG, "QNX io-usb is not available on this host");
    return -1;
}

#endif
