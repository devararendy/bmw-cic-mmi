/*
 * Host bench for the IP camera path: the code that goes to the CIC
 * (src/net/rndis.c, src/rtsp/rtsp_client.c, cpl's dsp_h264.c) driven from a
 * Mac or Linux PC.
 *
 *   ipc_bench usb  [url] [secs] [out.h264]   phone by USB tethering (RNDIS) + lwIP, as on the CIC
 *   ipc_bench sock  url  [secs] [out.h264]   the same RTSP client over the OS's own TCP (Wi-Fi), to compare
 *
 * url may use {gw}: the DHCP gateway, i.e. the phone (default rtsp://{gw}:8554/live).
 * Every second it prints the stream's rate; at the end, whether the stream fits the CIC's DSP.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <libusb.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <sys/time.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "lwip/dhcp.h"
#include "lwip/etharp.h"
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#include "lwip/timeouts.h"
#include "netif/ethernet.h"

#include "../../cpl/src/cic/dsp_h264.h"
#include "../src/net/rndis.h"
#include "../src/rtsp/rtsp_client.h"

/* the CIC DSP's limits (cpl/src/cic/video_dsp.c) */
#define DSP_MAX_WIDTH 1280u
#define DSP_MAX_MBS 2400u

static volatile int g_stop;
static void on_sig(int s) { (void)s; g_stop = 1; }

