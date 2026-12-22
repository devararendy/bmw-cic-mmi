/* RNDIS host, transport-agnostic: the messages of [MS-RNDIS] over a USB control
 * pipe (SEND_ENCAPSULATED_COMMAND / GET_ENCAPSULATED_RESPONSE) and Ethernet
 * frames in RNDIS_PACKET_MSGs over the bulk pipes. The USB calls come from the
 * caller (struct rndis_usb): libusb on the host bench, libusbdi on the CIC.
 * Pure C99, no allocation. */
#ifndef IPC_RNDIS_H
#define IPC_RNDIS_H

#include <stddef.h>
#include <stdint.h>

#define RNDIS_HDR_LEN 44 /* RNDIS_PACKET_MSG header before each frame */

struct rndis_usb {
    void *ctx;
    /* SEND_ENCAPSULATED_COMMAND (class request 0x00 to the control interface). 0 or -1. */
    int (*cmd_out)(void *ctx, const uint8_t *msg, size_t len);
    /* GET_ENCAPSULATED_RESPONSE (class request 0x01). Bytes read (0 when none is ready) or -1. */
    int (*cmd_in)(void *ctx, uint8_t *buf, size_t cap);
    /* One bulk OUT transfer of len bytes, ending it with a zero-length packet if needed. 0 or -1. */
    int (*bulk_out)(void *ctx, const uint8_t *buf, size_t len);
};

struct rndis {
    struct rndis_usb usb;
    uint32_t req_id;
    uint32_t dev_max_xfer;       /* from INITIALIZE_CMPLT: largest bulk OUT transfer the device takes */
    uint32_t dev_max_pkts;       /* packets per bulk OUT transfer */
    uint32_t max_frame;          /* OID_GEN_MAXIMUM_FRAME_SIZE (payload after the 14-byte header) */
    uint8_t dev_mac[6];          /* OID_802_3_PERMANENT_ADDRESS: the device's side */
    uint8_t mac[6];              /* ours: the device's with the last bit flipped and the local bit set */
    char err[96];
};

/* INITIALIZE, the MAC, the frame size and the packet filter: after 0 the data
 * path is open. -1 with r->err set. */
int rndis_open(struct rndis *r, const struct rndis_usb *usb);

/* Wraps one Ethernet frame (destination MAC first, no FCS) and sends it. */
int rndis_send(struct rndis *r, const uint8_t *frame, size_t len);

/* Splits one bulk IN transfer into its frames. Returns frames delivered, or -1
 * if the transfer is malformed (frames before the bad message are delivered). */
typedef void (*rndis_frame_fn)(void *arg, const uint8_t *frame, size_t len);
int rndis_parse_in(const uint8_t *buf, size_t len, rndis_frame_fn fn, void *arg);

#endif
