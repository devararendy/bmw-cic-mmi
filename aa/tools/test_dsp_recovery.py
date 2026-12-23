"""Exercise cicaalive's actual packet wait, close and reopen paths with a mock DSP."""
from pathlib import Path
import tempfile
import subprocess

root = Path(__file__).resolve().parents[1] / "src/cicaalive"
src = (root / "cicaalive.c").read_text()
live = (root / "live.inc").read_text()

def section(start, end):
    return src[src.index(start):src.index(end, src.index(start))]

code = r"""
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#define pthread_mutex_t int
#define pthread_cond_t int
#define PTHREAD_MUTEX_INITIALIZER 0
#define PTHREAD_COND_INITIALIZER 0
#define pthread_mutex_lock(x) ((void)0)
#define pthread_mutex_unlock(x) ((void)0)
#define clock_gettime(a,b) memset(b,0,sizeof *(b))
#define usleep(n) ((void)0)
#define lg(...) ((void)0)
static int stop, waits, late, immediate, stops, opens, reject, drains, cancel, refusals;
static int reboot_count, reboot_rc, drain_rc, free_rc, recover_ok, bad_create;
static unsigned char buf[0x840c];
static int stop_requested(void){return stop;}
""" + section("typedef struct { int fd; unsigned char *ptr;", "int dspipc_create(") + section(
    "#define PKT ", "static unsigned g_dbglvl").split("static ")[0] + section(
    "/* ---------------- DSP side", "/* v48d:") + r"""
static int g_dbglvl;
static int timed(void) {
    ++waits;
    if (cancel) stop=1;
    if (late && stops) {d.buf_back=1;return 0;}
    return ETIMEDOUT;
}
#define pthread_cond_timedwait(a,b,t) timed()
#define dspipc_create(path,h) (bad_create ? (*(h)=(void*)2,6) : (*(h)=buf,0))
#define dspipc_alloc(h,n,m) ((m)->ptr=buf,0)
#define dspipc_opencommandchannel_prio(h,c,cb,u,p,prio) (*(p)=buf,0)
#define dspipc_openstreamchannel_prio(h,c,cb,b,u,p,prio) (++opens<=refusals ? 29 : (*(p)=buf,0))
#define dspipc_drain(s) (++drains,drain_rc)
#define dspipc_closechannel(s) 0
#define dspipc_free(h,m) free_rc
#define dspipc_destroy(h) (assert((h)==buf),0)
static int dspipc_reboot(void *h){
    assert(h==buf && d.strm && d.start_sent && d.pending && !d.buf_back);
    ++reboot_count;
    if(recover_ok) immediate=1;
    return reboot_rc;
}
#define dspipc_senddata(s,p) (d.buf_back=immediate,0)
static int send_cmd(const char *n,unsigned id,const void *p,unsigned l){
    if (id==0xe1) {if(reject)return 1;d.started=1;}
    if (id==0xe2) ++stops;
    return 0;
}
""" + section("static int cmd_u32(", "static int ent(") + r"""
typedef int ring_hdr;
static int live_once(ring_hdr *r,uint32_t v){
    d.start_sent=d.pending=d.stream_exhausted=d.ack_timeout=d.recovery=0;
    if(dsp_open()||dsp_start()){dsp_close();return 1;}
    pkt_reset();pk.n=1;
    int rc=pkt_flush();
    dsp_close();
    return rc?1:0;
}
""" + live[live.index("static int live_session("):live.index("static int live(int")] + r"""
static void reset(void){
    memset(&d,0,sizeof d);
    reboot_count=reboot_rc=drain_rc=free_rc=recover_ok=bad_create=0;
    stop=waits=late=immediate=stops=opens=reject=drains=cancel=refusals=0;
}
int main(void){
    reset(); bad_create=1;
    assert(live_session(0,0)==1 && !d.h && !reboot_count);
    reset(); drain_rc=8; recover_ok=1;
    assert(!live_session(0,0) && reboot_count==1 && opens==2);
    reset(); drain_rc=8;
    assert(live_session(0,0)==3 && reboot_count==1 && opens==2);
    reset(); drain_rc=8; free_rc=17;
    assert(live_session(0,0)==3 && reboot_count==1 && opens==1);
    reset(); drain_rc=8; reboot_rc=31;
    assert(live_session(0,0)==3 && reboot_count==1 && opens==1);
    reset(); drain_rc=8; late=1;
    assert(live_session(0,0)==1 && !reboot_count);
    reset(); drain_rc=8; cancel=1;
    assert(!live_session(0,0) && !reboot_count);
    reset(); refusals=20;
    assert(live_session(0,0)==3 && opens==20 && !reboot_count && !stops && !drains);
    reset(); refusals=2; immediate=1;
    assert(!live_session(0,0) && opens==3 && !waits && stops==1 && drains==1);
    reset(); reject=1;
    assert(live_session(0,0)==1 && !stops);
    reset(); cancel=1;
    assert(!live_session(0,0) && waits==2 && stops==1 && drains==1);
    for(int frames=3;frames<=4;++frames){
        reset(); immediate=1;
        assert(!dsp_open() && !dsp_start());pkt_reset();
        for(int i=0;i<frames+1;++i){pk.n=1;assert(!pkt_flush());}
        immediate=0;late=frames==4;pk.n=1;
        assert(pkt_flush()==-1 && d.mra==frames+2 && waits==40 && d.pending);
        dsp_close();
        assert(d.buf_back==late && drains==1 && stops==1 && waits==41);
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp)/"test.c"
    path.write_text(code)
    exe = path.with_suffix(".exe")
    subprocess.run(["gcc","-std=gnu99",str(path),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
print("PASS #31/#45 packet counts, late/missing buffer, stop, busy channel and transient reopen")
