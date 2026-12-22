/* An io-usb with one phone whose ADB interface is fake_adbd.py's TCP port (MIRROR_TCP), so that the CIC's own
 * usb_adb_qnx.c runs on a Mac against a real phone. The transfers' rules are checked: one URB at a time a pipe, no
 * transfer larger than asked, everything closed at the end. */
#include <arpa/inet.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "fake_usbdi.h"

struct usbd_urb { uint8_t *buf; uint32_t dir, len, st, got; };
struct usbd_pipe { int in; pthread_t t; int started; pthread_mutex_t m; int busy, abort; struct usbd_urb *u; usbd_cb cb; void *h; };
struct usbd_connection { usbd_funcs_t *f; usbd_device_instance_t d; };
static struct usbd_connection g_c; static int g_fd = -1, g_live; static uint8_t *g_f; static uint32_t g_len, g_at;
#define DIE(...) do { fprintf(stderr, "FAKE USB: " __VA_ARGS__); fputc('\n', stderr); abort(); } while (0)
int fake_usb_live(void) { return g_live; } /* what is still open */

int usbd_connect(usbd_connect_parm_t *p, struct usbd_connection **c)
{
    struct sockaddr_in a = {.sin_family = AF_INET}; int on = 1;
    usbd_device_instance_t other = {1, 1, 0, {0x05ac, 0x12a8, 0xff, 0xfe, 2}, 1, 0, 0}, mtp = {1, 2, 0, {0x2717, 0xff48, 0xff, 0xff, 0}, 1, 0, 0};
    g_c.f = p->funcs; g_c.d = mtp; g_c.d.iface = 1; g_c.d.ident.subclass = 0x42; g_c.d.ident.protocol = 1;
    a.sin_port = htons(atoi(getenv("MIRROR_TCP"))); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    g_fd = socket(AF_INET, SOCK_STREAM, 0); setsockopt(g_fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    *c = &g_c; g_live++;
    p->funcs->insertion(&g_c, &other); p->funcs->insertion(&g_c, &mtp);
    if (connect(g_fd, (void *)&a, sizeof(a)) == 0) p->funcs->insertion(&g_c, &g_c.d);
    return EOK;
}
int usbd_disconnect(struct usbd_connection *c) { close(g_fd); g_fd = -1; free(g_f); g_f = NULL; g_len = g_at = 0; g_live--; return 0; }
int usbd_attach(struct usbd_connection *c, usbd_device_instance_t *i, size_t n, struct usbd_device **d)
{ if (i->iface != 1 || i->ident.subclass != 0x42) DIE("wrong interface"); *d = (void *)&g_c; g_live++; return EOK; }
int usbd_detach(struct usbd_device *d) { g_live--; return 0; }
usbd_interface_descriptor_t *usbd_interface_descriptor(struct usbd_device *d, _uint8 c, _uint8 i, _uint8 a, struct usbd_desc_node **n)
{ static usbd_interface_descriptor_t x = {1}; return &x; }
usbd_descriptors_t *usbd_parse_descriptors(struct usbd_device *d, struct usbd_desc_node *n, _uint8 t, int i, struct usbd_desc_node **o)
{ static usbd_descriptors_t e[2]; e[0].endpoint = (usbd_endpoint_descriptor_t){0x01, 2, 512}; e[1].endpoint = (usbd_endpoint_descriptor_t){0x82, 2, 512}; return i < 2 ? &e[i] : NULL; }
int usbd_open_pipe(struct usbd_device *d, usbd_descriptors_t *e, struct usbd_pipe **p)
{ *p = calloc(1, sizeof(**p)); (*p)->in = e->endpoint.bEndpointAddress >> 7; pthread_mutex_init(&(*p)->m, NULL); g_live++; return EOK; }
int usbd_close_pipe(struct usbd_pipe *p) { if (p->busy) DIE("pipe closed with a transfer in it"); if (p->started) pthread_join(p->t, NULL); free(p); g_live--; return 0; }
int usbd_abort_pipe(struct usbd_pipe *p) { p->abort = 1; return 0; }
struct usbd_urb *usbd_alloc_urb(struct usbd_urb *u) { g_live++; return calloc(1, sizeof(*u)); }
struct usbd_urb *usbd_free_urb(struct usbd_urb *u) { free(u); g_live--; return NULL; }
void *usbd_alloc(size_t n) { g_live++; return malloc(n); }
void usbd_free(void *p) { free(p); g_live--; }
int usbd_setup_bulk(struct usbd_urb *u, _uint32 dir, void *b, _uint32 n) { u->dir = dir; u->buf = b; u->len = n; return 0; }
static int rd(void *p, size_t n) { return recv(g_fd, p, n, MSG_WAITALL) == (ssize_t)n ? 0 : -1; }
static void *xfer(void *a)
{
    struct usbd_pipe *p = a; struct usbd_urb *u = p->u; uint32_t n; int gone = 0;
    u->st = 0; u->got = 0;
    if (!p->in) {
        if (send(g_fd, &u->len, 4, 0) != 4 || (u->len && send(g_fd, u->buf, u->len, 0) != (ssize_t)u->len)) gone = 1;
        else { u->got = u->len; u->st = USBD_STATUS_CMP; }
    } else {
        while (!p->abort && g_at == g_len) {
            struct pollfd f = {g_fd, POLLIN, 0};
            if (poll(&f, 1, 5) <= 0) continue;
            if (rd(&n, 4)) { gone = 1; break; }
            g_f = realloc(g_f, n); g_len = n; g_at = 0;
            if (rd(g_f, n)) { gone = 1; break; }
        }
        if (!p->abort && !gone) { n = g_len - g_at < u->len ? g_len - g_at : u->len; memcpy(u->buf, g_f + g_at, n); g_at += n; u->got = n; u->st = USBD_STATUS_CMP; }
    }
    if (gone) g_c.f->removal(&g_c, &g_c.d);
    p->busy = 0; p->cb(u, p, p->h); return NULL;
}
int usbd_io(struct usbd_urb *u, struct usbd_pipe *p, usbd_cb cb, void *h, _uint32 t)
{
    if (p->busy) DIE("a second transfer on a pipe");
    if (p->in != ((u->dir & URB_DIR_IN) != 0)) DIE("wrong direction");
    if (p->started) pthread_join(p->t, NULL);
    p->busy = 1; p->u = u; p->cb = cb; p->h = h; p->started = 1; p->abort = 0;
    return pthread_create(&p->t, NULL, xfer, p) ? 1 : EOK;
}
int usbd_urb_status(struct usbd_urb *u, _uint32 *st, _uint32 *got) { *st = u->st; *got = u->got; return 0; }
