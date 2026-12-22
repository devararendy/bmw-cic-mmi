#include "rndis.h"

#include <stdio.h>
#include <string.h>

#define MSG_PACKET 0x00000001u
#define MSG_INIT 0x00000002u
#define MSG_QUERY 0x00000004u
#define MSG_SET 0x00000005u
#define MSG_INDICATE 0x00000007u
#define MSG_KEEPALIVE 0x00000008u
#define MSG_INIT_C 0x80000002u
#define MSG_QUERY_C 0x80000004u
#define MSG_SET_C 0x80000005u

#define OID_GEN_MAXIMUM_FRAME_SIZE 0x00010106u
#define OID_GEN_CURRENT_PACKET_FILTER 0x0001010Eu
#define OID_802_3_PERMANENT_ADDRESS 0x01010101u

#define FILTER_DIRECTED 0x01u
#define FILTER_MULTICAST 0x02u
#define FILTER_ALL_MULTICAST 0x04u
#define FILTER_BROADCAST 0x08u

#define RESP_CAP 1024
#define RESP_TRIES 50

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Sends msg and reads responses until the completion of the same request id.
 * Indications the device sends meanwhile are skipped. Returns the response's
 * length or -1. */
static int command(struct rndis *r, const uint8_t *msg, uint32_t len, uint32_t want, uint8_t *resp)
{
    int i, n;
    if (r->usb.cmd_out(r->usb.ctx, msg, len) != 0) {
        snprintf(r->err, sizeof r->err, "SEND_ENCAPSULATED_COMMAND %08x failed", (unsigned)get32(msg));
        return -1;
    }
    for (i = 0; i < RESP_TRIES; i++) {
        n = r->usb.cmd_in(r->usb.ctx, resp, RESP_CAP);
        if (n < 0) {
            snprintf(r->err, sizeof r->err, "GET_ENCAPSULATED_RESPONSE failed");
            return -1;
        }
        if (n >= 16 && get32(resp) == want && get32(resp + 8) == get32(msg + 8))
            return n;
    }
    snprintf(r->err, sizeof r->err, "no completion %08x", (unsigned)want);
    return -1;
}

static int query(struct rndis *r, uint32_t oid, uint8_t *out, uint32_t cap)
{
    uint8_t m[28], resp[RESP_CAP];
    uint32_t len, off;
    int n;
    memset(m, 0, sizeof m);
    put32(m, MSG_QUERY);
    put32(m + 4, sizeof m);
    put32(m + 8, r->req_id++);
    put32(m + 12, oid);
    n = command(r, m, sizeof m, MSG_QUERY_C, resp);
    if (n < 24 || get32(resp + 12) != 0)
        return -1;
    len = get32(resp + 16);
    off = get32(resp + 20);
    if (len > cap || 8 + off + len > (uint32_t)n)
        return -1;
    memcpy(out, resp + 8 + off, len);
    return (int)len;
}

static int set32(struct rndis *r, uint32_t oid, uint32_t v)
{
    uint8_t m[32], resp[RESP_CAP];
    int n;
    memset(m, 0, sizeof m);
    put32(m, MSG_SET);
    put32(m + 4, sizeof m);
    put32(m + 8, r->req_id++);
    put32(m + 12, oid);
    put32(m + 16, 4);  /* InformationBufferLength */
    put32(m + 20, 20); /* InformationBufferOffset, from RequestId */
    put32(m + 28, v);
    n = command(r, m, sizeof m, MSG_SET_C, resp);
    return (n >= 16 && get32(resp + 12) == 0) ? 0 : -1;
}

int rndis_open(struct rndis *r, const struct rndis_usb *usb)
{
    uint8_t m[24], resp[RESP_CAP], buf[16];
    int n;
    memset(r, 0, sizeof *r);
    r->usb = *usb;
    r->req_id = 1;

    memset(m, 0, sizeof m);
    put32(m, MSG_INIT);
    put32(m + 4, sizeof m);
    put32(m + 8, r->req_id++);
    put32(m + 12, 1);      /* MajorVersion */
    put32(m + 16, 0);      /* MinorVersion */
    put32(m + 20, 0x4000); /* MaxTransferSize we accept on bulk IN */
    n = command(r, m, sizeof m, MSG_INIT_C, resp);
    if (n < 48)
        return -1;
    if (get32(resp + 12) != 0) {
        snprintf(r->err, sizeof r->err, "INITIALIZE status %08x", (unsigned)get32(resp + 12));
        return -1;
    }
    r->dev_max_pkts = get32(resp + 32);
    r->dev_max_xfer = get32(resp + 36);

    if (query(r, OID_802_3_PERMANENT_ADDRESS, buf, sizeof buf) != 6) {
        snprintf(r->err, sizeof r->err, "no OID_802_3_PERMANENT_ADDRESS");
        return -1;
    }
    memcpy(r->dev_mac, buf, 6);
    memcpy(r->mac, buf, 6);
    r->mac[0] |= 0x02; /* locally administered */
    r->mac[5] ^= 0x01; /* not the device's own */

    r->max_frame = 1500;
    if (query(r, OID_GEN_MAXIMUM_FRAME_SIZE, buf, sizeof buf) == 4)
        r->max_frame = get32(buf);

    if (set32(r, OID_GEN_CURRENT_PACKET_FILTER,
              FILTER_DIRECTED | FILTER_MULTICAST | FILTER_ALL_MULTICAST | FILTER_BROADCAST) != 0) {
        snprintf(r->err, sizeof r->err, "OID_GEN_CURRENT_PACKET_FILTER refused");
        return -1;
    }
    return 0;
}

int rndis_send(struct rndis *r, const uint8_t *frame, size_t len)
{
    uint8_t b[RNDIS_HDR_LEN + 1600];
    if (len > sizeof b - RNDIS_HDR_LEN)
        return -1;
    memset(b, 0, RNDIS_HDR_LEN);
    put32(b, MSG_PACKET);
    put32(b + 4, (uint32_t)(RNDIS_HDR_LEN + len));
    put32(b + 8, RNDIS_HDR_LEN - 8); /* DataOffset, from DataOffset's own field */
    put32(b + 12, (uint32_t)len);
    memcpy(b + RNDIS_HDR_LEN, frame, len);
    return r->usb.bulk_out(r->usb.ctx, b, RNDIS_HDR_LEN + len);
}

int rndis_parse_in(const uint8_t *buf, size_t len, rndis_frame_fn fn, void *arg)
{
    size_t o = 0;
    int n = 0;
    while (o + 8 <= len) {
        uint32_t type = get32(buf + o), mlen = get32(buf + o + 4);
        if (type == 0 && mlen == 0)
            break; /* padding to the transfer's end */
        if (mlen < 8 || o + mlen > len)
            return n ? n : -1;
        if (type == MSG_PACKET && mlen >= RNDIS_HDR_LEN) {
            uint32_t doff = get32(buf + o + 8), dlen = get32(buf + o + 12);
            if (8 + (size_t)doff + dlen <= mlen) {
                fn(arg, buf + o + 8 + doff, dlen);
                n++;
            }
        }
        o += mlen;
    }
    return n;
}
