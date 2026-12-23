"""Exercise the plugin's actual flip statistics including timestamp wraparound."""
from pathlib import Path
import tempfile
import subprocess

source = (Path(__file__).resolve().parents[1] / 'src/plugin/l1/aa_l1.c').read_text(encoding="utf-8")
code = """
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include <pthread.h>
#include <time.h>
static int aal1_logs=1, logs;
#define LOGI(...) (++logs)
""" + source[source.index('/* Monotonic low word'):source.index('static void *flip_main')] + """
int main(void) {
    flip_stats_t s = {0};
    uint32_t t = 0xfffffff0u;
    unsigned i;
    flip_note(&s,t,t-16000,8000,1);
    for (i=0;i<125;i++) {
        t += i==0 ? 24000 : i==120 ? 45000 : i==121 ? 50000 : i==122 ? 60000 : i==124 ? 61000 : 40000;
        flip_note(&s,t,t-16000,8000,i+2);
    }
    assert(report_seq==126 && report_stats.n==125);
    assert(report_stats.over45==3 && report_stats.over50==2 && report_stats.over60==1);
    assert(flip_pct(&report_stats,50)==40 && flip_pct(&report_stats,95)==40 && flip_pct(&report_stats,99)==60);
    assert(report_stats.ready_sum==125*16000 && report_stats.wait_sum==125*8000);
    assert(logs==0);
    flip_report(); flip_report(); assert(logs==2);
    flip_note(&s,t+120000,0,500,127);
    assert(s.n==1 && !s.tagged && s.maxgap==120000 && flip_pct(&s,99)==101);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'flip.exe'
    subprocess.run(['gcc', '-pthread', '-x', 'c', '-', '-o', exe], input=code.encode(), check=True)
    subprocess.run([exe], check=True)
print('PASS flip windows, percentiles, strict thresholds, wrap, deferred logging')
