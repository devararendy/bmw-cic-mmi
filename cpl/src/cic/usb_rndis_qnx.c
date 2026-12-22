/*
 * RNDIS (Android USB tethering) over QNX 6.3.2's io-usb. The pipe handling
 * follows usb_rtl8821cu_qnx.c: asynchronous URBs with our own timed wait
 * (CLOCK_MONOTONIC) and an abort, never a wait without an end.
 */
#include "usb_rndis_qnx.h"

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cp_log.h"

#define TAG "usb-rndis"

#ifdef __QNX__

#ifdef CP_USBDI_H /* the host test's fake io-usb */
#include CP_USBDI_H
#else
#include <sys/usbdi.h>
#endif

#define MAX_INST 32
#define CTL_TIMEOUT_MS 1000
#define CMD_POLL_MS 10       /* between two asks for a response that is not ready */
#define OUT_TIMEOUT_MS 500
#define ABORT_WAIT_MS 1000
#define OUT_SIZE 2048        /* one frame with its RNDIS header */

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

static struct usbd_connection *g_conn;     /* the camera thread's: one session at a time */
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER; /* the fields below: io-usb's callbacks */
static usbd_device_instance_t g_inst[MAX_INST];
static int g_ninst;
static usbd_device_instance_t g_open_dev;
static int g_has_open;
static volatile int g_gone;                /* the open phone was unplugged (or left tethering) */

static int same_dev(const usbd_device_instance_t *a, const usbd_device_instance_t *b)
{
    return a->path == b->path && a->devno == b->devno;
}

/* The control interface of an RNDIS function: Android's (Wireless Controller, RNDIS), and the two older ways. */
static int is_rndis_control(const usbd_device_instance_t *in)
{
    unsigned c = in->ident.dclass, s = in->ident.subclass, p = in->ident.protocol;
    return (c == 0xe0u && s == 0x01u && p == 0x03u) || (c == 0xefu && s == 0x04u && p == 0x01u) ||
           (c == 0x02u && s == 0x02u && p == 0xffu);
}

