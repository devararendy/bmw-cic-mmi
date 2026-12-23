"""Autoconnect USB watcher, without QNX hardware: device filtering, generations, and that the
worker never reuses the watcher's connection (car 2026-12-20: a reused one hung the first send)."""
from pathlib import Path
import tempfile
import subprocess

root = Path(__file__).resolve().parents[1]/"src/libcicaa"
usb = (root/"aa_usb_qnx.c").read_text()
watch = (root/"aa_watch.inc").read_text()
code = r"""
#include <assert.h>
#include <pthread.h>
#include <string.h>
#define MAXDEV 32
#define APPLE_VID 0x05ac
#define GOOGLE_VID 0x18d1
#define AOA_PID_ACC 0x2d00
#define AOA_PID_ACC_ADB 0x2d01
#define _USBDI_NFUNCS 4
#define USBD_CONNECT_WILDCARD 0xffffffff
#define USB_VERSION 1
#define USBD_VERSION 1
typedef struct {int iface;struct {unsigned vendor,device,dclass;} ident;} usbd_device_instance_t;
typedef struct {int n;void *i,*r,*e;} usbd_funcs_t;
typedef struct {unsigned v,d,c,s,p;} usbd_device_ident_t;
typedef struct {int vusb,vusbd;usbd_device_ident_t *ident;usbd_funcs_t *funcs;int connect_wait;} usbd_connect_parm_t;
static usbd_device_instance_t g_inst[MAXDEV];
static int g_ninst,g_dead,g_gen,opens,closes;
static void *LG;
static unsigned time_ms;
static unsigned mono_ms(void){return time_ms;}
static pthread_mutex_t g_mx=PTHREAD_MUTEX_INITIALIZER;
static void *g_conn;
static void ins(void){} static void rem(void){}
static int usbd_connect(usbd_connect_parm_t *cp,void **h){assert(cp->connect_wait==5 && !*h);++opens;*h=&opens;return 0;}
static void usbd_disconnect(void *h){assert(h==&opens);++closes;}
#define open(p,f) (-1)
#define close(fd) 0
#define devctl(a,b,c,d,e) (-1)
#define O_RDONLY 0
typedef struct {int tid,priority;unsigned long long sutime;} procfs_status;
""" + usb[usb.index("static int find_inst"):usb.index('#include "aa_watch.inc"')] + \
    watch[watch.index("int cicaa_idle_ms"):] + r"""
int main(void){
    assert(cicaa_watch(1)==-2 && opens==1);              /* first 2 s: initial reports */
    time_ms=2100;assert(!cicaa_watch(1));
    g_ninst=1;g_inst[0].ident.dclass=8;assert(!cicaa_watch(1));          /* USB stick */
    g_inst[0].ident.dclass=6;g_inst[0].ident.vendor=APPLE_VID;assert(!cicaa_watch(1));
    g_inst[0].ident.vendor=0x04e8;
    int first=cicaa_watch(1);assert(first>0 && cicaa_watch(2)==first);
    ++g_gen;assert(cicaa_watch(2)!=first);
    /* worker opens: the watcher's connection is closed, not reused, and the list forgotten */
    take_bus();assert(closes==1 && !g_conn && g_ninst==0);
    assert(!cicaa_watch(1) && opens==1);                 /* worker owns the bus: watcher keeps off */
    cicaa_watch(0);assert(closes==1);
    release_bus();                                       /* worker closed (its own connection) */
    assert(cicaa_watch(1)==-2 && opens==2);
    cicaa_watch(0);assert(closes==2 && !g_conn);
    /* a dead link left for the worker's io-usb restart: the watcher reports it, never closes it */
    g_conn=&opens;g_dead=1;assert(cicaa_watch(1)==0x7fffffff);cicaa_watch(0);assert(closes==2 && g_conn);
    assert(cicaa_idle_ms()==-1);
    return 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/"watch.exe"
    subprocess.run(["gcc","-std=gnu99","-pthread","-x","c","-","-o",str(exe)],
                   input=code.encode(),check=True)
    subprocess.run([exe],check=True)
print("PASS USB watcher: filtering, generations, no connection reuse, dead link left alone")
