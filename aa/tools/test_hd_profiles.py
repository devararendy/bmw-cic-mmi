"""Exercise the actual DSP word patcher on temporary C13 and C1A copies.

Usage: python tools/test_hd_profiles.py C13.bin C1A.bin
"""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def compile_host(exe):
    source = (ROOT / 'src/dspload/dspload.c').read_text(encoding='utf-8')
    code = r"""
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#ifdef _WIN32
#include <io.h>
#define fsync _commit
#define O_RDWR_BIN (O_RDWR | O_BINARY)
#else
#define O_RDWR_BIN O_RDWR
#endif
"""
    code += source[source.index('struct Word {'):source.index('static int dsp_reboot')]
    code += source[source.index('static long read_full'):source.index('static int linked')].replace(
        'open(path, O_RDWR)', 'open(path, O_RDWR_BIN)')
    code += """
int main(int argc, char **argv) {
    if (argc != 3) return 99;
    if (!strcmp(argv[2], "words")) return words_file(argv[1]);
    return hdwords_file(argv[1], argv[2]);
}
"""
    subprocess.run(['gcc', '-std=gnu99', '-x', 'c', '-', '-o', exe],
                   input=code.encode(), check=True)


def check(exe, image, model, off, size):
    tmp = exe.parent / 'copy.bin'
    original = image.read_bytes()
    assert len(original) == size
    tmp.write_bytes(original + b'blob-trailer')
    subprocess.run([exe, tmp, 'words'], check=True)
    sd = tmp.read_bytes()
    assert sd[off+12:off+16] == bytes.fromhex('0301202a')
    hd = bytearray(sd)
    hd[off:off+4] = bytes.fromhex('02028029')
    hd[off+12:off+16] = bytes.fromhex('0301682a')

    def attempt(before, profile, expected_rc, after):
        tmp.write_bytes(before)
        result = subprocess.run([exe, tmp, profile])
        assert result.returncode == expected_rc and tmp.read_bytes() == after

    attempt(sd, model, 0, hd)
    attempt(hd, model, 0, hd)
    wide = bytearray(sd)
    wide[off:off+4] = hd[off:off+4]
    attempt(wide, model, 0, hd)
    attempt(sd, 'C1A' if model == 'C13' else 'C13', 1, sd)
    for pos in (0, 4, 8, 12):
        bad = bytearray(sd)
        bad[off+pos] ^= 0xff
        attempt(bad, model, 1, bad)
    short = sd[:off+14]
    attempt(short, model, 1, short)
    assert image.read_bytes() == original
    print(model, 'PASS')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        exe = Path(folder) / 'hdwords.exe'
        compile_host(exe)
        check(exe, Path(sys.argv[1]), 'C13', 0x0996f8, 2356132)
        check(exe, Path(sys.argv[2]), 'C1A', 0x094518, 2363004)
