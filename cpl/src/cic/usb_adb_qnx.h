/* An Android phone's ADB interface (USB debugging) over QNX's io-usb, as adb.h's struct adb_usb. */
#ifndef CIC_USB_ADB_QNX_H
#define CIC_USB_ADB_QNX_H

#include <stdint.h>

#include "adb.h"

/* Waits for the phone until deadline_ms (CLOCK_MONOTONIC). 0; 1 none came or cancelled; -1 it is there but did not
 * open. One at a time. */
int cp_adb_qnx_open(struct adb_usb *usb, int64_t deadline_ms, int (*cancelled)(void));

#endif
