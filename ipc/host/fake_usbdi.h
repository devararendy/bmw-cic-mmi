/* The part of QNX 6.3's <sys/usbdi.h> that usb_rndis_qnx.c uses, for cic_test.c: an io-usb with one tethering phone.
 * Shapes and names only; written for this test, not QNX's header. */
#ifndef FAKE_USBDI_H
#define FAKE_USBDI_H
#include <stddef.h>
#include <stdint.h>
typedef uint8_t _uint8;
typedef uint16_t _uint16;
typedef uint32_t _uint32;
#define EOK 0
#define USB_VERSION 0x0200
#define USBD_VERSION 0x0110
#define _USBDI_NFUNCS 3
#define USBD_CONNECT_WILDCARD 0xffffffffu
#define USBD_TIME_INFINITY 0xffffffffu
#define URB_DIR_IN 1u
#define URB_DIR_OUT 2u
#define URB_SHORT_XFER_OK 4u
#define USBD_URB_STATUS_MASK 0xff000000u
#define USBD_STATUS_CMP 0x01000000u
#define USB_DESC_ENDPOINT 5
#define USB_ATTRIB_BULK 2
#define USB_ENDPOINT_IN 0x80
struct usbd_connection;
struct usbd_device;
struct usbd_pipe;
struct usbd_urb;
struct usbd_desc_node;
typedef struct { _uint32 vendor, device, dclass, subclass, protocol; } usbd_device_ident_t;
typedef struct { _uint8 path, devno; _uint16 generation; usbd_device_ident_t ident; _uint32 config, iface, alternate; } usbd_device_instance_t;
typedef struct {
    _uint32 nentries;
    void (*insertion)(struct usbd_connection *, usbd_device_instance_t *);
    void (*removal)(struct usbd_connection *, usbd_device_instance_t *);
    void (*event)(struct usbd_connection *, usbd_device_instance_t *, _uint16);
} usbd_funcs_t;
typedef struct { const char *path; _uint16 vusb, vusbd; _uint32 flags; int argc; char **argv; _uint32 evtbufsz;
                 usbd_device_ident_t *ident; usbd_funcs_t *funcs; _uint16 connect_wait; } usbd_connect_parm_t;
typedef struct { _uint8 bLength; } usbd_device_descriptor_t;
typedef struct { _uint8 bInterfaceNumber; } usbd_interface_descriptor_t;
typedef struct { _uint8 bEndpointAddress, bmAttributes; _uint16 wMaxPacketSize; } usbd_endpoint_descriptor_t;
typedef union { usbd_endpoint_descriptor_t endpoint; usbd_device_descriptor_t device; } usbd_descriptors_t;
typedef void (*usbd_cb)(struct usbd_urb *, struct usbd_pipe *, void *);
int usbd_connect(usbd_connect_parm_t *, struct usbd_connection **);
int usbd_disconnect(struct usbd_connection *);
int usbd_attach(struct usbd_connection *, usbd_device_instance_t *, size_t, struct usbd_device **);
int usbd_detach(struct usbd_device *);
usbd_device_descriptor_t *usbd_device_descriptor(struct usbd_device *, struct usbd_desc_node **);
usbd_interface_descriptor_t *usbd_interface_descriptor(struct usbd_device *, _uint8, _uint8, _uint8, struct usbd_desc_node **);
usbd_descriptors_t *usbd_parse_descriptors(struct usbd_device *, struct usbd_desc_node *, _uint8, int, struct usbd_desc_node **);
int usbd_open_pipe(struct usbd_device *, usbd_descriptors_t *, struct usbd_pipe **);
int usbd_close_pipe(struct usbd_pipe *);
int usbd_abort_pipe(struct usbd_pipe *);
struct usbd_urb *usbd_alloc_urb(struct usbd_urb *);
struct usbd_urb *usbd_free_urb(struct usbd_urb *);
void *usbd_alloc(size_t);
void usbd_free(void *);
int usbd_setup_vendor(struct usbd_urb *, _uint32, _uint16, _uint16, _uint16, _uint16, void *, _uint32);
int usbd_setup_bulk(struct usbd_urb *, _uint32, void *, _uint32);
int usbd_io(struct usbd_urb *, struct usbd_pipe *, usbd_cb, void *, _uint32);
int usbd_urb_status(struct usbd_urb *, _uint32 *, _uint32 *);
#endif
