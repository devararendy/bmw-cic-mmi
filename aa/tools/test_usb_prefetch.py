"""Exercise the actual QNX receive state machine with a mock asynchronous pipe."""
from pathlib import Path
import subprocess
import tempfile

source = (Path(__file__).resolve().parents[1] / "src/libcicaa/aa_usb_qnx.c").read_text()
code = r"""
#include <assert.h>
#include <string.h>
typedef unsigned _uint32;
static unsigned char g_bin[16384];
static unsigned g_last_in, posts, fail;
#include <pthread.h>
#include <time.h>
struct usbd_urb;
struct usbd_pipe;
""" + source[source.index("typedef struct { pthread_mutex_t m;"):source.index("static int t_send(")] + r"""
#define completed g_win.done

#define usbd_setup_bulk(...) ((void)0)
static int post(void) {
    if (fail) { fail=0; return -1; }
    memset(g_bin,++posts,sizeof g_bin);
    if(posts==2 || posts==4) xfer_cb(NULL,NULL,&g_win);
    return 0;
}
#define usbd_io(...) post()
#define LG(...) ((void)0)

#define mono_ms() 99
#define usbd_urb_status(u,s,g) (*(s)=1,*(g)=16384)
#define USBD_URB_STATUS_MASK 255
#define USBD_STATUS_CMP 1
""" + source[source.index("static int post_in("):source.index("/* Is the phone")] + r"""
int main(void) {
    unsigned char data[16384];
    assert(t_recv(0,data,16384,10)==0 && posts==1 && g_in_pending);
    completed=1;
    assert(t_recv(0,data,16384,5000)==16384 && posts==1 && !g_in_pending);
    assert(t_recv(0,data,1000,5)==1000 && posts==2 && !g_in_pending && g_rem_len==15384);
    assert(t_recv(0,data+1000,15384,5)==15384 && posts==3 && g_in_pending);
    for (int i=0;i<16384;i++) assert(data[i]==2);
    completed=0;
    assert(t_recv(0,data,16384,1)==0 && posts==3 && g_in_pending);
    aa_usb_wake_input();
    assert(input_wake && !xw_wait(&g_wout,1) && input_wake);
    assert(t_recv(0,data,16384,5)==0 && !input_wake && g_in_pending && posts==3);
    aa_usb_wake_input();
    xfer_cb(NULL,NULL,&g_win);
    assert(xw_wait(&g_win,500) && input_wake);
    fail=1;
    assert(t_recv(0,data,16384,3)==16384 && data[0]==3 && !g_in_pending);
    assert(!input_wake);
    assert(t_recv(0,data,16384,5)==16384 && posts==5 && g_in_pending && data[16383]==4);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'prefetch.exe'
    subprocess.run(['gcc', '-Wall', '-pthread', '-Werror', '-x', 'c', '-', '-o', exe], input=code.encode(), check=True)
    subprocess.run([exe], check=True)
print("PASS USB prefetch, iDrive wake, partial completion, timeout, post failure and retry")