u32_t sys_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (u32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

static double now_s(void) { return sys_now() / 1000.0; }

/* ---------------- stream sink: file, rate, DSP check ---------------- */

static FILE *g_out;
static struct rtsp_client g_rtsp;
static struct dsp_sps g_sps;
static int g_sps_ok, g_cabac = -1;
static unsigned long g_bytes_sec, g_aus_sec, g_first_au;
static double g_t_start, g_t_first_au;
static unsigned long g_max_au;

static void s_log(void *arg, const char *line) { (void)arg; printf("[rtsp] %s\n", line); }

static void s_params(void *arg, const uint8_t *sps, size_t sl, const uint8_t *pps, size_t pl)
{
    static const uint8_t sc[4] = {0, 0, 0, 1};
    (void)arg;
    g_sps_ok = dsp_sps_parse(sps, sl, &g_sps) == 0;
    g_cabac = dsp_pps_cabac(pps, pl);
    if (g_sps_ok)
        printf("[h264] SPS: profile %u level %u.%u, %ux%u (%u MB), refs %u, %s\n", g_sps.profile_idc,
               g_sps.level_idc / 10, g_sps.level_idc % 10, g_sps.width, g_sps.height, g_sps.width_mbs * g_sps.height_mbs,
               g_sps.max_num_ref_frames, g_cabac < 0 ? "entropy ?" : g_cabac ? "CABAC" : "CAVLC");
    if (g_out) {
        fwrite(sc, 1, 4, g_out);
        fwrite(sps, 1, sl, g_out);
        fwrite(sc, 1, 4, g_out);
        fwrite(pps, 1, pl, g_out);
    }
}

static void s_au(void *arg, const uint8_t *au, size_t len, int idr, uint32_t ts)
{
    if (getenv("IPC_TIMES")) { /* arrival time of every access unit, for latency measurements */
        struct timeval tv;
        gettimeofday(&tv, NULL);
        fprintf(stderr, "au %ld.%06d\n", (long)tv.tv_sec, (int)tv.tv_usec);
    }
    (void)arg;
    (void)ts;
    if (!g_first_au++) {
        g_t_first_au = now_s();
        printf("[h264] first picture (%s) %.0f ms after the connection\n", idr ? "IDR" : "P",
               (g_t_first_au - g_t_start) * 1000);
    }
    if (len > g_max_au)
        g_max_au = len;
    g_bytes_sec += len;
    g_aus_sec++;
    if (g_out)
        fwrite(au, 1, len, g_out);
}

static void report_second(void)
{
    static double last;
    double t = now_s();
    if (!last)
        last = t;
    if (t - last < 1.0)
        return;
    printf("[stat] %4.1f fps  %6.0f kbit/s  | aus %lu  idr %lu  lost pkts %lu  dropped aus %lu\n", g_aus_sec / (t - last),
           g_bytes_sec * 8 / 1000.0 / (t - last), g_rtsp.st.aus, g_rtsp.st.idrs, g_rtsp.st.lost_pkts,
           g_rtsp.st.dropped_aus);
    g_aus_sec = g_bytes_sec = 0;
    last = t;
}

static int verdict(void)
{
    int ok = 1;
    printf("\n== CIC DSP check ==\n");
    if (!g_sps_ok) {
        printf("no SPS seen\n");
        return 0;
    }
    unsigned mbs = g_sps.width_mbs * g_sps.height_mbs;
#define CHECK(cond, ...) do { printf("%s ", (cond) ? "  ok " : " FAIL"); printf(__VA_ARGS__); printf("\n"); if (!(cond)) ok = 0; } while (0)
    CHECK(g_sps.width_mbs * 16 <= DSP_MAX_WIDTH, "coded width %u <= %u", g_sps.width_mbs * 16, DSP_MAX_WIDTH);
    CHECK(mbs <= DSP_MAX_MBS, "%u macroblocks <= %u", mbs, DSP_MAX_MBS);
    CHECK(g_sps.profile_idc == 77 || g_sps.profile_idc == 100, "profile %u is Main (77) or High (100)", g_sps.profile_idc);
    CHECK(g_cabac == 1, "CABAC (the DSP's decoder has no CAVLC)");
    CHECK(g_sps.chroma_format_idc == 1 && g_sps.bit_depth_luma == 8 && g_sps.frame_mbs_only,
          "8-bit 4:2:0 progressive");
    CHECK(g_max_au <= 0x40000, "largest access unit %lu bytes <= 256 KiB (vdd's NAL ceiling)", g_max_au);
    printf("%s\n", ok ? "the stream fits the CIC" : "the stream needs other camera settings for the CIC");
    return ok;
}

/* ---------------- sock mode: the OS's TCP ---------------- */

static int g_fd = -1;
static int sock_send(void *arg, const char *b, size_t n)
{
    (void)arg;
    return send(g_fd, b, n, 0) == (ssize_t)n ? 0 : -1;
}

static int run_sock(const char *url, int secs)
{
    char host[128], port[16];
    struct addrinfo hints, *ai;
    struct rtsp_cb cb = {NULL, sock_send, s_au, s_params, s_log};
    if (rtsp_host(url, host, sizeof host) != 0)
        return 1;
    snprintf(port, sizeof port, "%d", rtsp_port(url));
    memset(&hints, 0, sizeof hints);
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &ai) != 0) {
        fprintf(stderr, "cannot resolve %s\n", host);
        return 1;
    }
    g_fd = socket(ai->ai_family, SOCK_STREAM, 0);
    if (connect(g_fd, ai->ai_addr, ai->ai_addrlen) != 0) {
        perror("connect");
        return 1;
    }
    freeaddrinfo(ai);
    g_t_start = now_s();
    rtsp_init(&g_rtsp, url, &cb);
    rtsp_start(&g_rtsp, sys_now());
    double end = now_s() + secs;
    while (!g_stop && now_s() < end && g_rtsp.state != RTSP_FAILED) {
        struct pollfd pf = {g_fd, POLLIN, 0};
        uint8_t b[65536];
        if (poll(&pf, 1, 100) > 0) {
            ssize_t n = recv(g_fd, b, sizeof b, 0);
            if (n <= 0) {
                printf("connection closed\n");
                break;
            }
            rtsp_input(&g_rtsp, b, (size_t)n);
        }
        rtsp_tick(&g_rtsp, sys_now());
        report_second();
    }
    rtsp_stop(&g_rtsp);
    close(g_fd);
    return 0;
}

/* ---------------- usb mode: libusb + RNDIS + lwIP ---------------- */

static libusb_device_handle *g_h;
static int g_ctrl_if = -1, g_data_if = -1;
static uint8_t g_ep_in, g_ep_out;
static struct rndis g_rndis;
static struct netif g_nif;
static struct tcp_pcb *g_pcb;
static int g_connected;

