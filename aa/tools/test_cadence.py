"""Exercise the DSP output cadence counters with exact and jittery clocks."""
from pathlib import Path
import tempfile
import subprocess

text = (Path(__file__).resolve().parents[1] / 'src/cicaalive/carmine.inc').read_text()
code = '#include <stdint.h>\n#include <assert.h>\n' + text[text.index('/* Picture cadence'):text.index('/* DSP status follower')] + """
int main(void) {
    cm_cadence_t c={0};
    unsigned i;
    for(i=0;i<=25;++i) cm_picture(&c,1000ULL+40000ULL*i);
    assert(c.windows==1 && !c.slow && !c.over40 && c.maxgap==40000);
    cm_picture(&c,1051000);
    assert(c.windows==2 && c.slow==1 && c.over40==1 && c.maxgap==50000);
    cm_window_reset(&c);
    cm_picture(&c,1081000);
    assert(c.windows==1 && c.slow==0 && !c.over40 && c.maxgap==30000);
    cm_picture(&c,1181000);
    assert(c.slow==1 && c.maxgap==100000);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'cadence.exe'
    subprocess.run(['gcc', '-Wall', '-Werror', '-x', 'c', '-', '-o', exe], input=code.encode(), check=True)
    subprocess.run([exe], check=True)
    print('PASS 25 fps, late frame, rolling recovery and report boundary')
