"""tui_key_scan_appmgr_at: getInstance()->vtable[+disp]() found for 0x18 (standard) and 0x20 (B0909-500-0920E)."""
from pathlib import Path
import subprocess
import tempfile

hdr = Path(__file__).resolve().parents[1] / "src/plugin/tui_key_scan.h"
code = r"""
#include <cassert>
#include <cstring>
#include "%s"
/* SH4, little endian, at vaddr 0x08100000:
 *   0: mov.l @(lit,PC), r1     d1xx
 *   2: jsr @r1                 410b
 *   4: nop (delay)             0009
 *   6: mov.l @r0, r2           6202
 *   8: mov.l @(disp, r2), r3   53 2x
 *   a: jsr @r3                 430b
 *   c: mov r0, r4 (delay)      6403
 *   e: rts                     000b
 *  10: nop                     0009
 *  12: (pad)
 *  14: literal 0x08123456                                          */
static void build(unsigned char* c, unsigned disp) {
    unsigned short ops[] = {0xd104, 0x410b, 0x0009, 0x6202, (unsigned short)(0x5320 | (disp >> 2)), 0x430b, 0x6403,
                            0x000b, 0x0009, 0x0009};
    memset(c, 0, 2048);
    for (unsigned i = 0; i < sizeof ops / sizeof ops[0]; ++i) { c[2 * i] = ops[i] & 0xff; c[2 * i + 1] = ops[i] >> 8; }
    c[0x14] = 0x56; c[0x15] = 0x34; c[0x16] = 0x12; c[0x17] = 0x08;
}
int main() {
    static unsigned char c[2048];
    unsigned long f = 0;
    build(c, 0x18);
    assert(tui_key_scan_appmgr(c, sizeof c, 0x08100000UL, &f) == TUI_SCAN_OK && f == 0x08123456UL);
    assert(tui_key_scan_appmgr_at(c, sizeof c, 0x08100000UL, &f, 0x20) == TUI_SCAN_NO_APPMGR && !f);
    build(c, 0x20);
    assert(tui_key_scan_appmgr(c, sizeof c, 0x08100000UL, &f) == TUI_SCAN_NO_APPMGR);
    assert(tui_key_scan_appmgr_at(c, sizeof c, 0x08100000UL, &f, 0x20) == TUI_SCAN_OK && f == 0x08123456UL);
}
""" % hdr.as_posix()
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / "scan.cpp"
    path.write_text(code)
    exe = path.with_suffix(".exe")
    subprocess.run(["g++", "-std=c++98", str(path), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("tui_key_scan: getActiveApp at +0x18 and +0x20 (B0909) found, the other displacement refused")