static int is_rndis(const struct libusb_interface_descriptor *d)
{
    return (d->bInterfaceClass == 0xE0 && d->bInterfaceSubClass == 0x01 && d->bInterfaceProtocol == 0x03) ||
           (d->bInterfaceClass == 0xEF && d->bInterfaceSubClass == 0x04 && d->bInterfaceProtocol == 0x01) ||
           (d->bInterfaceClass == 0x02 && d->bInterfaceSubClass == 0x02 && d->bInterfaceProtocol == 0xFF);
}

static int usb_open(libusb_context *ctx)
{
    libusb_device **list;
    ssize_t n = libusb_get_device_list(ctx, &list);
    int found = 0, r;
    for (ssize_t i = 0; i < n && !found; i++) {
        struct libusb_config_descriptor *cfg;
        if (libusb_get_active_config_descriptor(list[i], &cfg) != 0)
            continue;
        for (int j = 0; j < cfg->bNumInterfaces && !found; j++) {
            const struct libusb_interface_descriptor *d = &cfg->interface[j].altsetting[0];
            if (!is_rndis(d))
                continue;
            for (int k = 0; k < cfg->bNumInterfaces; k++) {
                const struct libusb_interface_descriptor *x = &cfg->interface[k].altsetting[0];
                if (x->bInterfaceClass != 0x0A || x->bInterfaceNumber != d->bInterfaceNumber + 1)
                    continue;
                for (int e = 0; e < x->bNumEndpoints; e++)
                    if ((x->endpoint[e].bmAttributes & 3) == 2) {
                        if (x->endpoint[e].bEndpointAddress & 0x80)
                            g_ep_in = x->endpoint[e].bEndpointAddress;
                        else
                            g_ep_out = x->endpoint[e].bEndpointAddress;
                    }
                g_ctrl_if = d->bInterfaceNumber;
                g_data_if = x->bInterfaceNumber;
            }
            if (g_ep_in && g_ep_out)
                found = 1;
        }
        libusb_free_config_descriptor(cfg);
        if (found && (r = libusb_open(list[i], &g_h)) != 0) {
            fprintf(stderr, "libusb_open: %s\n", libusb_error_name(r));
            found = 0;
        }
    }
    libusb_free_device_list(list, 1);
    if (!found) {
        fprintf(stderr, "no phone with USB tethering (RNDIS) found\n");
        return -1;
    }
    libusb_set_auto_detach_kernel_driver(g_h, 1);
    if ((r = libusb_claim_interface(g_h, g_ctrl_if)) || (r = libusb_claim_interface(g_h, g_data_if))) {
        fprintf(stderr, "claim: %s (a kernel driver such as HoRNDIS holds it?)\n", libusb_error_name(r));
        return -1;
    }
    return 0;
}

static int u_cmd_out(void *ctx, const uint8_t *m, size_t len)
{
    (void)ctx;
    return libusb_control_transfer(g_h, 0x21, 0x00, 0, g_ctrl_if, (uint8_t *)m, len, 1000) == (int)len ? 0 : -1;
}

static int u_cmd_in(void *ctx, uint8_t *b, size_t cap)
{
    (void)ctx;
    int r = libusb_control_transfer(g_h, 0xA1, 0x01, 0, g_ctrl_if, b, cap, 1000);
    return r < 0 ? -1 : r;
}

static int u_bulk_out(void *ctx, const uint8_t *b, size_t len)
{
    int sent;
    (void)ctx;
    if (libusb_bulk_transfer(g_h, g_ep_out, (uint8_t *)b, len, &sent, 1000) || sent != (int)len)
        return -1;
    if (len % 512 == 0)
        libusb_bulk_transfer(g_h, g_ep_out, (uint8_t *)b, 0, &sent, 1000); /* zero-length packet */
    return 0;
}

/* bulk IN: several transfers queued at once, so nothing waits on a resubmit */
#define RX_N 4
#define RX_SIZE 32768
static struct libusb_transfer *g_rx[RX_N];
static unsigned long g_rx_frames;

