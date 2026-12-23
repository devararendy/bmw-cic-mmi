"""Exercise the real audio setup and ACK messages with a timed mock transport."""
from pathlib import Path
import subprocess
import tempfile

src = Path(__file__).resolve().parents[1] / "src/libcicaa"
core = (src / "aa_core.c").read_text(encoding="utf-8")
audio = (src / "aa_audio.h").read_text(encoding="utf-8")
code = r"""
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <assert.h>
#define CICAA_HOST_TEST
#define AAP_AAUDIO_ON "unused"
enum { AV_SETUP_REQ, AV_SETUP_RESP, AV_START, AV_STOP, AV_MEDIA, AV_MEDIA_TS, AV_ACK };
typedef struct { void (*lg)(const char *, ...); } aa_t;
static unsigned long long clock_us=1000;
static unsigned long long mono_us(void) { return clock_us; }
static char line[512];
static void logmsg(const char *fmt, ...) {
    va_list ap; va_start(ap,fmt); vsnprintf(line,sizeof line,fmt,ap); va_end(ap);
}
static unsigned char reply[32];
static int kind,acks;
static int send_msg(aa_t *a,int ch,int flags,int id,const unsigned char *p,size_t n) {
    assert(n<=sizeof reply); memcpy(reply,p,n); kind=id;
    if(id==AV_ACK) { clock_us+=3000; ++acks; }
    return 0;
}
""" + core[core.index("typedef struct { unsigned char b[2048]"):core.index("static void pb_bytes")] + audio[:audio.index("/* v17 BT1")] + """
static int g_aac;
""" + audio[audio.index("static int audio_open"):] + r"""
int main(void) {
    aa_t a={logmsg};
    unsigned char cfg[]={8,1}, pcm[8192]={0};
    int ch;
    audio_reset();
    for(ch=4;ch<=6;ch++) {
        assert(!audio_open(&a,ch));
        assert(!audio_dispatch(&a,ch,AV_SETUP_REQ,cfg,2));
        assert(kind==AV_SETUP_RESP && reply[1]==2 && reply[2]==16);
        assert(reply[3]==(ch==6?1:4));
    }
    assert(!audio_dispatch(&a,4,AV_START,cfg,2));
    assert(!audio_dispatch(&a,4,AV_MEDIA,pcm,sizeof pcm));
    clock_us+=1100000;
    assert(!audio_dispatch(&a,4,AV_MEDIA,pcm,sizeof pcm));
    assert(acks==2 && kind==AV_ACK && reply[3]==1);
    assert(strstr(line,"pcm=16384") && strstr(line,"gap_us=1103000") && strstr(line,"ack_us=3000"));
    assert(!audio_dispatch(&a,5,AV_START,cfg,2));
    assert(!audio_dispatch(&a,5,AV_MEDIA,pcm,2048));
    clock_us+=120000;
    assert(!audio_dispatch(&a,5,AV_MEDIA,pcm,2048));
    assert(acks==4 && kind==AV_ACK && reply[3]==1);
    assert(!audio_dispatch(&a,5,AV_STOP,cfg,0));
    assert(strstr(line,"gap_us=123000") && strstr(line,"pcm=4096"));
    assert(!audio_dispatch(&a,5,AV_START,cfg,2));
    assert(!audio_dispatch(&a,5,AV_MEDIA,pcm,2048));
    assert(!audio_dispatch(&a,5,AV_STOP,cfg,0));
    assert(strstr(line,"gap_us=0") && strstr(line,"pcm=2048"));
    audio_close();
    puts("PASS music/speech window 4, system 1, ACK count and timing");
}
"""
if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "check.exe"
        subprocess.run(["gcc", "-std=c99", "-Wall", "-x", "c", "-", "-o", exe],
                       input=code.encode(), check=True)
        subprocess.run([exe], cwd=tmp, check=True)
