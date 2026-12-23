"""Host checks for AA music startup and navigation device recovery counters."""
from pathlib import Path
import tempfile
import subprocess

root = Path(__file__).resolve().parents[1] / "src"
mic = (root / "libcicaa/aa_mic.h").read_text()
dsp = (root / "aadsp/aadsp.c").read_text()
assert dsp.index("ring_attach();", dsp.index("set_prio(13);")) < dsp.index("restart:",dsp.index("set_prio(13);"))
code = r"""
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include "aa_aring.h"
typedef int snd_pcm_t;
enum { SND_PCM_CHANNEL_PLAYBACK, SND_PCM_STATUS_READY, SND_PCM_STATUS_UNDERRUN };
static int status, calls;
static int snd_pcm_plugin_write(int *h, const unsigned char *p, int n) { return calls++ ? n : 0; }
static int pcm_status(int *h, int ch) { return status; }
static int snd_pcm_plugin_prepare(int *h, int ch) { return 0; }
static void pcm_wait(int fd, int cap, int ms) {}
""" + mic[mic.index("static int pcm_write_all"):mic.index("/* play out what")] + r"""
#define RING_FRAMES (ARING_CH/4u)
#define PF 504u
#define RATE 48000u
#define lg(...) ((void)0)
static aring_hdr ring, *g_ring;
static unsigned g_rpos, g_gen;
static void ring_attach(void) {
    g_ring=&ring;
    g_rpos=ring.wpos[0]; g_gen=ring.gen[0];
}
""" + dsp[dsp.index("static struct {\n    unsigned target"):dsp.index("static void drop(unsigned n)")] + r"""
int main(void) {
    int ready=0,under=0;
    unsigned char pcm[] = {99, 0,0, 0xff,0xff, 0xff,0x7f, 0,0x80};
    assert(aring_peak(pcm+1, 3)==0);
    assert(aring_peak(pcm+1, 4)==1);
    assert(aring_peak(pcm+1, 6)==32767);
    assert(aring_peak(pcm+1, 8)==32768);
    unsigned char buf[1022]={0};
    status=SND_PCM_STATUS_READY;
    assert(!pcm_write_all(NULL,0,buf,sizeof buf,&under,&ready));
    assert(!under && ready==1);
    calls=0; status=SND_PCM_STATUS_UNDERRUN;
    assert(!pcm_write_all(NULL,0,buf,sizeof buf,&under,&ready));
    assert(under==1 && ready==1);
    F.target=ms_fr(600);
    ring.active[0]=1; ring.gen[0]=1; ring.wpos[0]=425984u;
    ring_attach();
    assert(level_now()==0);
    ring.wpos[0]+=15*8192;
    assert(level_now()==30720 && level_now()>=F.target);
    ++ring.gen[0]; assert(level_now()==0);
    ring.wpos[0]+=ARING_CH+8192; assert(level_now()==F.target && F.trims==1);
    ring.active[0]=0; assert(level_now()==0);
    puts("PASS startup queue, stream reset, overflow and READY vs UNDERRUN");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'audio.exe'
    subprocess.run(['gcc', '-std=gnu99', '-I',root/'libcicaa','-x','c','-','-o',exe],input=code.encode(),check=True)
    subprocess.run([exe],check=True)