static void dbg_frame(const char *dir, const uint8_t *f, size_t len)
{
    if (!getenv("IPC_DEBUG") || len < 14)
        return;
    unsigned et = (f[12] << 8) | f[13];
    if (et == 0x0800 && len >= 34 && f[23] == 6 && len >= 54) {
        const uint8_t *ip = f + 14, *tc = ip + (ip[0] & 15) * 4;
        unsigned iplen = (ip[2] << 8) | ip[3], hl = (ip[0] & 15) * 4 + (tc[12] >> 4) * 4;
        uint32_t s = 0;
        for (int i = 12; i < 20; i += 2) s += (ip[i] << 8) | ip[i + 1];
        s += 6 + iplen - (ip[0] & 15) * 4;
        for (unsigned i = 0; i + 1 < iplen - (ip[0] & 15) * 4; i += 2) s += (tc[i] << 8) | tc[i + 1];
        if ((iplen - (ip[0] & 15) * 4) & 1) s += tc[iplen - (ip[0] & 15) * 4 - 1] << 8;
        while (s >> 16) s = (s & 0xffff) + (s >> 16);
        printf("   %s seq %u ack %u win %u csum %s\n", dir, (tc[4] << 24) | (tc[5] << 16) | (tc[6] << 8) | tc[7],
               (tc[8] << 24) | (tc[9] << 16) | (tc[10] << 8) | tc[11], (tc[14] << 8) | tc[15], s == 0xffff ? "ok" : "BAD");
        if (getenv("IPC_HEX") && iplen > hl) {
            printf("   %s payload: \"", dir);
            for (unsigned i = 0; i < iplen - hl && i < 98; i++) {
                uint8_t ch = f[14 + hl + i];
                if (ch >= 32 && ch < 127) putchar(ch); else printf("\\x%02x", ch);
            }
            printf("\"\n   tcp csum field %02x%02x\n", tc[16], tc[17]);
        }
        printf("   %s TCP %u.%u.%u.%u:%u > %u.%u.%u.%u:%u flags %02x payload %u (frame %zu)\n", dir, ip[12], ip[13], ip[14],
               ip[15], (tc[0] << 8) | tc[1], ip[16], ip[17], ip[18], ip[19], (tc[2] << 8) | tc[3], tc[13], iplen - hl, len);
    } else
        printf("   %s ethertype %04x proto %u len %zu\n", dir, et, len > 23 ? f[23] : 0, len);
}

static void frame_in(void *arg, const uint8_t *f, size_t len)
{
    struct pbuf *p;
    (void)arg;
    g_rx_frames++;
    dbg_frame("rx", f, len);
    p = pbuf_alloc(PBUF_RAW, (u16_t)len, PBUF_POOL);
    if (!p)
        return;
    pbuf_take(p, f, (u16_t)len);
    if (g_nif.input(p, &g_nif) != ERR_OK)
        pbuf_free(p);
}

static void LIBUSB_CALL rx_done(struct libusb_transfer *t)
{
    if (t->status == LIBUSB_TRANSFER_COMPLETED)
        rndis_parse_in(t->buffer, (size_t)t->actual_length, frame_in, NULL);
    if (t->status == LIBUSB_TRANSFER_NO_DEVICE) {
        printf("phone gone\n");
        g_stop = 1;
        return;
    }
    if (!g_stop)
        libusb_submit_transfer(t);
}

/* Frames lwIP sends are queued and sent from the main loop: lwIP often sends
 * from inside rx_done (an ACK, a reply), and a synchronous libusb transfer
 * must not run inside a libusb callback. */
#define TXQ_N 256
static uint8_t g_txq[TXQ_N][1600];
static uint16_t g_txq_len[TXQ_N];
static unsigned g_txq_head, g_txq_tail;
static unsigned long g_tx_drops;

static err_t nif_linkoutput(struct netif *nif, struct pbuf *p)
{
    unsigned slot;
    (void)nif;
    if (p->tot_len > sizeof g_txq[0])
        return ERR_BUF;
    if (g_txq_head - g_txq_tail >= TXQ_N) {
        g_tx_drops++;
        return ERR_MEM;
    }
    slot = g_txq_head % TXQ_N;
    pbuf_copy_partial(p, g_txq[slot], p->tot_len, 0);
    g_txq_len[slot] = p->tot_len;
    g_txq_head++;
    return ERR_OK;
}