static void on_insert(struct usbd_connection *c, usbd_device_instance_t *in)
{
    (void)c;
    if (!is_rndis_control(in) && in->ident.dclass != 0x0au)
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
        LOGE(TAG, "[usb.rndis.connect] io-usb not reached: %d", rc);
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

/* The first phone with both halves of an RNDIS function: its control interface, and the first data interface after
 * it. */
static int find_pair(usbd_device_instance_t *ctl, usbd_device_instance_t *data)
{
    int i, j, found = 0;
    pthread_mutex_lock(&g_mx);
    for (i = 0; i < g_ninst && !found; i++) {
        if (!is_rndis_control(&g_inst[i]))
            continue;
        for (j = 0; j < g_ninst; j++) {
            const usbd_device_instance_t *d = &g_inst[j];
            if (d->ident.dclass != 0x0au || !same_dev(d, &g_inst[i]) || d->config != g_inst[i].config ||
                d->iface <= g_inst[i].iface || (found && d->iface >= data->iface))
                continue;
            *data = *d;
            found = 1;
        }
        if (found)
            *ctl = g_inst[i];
    }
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

struct rndis_qnx {
    struct usbd_device *ctl_dev, *data_dev;
    struct usbd_pipe *ctl;
    uint16_t ctl_iface;
    struct pipe *in, *out;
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

/* ---- struct rndis_usb and ipcam_dev ---- */

static int control(struct rndis_qnx *q, uint8_t rtype, uint8_t req, uint8_t *data, size_t len)
{
    struct usbd_urb *urb;
    uint8_t *buf;
    _uint32 st = 0, got = 0;
    int in = (rtype & 0x80u) != 0, rc = -1;
    if (g_gone)
        return -1;
    urb = usbd_alloc_urb(NULL);
    buf = usbd_alloc(len);
    if (urb && buf) {
        if (!in)
            memcpy(buf, data, len);
        usbd_setup_vendor(urb, in ? URB_DIR_IN | URB_SHORT_XFER_OK : URB_DIR_OUT, req, rtype & 0x7fu, 0,
                          q->ctl_iface, buf, (_uint32)len);
        if (usbd_io(urb, q->ctl, NULL, NULL, CTL_TIMEOUT_MS) == EOK) {
            usbd_urb_status(urb, &st, &got);
            if ((st & USBD_URB_STATUS_MASK) == USBD_STATUS_CMP) {
                if (got > len)
                    got = (_uint32)len;
                if (in)
                    memcpy(data, buf, got);
                rc = (int)got;
            }
        }
    }
    if (buf)
        usbd_free(buf);
    if (urb)
        usbd_free_urb(urb);
    return rc;
}

static int q_cmd_out(void *ctx, const uint8_t *msg, size_t len)
{
    return control(ctx, 0x21u, 0x00u, (uint8_t *)msg, len) < 0 ? -1 : 0;
}

/* A phone whose answer is not ready yet stalls the request or gives nothing: asked again by rndis.c, a little
 * later. */
static int q_cmd_in(void *ctx, uint8_t *buf, size_t cap)
{
    int n = control(ctx, 0xa1u, 0x01u, buf, cap);
    if (n > 0)
        return n;
    if (g_gone)
        return -1;
    sleep_ms(CMD_POLL_MS);
    return 0;
}

static int q_bulk_out(void *ctx, const uint8_t *data, size_t len)
{
    struct pipe *p = ((struct rndis_qnx *)ctx)->out;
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
        if (pass && len % p->mps != 0)
            break; /* a short packet ended it: no zero-length one */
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

/* A transfer that has not come stays queued for the next call. */
static int q_bulk_in(void *ctx, uint8_t *buf, size_t cap, int timeout_ms)
{
    struct pipe *p = ((struct rndis_qnx *)ctx)->in;
    int n;
    if (g_gone)
        return -1;
    if (!p->pending && pipe_submit(p, URB_DIR_IN | URB_SHORT_XFER_OK, p->size) != 0)
        return -1;
    if (!pipe_wait(p, timeout_ms > 0 ? timeout_ms : 1))
        return 0;
    n = pipe_result(p);
    if (n < 0 || (size_t)n > cap)
        return -1;
    memcpy(buf, p->buf, (size_t)n);
    return n;
}

static void q_close(void *ctx)
{
    struct rndis_qnx *q = ctx;
    if (!q)
        return;
    pthread_mutex_lock(&g_mx);
    g_has_open = 0;
    pthread_mutex_unlock(&g_mx);
    pipe_close(q->in);
    pipe_close(q->out);
    if (q->ctl)
        usbd_close_pipe(q->ctl);
    if (q->data_dev)
        usbd_detach(q->data_dev);
    if (q->ctl_dev)
        usbd_detach(q->ctl_dev);
    free(q);
    conn_close();
    LOGI(TAG, "closed");
}

static struct rndis_qnx *attach(usbd_device_instance_t *ci, usbd_device_instance_t *di)
{
    struct rndis_qnx *q = calloc(1, sizeof(*q));
    struct usbd_desc_node *dnode = NULL, *inode = NULL, *enode = NULL;
    usbd_device_descriptor_t *dd;
    usbd_descriptors_t *ed;
    int rc, i;
    if (!q)
        return NULL;
    q->ctl_iface = (uint16_t)ci->iface;
    if ((rc = usbd_attach(g_conn, ci, 0, &q->ctl_dev)) != EOK || !q->ctl_dev) {
        q->ctl_dev = NULL;
        LOGE(TAG, "[usb.rndis.attach] control interface %u: %d (taken by another driver?)", (unsigned)ci->iface, rc);
        goto fail;
    }
    if ((rc = usbd_attach(g_conn, di, 0, &q->data_dev)) != EOK || !q->data_dev) {
        q->data_dev = NULL;
        LOGE(TAG, "[usb.rndis.attach] data interface %u: %d (taken by another driver?)", (unsigned)di->iface, rc);
        goto fail;
    }
    dd = usbd_device_descriptor(q->ctl_dev, &dnode);
    if (!dd || (rc = usbd_open_pipe(q->ctl_dev, (usbd_descriptors_t *)dd, &q->ctl)) != EOK) {
        q->ctl = NULL;
        LOGE(TAG, "control pipe did not open");
        goto fail;
    }
    if (!usbd_interface_descriptor(q->data_dev, (_uint8)di->config, (_uint8)di->iface, 0, &inode)) {
        LOGE(TAG, "no descriptor for data interface %u", (unsigned)di->iface);
        goto fail;
    }
    for (i = 0; (ed = usbd_parse_descriptors(q->data_dev, inode, USB_DESC_ENDPOINT, i, &enode)); i++) {
        if ((ed->endpoint.bmAttributes & 3) != USB_ATTRIB_BULK)
            continue;
        if (ed->endpoint.bEndpointAddress & USB_ENDPOINT_IN) {
            if (!q->in)
                q->in = pipe_open(q->data_dev, ed, IPCAM_BULK_IN);
        } else if (!q->out) {
            q->out = pipe_open(q->data_dev, ed, OUT_SIZE);
        }
    }
    if (!q->in || !q->out) {
        LOGE(TAG, "bulk endpoints: IN %s, OUT %s", q->in ? "ok" : "-", q->out ? "ok" : "-");
        goto fail;
    }
    LOGI(TAG, "tethering phone %04x:%04x: control interface %u, data interface %u", (unsigned)ci->ident.vendor,
         (unsigned)ci->ident.device, (unsigned)ci->iface, (unsigned)di->iface);
    return q;
fail:
    q_close(q); /* the connection too */
    return NULL;
}

int cp_rndis_qnx_open(struct ipcam_dev *dev, int64_t deadline_ms, int (*cancelled)(void))
{
    usbd_device_instance_t ci, di;
    struct rndis_qnx *q;
    memset(&ci, 0, sizeof(ci));
    memset(&di, 0, sizeof(di));
    if (conn_open() != 0)
        return IPCAM_END_USB;
    while (!find_pair(&ci, &di)) {
        if ((cancelled && cancelled()) || now_ms() >= deadline_ms) {
            conn_close();
            return IPCAM_END_NO_PHONE;
        }
        sleep_ms(100);
    }
    pthread_mutex_lock(&g_mx);
    g_open_dev = ci;
    g_has_open = 1;
    g_gone = 0;
    pthread_mutex_unlock(&g_mx);
    q = attach(&ci, &di);
    if (!q)
        return IPCAM_END_USB;
    dev->ctx = q;
    dev->usb.ctx = q;
    dev->usb.cmd_out = q_cmd_out;
    dev->usb.cmd_in = q_cmd_in;
    dev->usb.bulk_out = q_bulk_out;
    dev->bulk_in = q_bulk_in;
    dev->close = q_close;
    return 0;
}

#else /* !__QNX__ */

int cp_rndis_qnx_open(struct ipcam_dev *dev, int64_t deadline_ms, int (*cancelled)(void))
{
    (void)dev;
    (void)deadline_ms;
    (void)cancelled;
    LOGE(TAG, "QNX io-usb is not available on this host");
    return IPCAM_END_USB;
}

#endif
