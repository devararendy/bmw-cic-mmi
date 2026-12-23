"""Connect while another plugin is connected: cpl_hmi.cpp's other_session() and AAPlugin.cpp's other_plugin_live(), over
real shared memory. A ring without a reader, or whose reader was killed, must never block Connect."""
import subprocess, tempfile
from pathlib import Path
R = Path(__file__).resolve().parents[3]
def fn(f, head):
    s = (R / f).read_text(); i = s.index(head); return s[i:s.index('\n}\n', i) + 3]
H, A = 'cpl/src/plugin/cpl_hmi.cpp', 'aa/src/plugin/AAPlugin.cpp'
body = fn(H, 'static int ring_reader(') + fn(H, 'static int other_session(') + fn(A, 'static int other_plugin_live(')
code = r'''
#include <cassert>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#define CPL_LIVE_MAGIC 0x4c495631u
#define CPL_AA_LIVE_RING "/cicaa_live"
#define MODEL_STATUS 0
#define CPL_MSG_AA_BUSY "aa"
#define CPL_MSG_AND_BUSY "own"
static std::string said; static void ui(void*, int, const char* t) { said = t; } static void clog(const char*) {} static void clog_val(const char*, int) {}
static int g_dsp_pid, g_cp_polling, g_and_session; static int (*g_cp_busy)();
''' + body.replace('0x100 /* QNX PROT_READ */', 'PROT_READ') + r'''
static void ring(const char* n, unsigned magic, int pid) {
    shm_unlink(n); int fd = shm_open(n, O_RDWR | O_CREAT, 0600); assert(fd >= 0 && !ftruncate(fd, 4096));
    unsigned* h = (unsigned*)mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); h[0] = magic; h[4] = pid; munmap(h, 4096); close(fd);
}
static int blocked(int android) { said = ""; return other_session(0, android); }
int main() {
    const char *aa = "/cicaa_live", *cp = "/cpl_live"; shm_unlink(aa); shm_unlink(cp);
    int dead = fork(); if (!dead) _exit(0); waitpid(dead, 0, 0);
    assert(!blocked(0) && !blocked(1) && !other_plugin_live());            /* no ring */
    int free_[] = {0, dead};
    for (int i = 0; i < 2; ++i) { ring(aa, CPL_LIVE_MAGIC, free_[i]); ring(cp, CPL_LIVE_MAGIC, free_[i]); assert(!blocked(0) && !blocked(1) && !other_plugin_live()); }
    ring(aa, 1, getpid()); ring(cp, 1, getpid()); assert(!blocked(1) && !other_plugin_live());
    ring(aa, CPL_LIVE_MAGIC, getpid()); assert(blocked(0) && said == "aa" && blocked(1) && said == "aa" && !other_plugin_live());
    shm_unlink(aa); ring(cp, CPL_LIVE_MAGIC, getpid()); assert(!blocked(1) && other_plugin_live() == getpid());
    g_cp_polling = 1; g_and_session = 0; assert(blocked(1) && said == "own" && !blocked(0));   /* ours: as before */
    shm_unlink(cp);
}
'''
with tempfile.TemporaryDirectory() as t:
    (Path(t) / 'a.cpp').write_text(code)
    subprocess.run(['g++', '-std=c++11', '-w', t + '/a.cpp', '-o', t + '/a'], check=True); subprocess.run([t + '/a'], check=True)
print('PASS one session: refused both ways with a text; no ring, no reader or a killed one never blocks')
