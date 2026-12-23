"""Compile the real lifecycle helpers with simulated QNX process responses."""
from pathlib import Path
import tempfile
import subprocess

source = (Path(__file__).resolve().parents[1] / "src/plugin/AAPlugin.cpp").read_text()
def part(start, end):
    return source[source.index(start):source.index(end, source.index(start))]

code = r"""
#include <cassert>
#include <cerrno>
#include <ctime>
#define WNOHANG 64
#define P_NOWAIT 1
#define AAP_DSPLOAD "dspload"
#define AAP_DSP_IMG "img"
#define AAP_AADSP "aadsp"
#define AAP_LOGDIR "logs"
static int g_logs, g_dspaux_pid, g_dspaux_set, g_dspaux_failed;
static char g_dspaux_mode;
static volatile int g_dsp_stale;
static long now, g_dspaux_ms;
static int launches, kills, joins, sleeps, quit_at, outcome, status, join_error;
static void alog(const char*) {}
static void alog_val(const char*,int) {}
static int file_exists(const char*) { return 1; }
static long mono_ms() { return now; }
static int mock_join(int tid,void*) { assert(tid==8); ++joins; return join_error; }
static int mock_spawn(int,const char*,...) { return 100 + ++launches; }
static int mock_wait(int pid,int* st,int flags) {
    assert(flags==WNOHANG && pid>0);
    if(outcome<0){errno=-outcome; return -1;}
    if(!outcome)return 0;
    *st=status;return pid;
}
static int mock_kill(int,int) { ++kills; return 0; }
#define pthread_join mock_join
#define spawnl mock_spawn
#define waitpid mock_wait
#define kill mock_kill
#define mkdir(a,b) ((void)0)
""" + part("static int g_poll_tid", "static volatile int g_live_disp") + r"""
static void pause_mock(timespec* t,void*) {
    assert(t->tv_nsec<=50000000);
    if(++sleeps==quit_at)g_poll_quit=1;
}
#define nanosleep pause_mock
""" + part("static int g_dspaux_timed_out", "static volatile int g_dsess_reclaim") + part(
    "static int g_patch_pid", "static volatile unsigned* g_ring") + r"""
int main() {
    dspaux_start("dec2");
    now=19999; assert(dspaux_poll()==-1 && !kills);
    outcome=-EINTR; assert(dspaux_poll()==-1 && g_dspaux_pid);
    outcome=0; now=20000;
    assert(dspaux_poll()==-1 && kills==1);
    dspaux_start("aux1");
    assert(dspaux_poll()==-1 && launches==1 && kills==1);
    outcome=1;status=9;
    assert(!dspaux_poll() && !g_dspaux_pid && g_dspaux_failed && !g_dspaux_set);
    dspaux_start("dec2");status=0;
    assert(!dspaux_poll() && g_dspaux_set);
    dspaux_start("aux1");assert(!dspaux_poll() && !g_dspaux_set);
    launches=0;outcome=0;quit_at=1;
    assert(!dsp_patch_ensure() && launches==1 && sleeps==1);
    g_poll_quit=0;
    assert(!dsp_patch_ensure() && launches==1);
    outcome=1;assert(dsp_patch_ensure() && launches==2 && !g_patch_pid);
    /* stuck DSP: one "reboot" spawn, cleared; a failed reboot falls through to linked + on */
    g_dsp_stale=1;assert(dsp_patch_ensure() && launches==3 && !g_dsp_stale);
    g_dsp_stale=1;status=5<<8;assert(!dsp_patch_ensure() && launches==6 && !g_dsp_stale);
    status=0;
    g_patch_pid=120;outcome=0;quit_at=2;
    assert(patch_wait(400)==-1 && g_poll_quit && sleeps==2);
    g_poll_tid=8;g_poll_joinable=1;join_error=1;
    assert(!poll_join() && g_poll_joinable);
    join_error=0;
    assert(poll_join() && !g_poll_joinable && poll_join() && joins==2);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/"lifecycle.exe"
    subprocess.run(["g++","-std=c++11","-x","c++","-","-o",str(exe)],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print("PASS nonblocking AUX timeout, single child, DSP cancellation, poll join")