static void tx_drain(void)
{
    while (g_txq_tail != g_txq_head) {
        unsigned slot = g_txq_tail % TXQ_N;
        dbg_frame("tx", g_txq[slot], g_txq_len[slot]);
        if (rndis_send(&g_rndis, g_txq[slot], g_txq_len[slot]) != 0)
            g_tx_drops++;
        g_txq_tail++;
    }
}

static err_t nif_init(struct netif *nif)
{
    nif->name[0] = 'r';
    nif->name[1] = 'n';
    nif->output = etharp_output;
    nif->linkoutput = nif_linkoutput;
    nif->mtu = (u16_t)g_rndis.max_frame;
    nif->hwaddr_len = 6;
    memcpy(nif->hwaddr, g_rndis.mac, 6);
    nif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
    /* compute every checksum we send; check none we receive except IP's header (see lwipopts.h) */
    NETIF_SET_CHECKSUM_CTRL(nif, NETIF_CHECKSUM_GEN_IP | NETIF_CHECKSUM_GEN_UDP | NETIF_CHECKSUM_GEN_TCP | NETIF_CHECKSUM_GEN_ICMP | NETIF_CHECKSUM_CHECK_IP);
    return ERR_OK;
}

static int lw_send(void *arg, const char *b, size_t n)
{
    (void)arg;
    if (!g_pcb || tcp_write(g_pcb, b, (u16_t)n, TCP_WRITE_FLAG_COPY) != ERR_OK)
        return -1;
    tcp_output(g_pcb);
    return 0;
}

static err_t lw_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
    (void)arg;
    (void)err;
    if (!p) {
        printf("server closed the connection\n");
        g_connected = 0;
        g_pcb = NULL;
        tcp_close(pcb);
        return ERR_OK;
    }
    for (struct pbuf *q = p; q; q = q->next)
        rtsp_input(&g_rtsp, q->payload, q->len);
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}

static void lw_err(void *arg, err_t err)
{
    (void)arg;
    printf("TCP error %d\n", err);
    g_pcb = NULL;
    g_connected = 0;
    g_stop = 1;
}

static err_t lw_connected(void *arg, struct tcp_pcb *pcb, err_t err)
{
    (void)arg;
    if (err != ERR_OK)
        return err;
    g_connected = 1;
    printf("[tcp] connected in %.0f ms\n", (now_s() - g_t_start) * 1000);
    tcp_recv(pcb, lw_recv);
    rtsp_start(&g_rtsp, sys_now());
    return ERR_OK;
}

static void expand_gw(const char *in, char *out, size_t cap, const ip4_addr_t *gw)
{
    const char *p = strstr(in, "{gw}");
    if (!p) {
        snprintf(out, cap, "%s", in);
        return;
    }
    snprintf(out, cap, "%.*s%s%s", (int)(p - in), in, ip4addr_ntoa(gw), p + 4);
}

