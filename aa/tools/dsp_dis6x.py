"""Disassemble a region of the BMW DM642 DSP image with TI dis6x (C64x, absolute addresses).

    python tools/dsp_dis6x.py <hexaddr> <hexlen> [image]

The image is the TI boot-table file (dvd_dm642.bin); default: env DSPIMG.
Needs the TI C6000 code generation tools (asm6x, lnk6x, dis6x): env C6X_BIN,
default C:/Users/<you>/Downloads/c6000_7.4.24/bin. The region is wrapped as .word data in a
COFF object linked at its own address, then disassembled with --data_as_text.
"""
import os, struct, subprocess, sys, tempfile
from pathlib import Path

BIN = Path(os.environ.get('C6X_BIN', Path.home() / 'Downloads/c6000_7.4.24/bin'))


def sections(raw):
    be = lambda o: struct.unpack_from('>I', raw, o)[0]
    o, out = 4, []
    while o + 8 <= len(raw):
        n, a = be(o), be(o + 4)
        if n == 0:
            break
        out.append((a, n, o + 8))
        o += 8 + ((n + 3) & ~3)
    return out


def read(raw, addr, n):
    for a, size, f in sections(raw):
        if a <= addr and addr + n <= a + size:
            words = raw[f + (addr - a): f + (addr - a) + n]
            return b''.join(words[i:i + 4][::-1] for i in range(0, len(words), 4))
    raise SystemExit(f'0x{addr:x}+0x{n:x} not inside one section of the image')


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    addr, n = int(sys.argv[1], 16) & ~3, (int(sys.argv[2], 16) + 3) & ~3
    img = sys.argv[3] if len(sys.argv) > 3 else os.environ.get('DSPIMG')
    if not img:
        raise SystemExit('give the image path or set DSPIMG')
    data = read(Path(img).read_bytes(), addr, n)
    with tempfile.TemporaryDirectory() as d:
        d = Path(d)
        (d / 'r.asm').write_text('\t.text\n' + ''.join(
            '\t.word 0%08xh\n' % w for w in struct.unpack(f'<{n // 4}I', data)))
        (d / 'r.cmd').write_text(f'-a\n-r\n-o r.out\nr.obj\nSECTIONS {{ .text: > 0x{addr:x} }}\n')
        run = lambda *a: subprocess.run([str(BIN / a[0])] + list(a[1:]), cwd=d, check=True,
                                        capture_output=True, text=True)
        run('asm6x', '-mv6400', '--abi=coffabi', 'r.asm', 'r.obj')
        run('lnk6x', '--abi=coffabi', 'r.cmd')
        out = run('dis6x', '-q', '-i', '-e', 'r.out').stdout.splitlines()
    print('\n'.join(l for l in out if l[:2].strip() and l[8:11] == '   '))


if __name__ == '__main__':
    main()
