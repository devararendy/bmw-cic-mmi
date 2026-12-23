"""Run production AAP reader and video PTS limiter with mock transport/TLS/DSP."""
from pathlib import Path
import subprocess
import tempfile

src = Path(__file__).resolve().parents[1] / "src"


def section(file, start, end):
    text = (src / file).read_text(encoding="utf-8")
    i = text.index(start)
    return text[i:text.index(end, i)]


core = "libcicaa/aa_core.c"
code = r"""
#include <stdio.h>
#include <stdint.h>
#include <assert.h>
#include <stdlib.h>
#include <string.h>
typedef struct { void *ctx; int (*recv)(void *, unsigned char *, int, int); } aa_transport_t;
typedef void (*aa_log_fn)(const char *, ...);
typedef int mbedtls_ssl_context;
#define MBEDTLS_ERR_SSL_WANT_READ -1
""" + section(core, "enum { CH_CONTROL", "static aa_t g_aa;") + r"""
static int g_aa_stale_frames;
static unsigned long long tick;
static unsigned long long mono_us(void) { return tick; }
static int partial(void *ctx, unsigned char *b, int n, int ms) {
    assert(ms == (tick == 0 ? 5 : 2));
    tick += 3100;
    *b=0;
    return 1;
}
static void quiet(const char *fmt, ...) {}
""" + section(core, "static int bio_recv(", "/* ---------------- frame I/O") + r"""
static aa_t a;
static int mbedtls_ssl_read(int *ssl, unsigned char *p, size_t cap) {
    return bio_recv(&a,p,cap>1024?1024:cap);
}
static void mbedtls_strerror(int r, char *s, size_t n) { *s=0; }
""" + section(core, "static int read_msg(", "static int verify_any") + r"""
static struct { volatile uint32_t *mbx; uint32_t session; } cpr;
static unsigned long g_pts_clamped;
""" + section("cicaalive/cpr.inc", "static int cpr_clock(", "/* pictures the DSP skipped") + section(
    "cicaalive/live.inc", "typedef struct { uint32_t session, ref;", "static int live_once("
) + r"""
static void frame(int ch, int fl, size_t n, unsigned char value) {
    size_t hdr=(fl&3)==F_FIRST ? 8:4;
    unsigned char *p=a.rx+a.rxn;
    assert(n<=65535 && a.rxn+hdr+n<=RXCAP);
    p[0]=ch; p[1]=fl; p[2]=n>>8; p[3]=n;
    memset(p+hdr,value,n); a.rxn+=hdr+n;
}
int main(void) {
    int ssl=1, i;
    uint32_t mb[80]={0}, *k=mb+40;
    pts_limit lim={0};
    aa_transport_t transport={0,partial};
    a.lg=quiet;
    a.t=&transport;
    assert(read_msg(&a,5)==0 && a.rxn==2 && tick==6200);
    a.rxn=0;
    frame(3,9,10,'s');
    assert(read_msg(&a,0)==0 && g_aa_stale_frames==1 && !a.pending);
    a.ssl=&ssl;
    frame(3,9,16000,'L'); frame(3,8,16000,'M'); frame(3,10,16000,'N');
    assert(read_msg(&a,5)==2 && !a.tin_view && a.pending==1);
    assert(read_msg(&a,5)==2 && !a.tin_view && a.pending==1);
    assert(read_msg(&a,5)==1 && !a.tin_view && !a.pending && a.msgn==48000);
    for(i=0;i<48000;i++) assert(a.msg[i]=='L'+i/16000);
    tin_push(&a,(const unsigned char *)"xy",2);
    frame(4,11,3,'z');
    assert(read_msg(&a,5)==1 && a.msgn==5 && !memcmp(a.msg,"xyzzz",5));
    frame(3,9,16000,'A');
    assert(read_msg(&a,0)==0);
    frame(4,11,4096,'P');
    frame(5,9,60,'S');
    frame(3,8,16000,'B');
    frame(0,11,2,'Q');
    frame(5,10,50,'T');
    frame(3,10,1825,'C');
    assert(read_msg(&a,0)==1 && a.msg_ch==4 && a.msgn==4096);
    for(i=0;i<4096;i++) assert(a.msg[i]=='P');
    assert(read_msg(&a,0)==1 && a.msg_ch==0 && a.msgn==2 && a.msg[0]=='Q');
    assert(read_msg(&a,0)==1 && a.msg_ch==5 && a.msgn==110 && a.msg[59]=='S' && a.msg[60]=='T');
    assert(read_msg(&a,0)==1 && a.msg_ch==3 && a.msgn==33825 && !a.pending);
    for(i=0;i<33825;i++) assert(a.msg[i]==(i<16000?'A':i<32000?'B':'C'));
    assert(a.interleaved>0);
    frame(3,10,1,'X');
    assert(read_msg(&a,0)==-2); a.rxn=0; /* fatal frame remains unconsumed */
    for(i=0;i<2;i++) {
        int j;
        for(j=0;j<8;j++) {
            frame(3,j?8:9,32768,1);
            assert(read_msg(&a,0)==0);
        }
        frame(3,10,i,1);
        assert(read_msg(&a,0)==(i?-2:1));
    }
    for(i=0;i<256;i++) free(a.frag[i].data);
    cpr.mbx=mb; cpr.session=k[14]=1; k[0]=0x44435043; k[1]=2; k[5]=1080000;
    assert(limit_video_pts(&lim,30000000,40000)==24040000);
    k[1]=3; k[5]=0xffffffffu;
    assert(limit_video_pts(&lim,30040000,40000)==24040000 && lim.fallback==1);
    k[1]=4; k[5]=1083600;
    assert(limit_video_pts(&lim,30080000,40000)==24120000);
    assert(limit_video_pts(&lim,20000000,40000)==20000000);
    cpr.session++;
    assert(limit_video_pts(&lim,30120000,40000)==30120000);
    puts("PASS interleaving, timeouts, stale/orphan frames, bounds, clock fallback and reset");
}
"""

if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "check.exe"
        subprocess.run(["gcc", "-std=c99", "-Wall", "-Werror", "-x", "c", "-", "-o", exe],
                       input=code.encode(), check=True)
        subprocess.run([exe], check=True)
