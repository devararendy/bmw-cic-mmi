/*
 * QNX 6.3.2 io-usb (libusbdi) transport for an Android phone's USB tethering
 * (RNDIS), for the IP camera (ipcam.c). The RNDIS messages themselves are
 * ipc/src/net/rndis.c's; this file only moves them over the control and bulk
 * pipes.
 *
 * Found by interface class, not by vendor: phones report the vendor of their
 * chip (a Redmi Note 8 is 05c6:8104). An iPhone has no such interface, so it
 * is never touched. Has its own io-usb connection, open only during a camera
 * session: with no camera session nothing here runs.
 *
 * Compiles to a stub off QNX, so libcicplay builds on a host.
 */
#ifndef CIC_USB_RNDIS_QNX_H
#define CIC_USB_RNDIS_QNX_H

#include "ipcam.h"

/* ipcam_cfg.open: waits for a tethering phone until deadline_ms
 * (CLOCK_MONOTONIC) or until cancelled() says so. 0 or an IPCAM_END_*. */
int cp_rndis_qnx_open(struct ipcam_dev *dev, int64_t deadline_ms, int (*cancelled)(void));

#endif
