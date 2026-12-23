"""Run the production video credit logic against a simulated monotonic clock and DSP."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
src = (root / "src/libcicaa/aa_core.c").read_text(encoding="utf-8")
start = src.index("#define VACK_MAX ")
end = src.index("/* v47: force", start)
rx = src.index("    {\n        unsigned long long now = mono_us();", end)
code = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef struct { int vsession; void (*lg)(const char*, ...); } aa_t;
typedef struct { unsigned char b[16]; int n; } pb_t;
static unsigned long long tick;
static int backlog, credits;
static int av_native_backlog(void) { return backlog; }
static unsigned long long mono_us(void) { return tick; }
static void log_stub(const char *msg, ...) {}
#define pb_u(...) ((void)0)
#define send_msg(...) (++credits, 0)
""" + src[start:end].replace("/mnt/hbdebug/aap/maxfps.txt", "maxfps.txt") + """
static int receive(aa_t *a) {
""" + src[rx:src.index("    /* v47 LIVE1", rx)] + r"""
    return 0;
}
int main(void) {
    aa_t aa = { 1, log_stub }, *a = &aa;
    int i;
    FILE *f;
    tick = 900000000000ULL;
    vack_init(a);
    assert(g_vack_period == 40000);
    receive(a);
    assert(credits == 1 && vack_wait_ms() == 5);
    for (i=1; i<=250; i++) {
        unsigned long long due = 900000000000ULL + i*40000ULL;
        receive(a);
        assert(vack_wait_ms() == 5);
        tick = due-4100; assert(vack_wait_ms() == 5);
        tick = due-2000; assert(vack_wait_ms() == 2);
        tick = due-1; assert(vack_wait_ms() == 1); vack_poll(a);
        assert(credits == i);
        tick = due+(i%6)*1000; vack_poll(a);
        assert(credits == i+1 && g_vack_due == due+40000);
    }
    backlog = 2; receive(a);
    tick += 45000; vack_poll(a);
    assert(credits == 251 && vack_wait_ms() == 5);
    backlog = 1; vack_poll(a);
    assert(credits == 252);
    backlog = 3; receive(a);
    tick += 59999; assert(vack_wait_ms() == 1); vack_poll(a);
    assert(credits == 252);
    tick++; vack_poll(a);
    assert(credits == 253 && g_vack_forced == 1 && g_vack_due == tick+40000);
    backlog = 0; tick += 500000; receive(a);
    assert(credits == 254 && g_vack_due == tick+40000);
    receive(a);
    f = fopen("maxfps.txt", "w"); assert(f); fputs("0",f); fclose(f);
    vack_init(a);
    assert(!g_vack_pend && !g_vack_forced && !g_vack_period);
    receive(a); receive(a);
    assert(credits == 256);
    backlog = 2; receive(a);
    assert(credits == 256);
    backlog = 1; vack_poll(a);
    assert(credits == 257);
    return 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "vack.exe"
    subprocess.run(["gcc", "-Wall", "-Werror", "-x", "c", "-", "-o", exe],
                   input=code.encode(), check=True)
    subprocess.run([exe], cwd=tmp, check=True)
print("PASS video ACK clock, backlog, stall, timeout, reconnect and uncapped mode")
