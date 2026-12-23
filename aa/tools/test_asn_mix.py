"""Run the actual DSP mono mixer on host PCM, including a wrapped short prompt."""
from pathlib import Path
import tempfile
import subprocess

root = Path(__file__).resolve().parents[1]
src = (root / "src/aadsp/aadsp.c").read_text()
mix = src[src.index("struct mono_mix {"):src.index("static void ring_attach")]
mix += src[src.index("static void mix_mono"):src.index("\n}", src.index("static void mix_mono")) + 2]
code = """
#include "aa_aring.h"
#include <assert.h>
#include <string.h>
#define PF 504
static unsigned char store[ARING_BYTES];
static aring_hdr *g_ring = (aring_hdr*)store;
""" + mix + """
int main(void) {
    short out[PF*2] = {0};
    unsigned char *data = aring_data(g_ring, 1);
    voice_mix.pos = ARING_CH - 2;
    g_ring->wpos[1] = ARING_CH + 2;
    g_ring->gen[1] = 1;
    data[ARING_CH-1] = 0x30;
    data[1] = 0xd0;
    out[4] = 30000;
    out[10] = -30000;
    mix_mono(out, 1, &voice_mix);
    assert(out[4] == 32767 && out[5] == 12288);
    assert(out[10] == -32768 && out[11] == -12288);
    assert(voice_mix.bytes == 4 && !sys_mix.bytes);
    memset(out, 0, sizeof out);
    mix_mono(out, 1, &voice_mix);
    assert(!out[4] && voice_mix.bytes == 4);
    return 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "mix.exe"
    subprocess.run(["gcc", "-I", root / "src/libcicaa", "-x", "c", "-", "-o", exe], input=code.encode(), check=True)
    subprocess.run([exe], check=True)
print("PASS ASN voice stereo mix, saturation, ring wrap, short prompt and no replay")
