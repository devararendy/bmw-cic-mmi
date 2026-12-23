/* Boot idle sampling and a passive USB watcher for the plugin's autoconnect.
 *
 * The watcher has its own io-usb connection and only reads the device list. It never hands that
 * connection to the transport: aa_usb_open() closes it and opens a fresh one, as on 18-dic.
 * Car 2026-12-20: with a handoff (d692453) the first VERSION_REQUEST got no answer, EHCI hung
 * and the CIC reset; a fresh connection works. */
#include <fcntl.h>
#include <devctl.h>
#include <sys/procfs.h>

int cicaa_idle_ms(void)
{
    procfs_status s;
    int fd = open("/proc/1/as", O_RDONLY), rc;
    if (fd < 0) return -1;
    memset(&s, 0, sizeof s);
    s.tid = 1;   /* procnto idle thread on this single-core CIC */
    rc = devctl(fd, DCMD_PROC_TIDSTATUS, &s, sizeof s, 0);
    close(fd);
    if (rc || s.tid != 1 || s.priority != 0 || !s.sutime) return -1;
    return (int)((s.sutime / 1000000ULL) & 0x7fffffffu);
}

/* transport_owned: the worker has g_conn (from aa_usb_open to aa_usb_close); the watcher keeps off.
 * watching: g_conn is the watcher's own connection. */
static pthread_mutex_t owner_lock = PTHREAD_MUTEX_INITIALIZER;
static int transport_owned, watching;
static unsigned watch_start;

static void forget_devices(void)
{
    pthread_mutex_lock(&g_mx);
    g_ninst = 0;
    pthread_mutex_unlock(&g_mx);
}
/* Worker, at open: the watcher's connection is closed, never reused. */
static void take_bus(void)
{
    pthread_mutex_lock(&owner_lock);
    transport_owned = 1;
    if (watching && g_conn) {
        usbd_disconnect(g_conn); g_conn = 0;
        forget_devices();
    }
    watching = 0;
    pthread_mutex_unlock(&owner_lock);
}
static void release_bus(void)
{
    pthread_mutex_lock(&owner_lock);
    transport_owned = 0;
    pthread_mutex_unlock(&owner_lock);
}
static int candidate_epoch(void)
{
    usbd_device_instance_t in;
    unsigned gen;
    if (g_dead) return 0x7fffffff;   /* a dead link left for the worker's io-usb restart */
    pthread_mutex_lock(&g_mx);
    gen = (unsigned)g_gen;
    pthread_mutex_unlock(&g_mx);
    return find_inst(0, &in) ? (int)(gen & 0x3fffffffu) + 1 : 0;
}
/* arm 0 = disarm, 1 = poll, 2 = HMI snapshot. -2 = collecting initial reports, -1 = unavailable,
 * 0 = no phone, positive = generation of the device list with a phone in it. */
int cicaa_watch(int arm)
{
    static usbd_funcs_t funcs = {_USBDI_NFUNCS, ins, rem, 0};
    static usbd_device_ident_t any = {USBD_CONNECT_WILDCARD, USBD_CONNECT_WILDCARD, USBD_CONNECT_WILDCARD,
                               USBD_CONNECT_WILDCARD, USBD_CONNECT_WILDCARD};
    usbd_connect_parm_t cp;
    int result = 0;
    if (arm == 2) return candidate_epoch();
    pthread_mutex_lock(&owner_lock);
    if (!transport_owned) {
        if (!arm) {
            if (watching && g_conn) {
                usbd_disconnect(g_conn); g_conn = 0;
                forget_devices();
            }
            watching = 0;
        } else {
            if (!g_conn) {
                LG = 0;   /* no session log open: the watcher logs nothing */
                memset(&cp, 0, sizeof cp);
                cp.vusb = USB_VERSION; cp.vusbd = USBD_VERSION;
                cp.ident = &any; cp.funcs = &funcs; cp.connect_wait = 5;
                if (usbd_connect(&cp, &g_conn) != 0) { g_conn = 0; result = -1; }
                else { watching = 1; watch_start = mono_ms(); }
            }
            if (!result) {
                result = candidate_epoch();
                if (!result && watching && mono_ms() - watch_start < 2000u) result = -2;
            }
        }
    }
    pthread_mutex_unlock(&owner_lock);
    return result;
}