static int run_usb(const char *url_tmpl, int secs)
{
    libusb_context *ctx;
    struct rndis_usb ops = {NULL, u_cmd_out, u_cmd_in, u_bulk_out};
    char url[256];
    double t0, end;
    int dhcp_done = 0;

    if (libusb_init(&ctx) || usb_open(ctx) != 0)
        return 1;
    t0 = now_s();
    if (rndis_open(&g_rndis, &ops) != 0) {
        fprintf(stderr, "RNDIS: %s\n", g_rndis.err);
        return 1;
    }
    printf("[rndis] open in %.0f ms: phone %02x:%02x:%02x:%02x:%02x:%02x, frame %u, up to %u packets / %u bytes per transfer\n",
           (now_s() - t0) * 1000, g_rndis.dev_mac[0], g_rndis.dev_mac[1], g_rndis.dev_mac[2], g_rndis.dev_mac[3],
           g_rndis.dev_mac[4], g_rndis.dev_mac[5], g_rndis.max_frame, g_rndis.dev_max_pkts, g_rndis.dev_max_xfer);

    for (int i = 0; i < RX_N; i++) {
        g_rx[i] = libusb_alloc_transfer(0);
        libusb_fill_bulk_transfer(g_rx[i], g_h, g_ep_in, malloc(RX_SIZE), RX_SIZE, rx_done, NULL, 0);
        libusb_submit_transfer(g_rx[i]);
    }

    lwip_init();
    netif_add(&g_nif, IP4_ADDR_ANY4, IP4_ADDR_ANY4, IP4_ADDR_ANY4, NULL, nif_init, ethernet_input);
    netif_set_default(&g_nif);
    netif_set_up(&g_nif);
    netif_set_link_up(&g_nif);
    dhcp_start(&g_nif);

    end = now_s() + secs;
    while (!g_stop && now_s() < end && g_rtsp.state != RTSP_FAILED) {
        struct timeval tv = {0, 10000};
        libusb_handle_events_timeout_completed(ctx, &tv, NULL);
        sys_check_timeouts();
        tx_drain();
        if (!dhcp_done && dhcp_supplied_address(&g_nif)) {
            const ip4_addr_t *gw = netif_ip4_gw(&g_nif);
            ip_addr_t dst;
            char host[64], me[16], gws[16];
            struct rtsp_cb cb = {NULL, lw_send, s_au, s_params, s_log};
            dhcp_done = 1;
            ip4addr_ntoa_r(netif_ip4_addr(&g_nif), me, sizeof me);
            ip4addr_ntoa_r(gw, gws, sizeof gws);
            printf("[dhcp] %s, gateway (phone) %s, %.0f ms after RNDIS open\n", me, gws, (now_s() - t0) * 1000);
            expand_gw(url_tmpl, url, sizeof url, gw);
            if (rtsp_init(&g_rtsp, url, &cb) != 0 || rtsp_host(url, host, sizeof host) != 0 ||
                !ipaddr_aton(host, &dst)) {
                fprintf(stderr, "bad URL %s (the host must be an IPv4 address or {gw})\n", url);
                break;
            }
            printf("[tcp] connecting to %s\n", url);
            g_t_start = now_s();
            g_pcb = tcp_new();
            tcp_err(g_pcb, lw_err);
            tcp_connect(g_pcb, &dst, (u16_t)rtsp_port(url), lw_connected);
        }
        if (g_connected)
            rtsp_tick(&g_rtsp, sys_now());
        tx_drain();
        report_second();
    }
    if (!dhcp_done)
        printf("no DHCP answer from the phone (%lu frames received)\n", g_rx_frames);
    if (g_tx_drops)
        printf("%lu frames could not be sent\n", g_tx_drops);
    if (g_connected) {
        rtsp_stop(&g_rtsp);
        tcp_output(g_pcb);
        tx_drain();
        struct timeval tv = {0, 100000};
        libusb_handle_events_timeout_completed(ctx, &tv, NULL);
    }
    g_stop = 1;
    for (int i = 0; i < RX_N; i++)
        libusb_cancel_transfer(g_rx[i]);
    struct timeval tv = {0, 200000};
    libusb_handle_events_timeout_completed(ctx, &tv, NULL);
    libusb_release_interface(g_h, g_data_if);
    libusb_release_interface(g_h, g_ctrl_if);
    libusb_close(g_h);
    return 0;
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "usb";
    const char *url = argc > 2 ? argv[2] : "rtsp://{gw}:8554/live";
    int secs = argc > 3 ? atoi(argv[3]) : 20;
    const char *out = argc > 4 ? argv[4] : "out.h264";
    int rc;

    signal(SIGINT, on_sig);
    setvbuf(stdout, NULL, _IOLBF, 0);
    g_out = fopen(out, "wb");
    if (!strcmp(mode, "sock"))
        rc = run_sock(url, secs);
    else if (!strcmp(mode, "usb"))
        rc = run_usb(url, secs);
    else {
        fprintf(stderr, "usage: %s usb|sock [url] [secs] [out.h264]\n", argv[0]);
        return 2;
    }
    if (g_out)
        fclose(g_out);
    printf("\nRTP packets %lu (%lu lost), access units %lu (%lu IDR), dropped %lu, written to %s\n", g_rtsp.st.rtp_pkts,
           g_rtsp.st.lost_pkts, g_rtsp.st.aus, g_rtsp.st.idrs, g_rtsp.st.dropped_aus, out);
    if (g_rtsp.err[0])
        printf("RTSP error: %s\n", g_rtsp.err);
    verdict();
    return rc;
}
