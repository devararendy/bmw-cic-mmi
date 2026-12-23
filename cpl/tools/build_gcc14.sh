#!/bin/bash
# Compile CarPlay's five binaries with the self-built GCC 14 SH-4 toolchain instead of QNX Momentics.
#   cpl/tools/build_gcc14.sh [out dir]      (default cpl/out/gcc14)   TOOLCHAIN=/other/install
# It gives cpl/tools/build.py the Momentics names it expects and calls its build functions; build.py is unchanged.
# And Android Auto's HMI library aa/libaahmi.so (aa/src/plugin), with aa/tools/build.py's own function: make_test_stick.sh
# and make_release.sh put it in place of release 1.1.3's, for the fixes taken from upstream's 1.1.4.
# And the install menu instmenu (com/instmenu); it shows MENU_VERSION (default: today, YYYY.MM.DD). ONLY=aa or ONLY=menu: just that part.
# Only the binaries: no USB stick is made (that also needs the DSP blobs and the icons).
set -euo pipefail
CPL=$(cd "$(dirname "$0")/.." && pwd); OUT=${1:-$CPL/out/gcc14}; mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
TC=${TOOLCHAIN:-$HOME/toolchain-sh4-qnx/install}; T=sh-unknown-nto-qnx6.3.0
[ -x "$TC/bin/$T-gcc" ] || { echo "no $TC/bin/$T-gcc (set TOOLCHAIN)" >&2; exit 1; }
H=$OUT/momentics/host; G=$H/usr/lib/gcc-lib/$T/3.3.5/pic; L=$OUT/momentics/target/shle/lib; mkdir -p "$H/usr/bin" "$G" "$L"
for n in gcc-3.3.5:gcc g++-3.3.5:g++ as:as ar:ar strip:strip; do ln -sf "$TC/bin/$T-${n#*:}" "$H/usr/bin/ntosh-${n%%:*}"; done
ln -sf "$TC/$T/lib/libc.so.2" "$L/libc.so.2"
# build.py links CPPlugin.so with ld itself, without the page size gcc passes on. This ld's own default is 128 bytes, and
# the CIC cannot map such a file: HmiMain then starts without the plugin (seen in the car, 2026-12-22).
rm -f "$H/usr/bin/ntosh-ld"
printf '#!/bin/sh\nexec "%s" -z max-page-size=0x1000 -z common-page-size=0x1000 "$@"\n' "$TC/bin/$T-ld" > "$H/usr/bin/ntosh-ld"
chmod +x "$H/usr/bin/ntosh-ld"
# GCC 14 calls _movmem_i4.o what GCC 3.3.5 called _movstr_i4.o; it carries both sets of names.
A=$("$TC/bin/$T-gcc" -print-libgcc-file-name); D=$(mktemp -d); trap 'rm -rf "$D"' EXIT; cp "$A" "$D/libgcc.a"
(cd "$D" && "$TC/bin/$T-ar" x libgcc.a _movmem_i4.o && mv _movmem_i4.o _movstr_i4.o &&
  "$TC/bin/$T-ar" q libgcc.a _movstr_i4.o && "$TC/bin/$T-ar" d libgcc.a _movmem_i4.o); mv "$D/libgcc.a" "$G/libgcc.a"
export NM=$TC/bin/$T-nm QNX_HOST=$H QNX_TARGET=$OUT/momentics/target
python3 -B - "$CPL" "$OUT" <<'PY'
import importlib.util, os, struct, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
cpl, out = Path(sys.argv[1]), Path(sys.argv[2])
spec = importlib.util.spec_from_file_location('build', cpl / 'tools/build.py')
b = importlib.util.module_from_spec(spec); spec.loader.exec_module(b)


def compile_all(t, srcs, obj, flags, deps=()):
    """build.py's, in parallel and always from scratch; reports every file that fails."""
    obj.mkdir(parents=True, exist_ok=True)
    objs = [obj / (f.parent.name + '_' + f.stem + '.o') for f in srcs]
    def one(a):
        try:
            t.run('ntosh-gcc-3.3.5', flags + ['-c', b.rel(a[0]), '-o', a[1]])
        except SystemExit as e:
            return str(e)
    with ThreadPoolExecutor(int(os.environ.get('JOBS', 6))) as p:
        bad = [e for e in p.map(one, zip(srcs, objs)) if e]
    if bad:
        raise SystemExit('\n'.join(bad))
    return objs


def check_pages(f):
    """The CIC maps 4 KiB pages: every PT_LOAD must be aligned to them and none may share a page with the one before."""
    d = f.read_bytes()
    off, n = struct.unpack_from('<I', d, 28)[0], struct.unpack_from('<H', d, 44)[0]
    end = 0
    for t, o, v, _, fs, ms, _, al in (struct.unpack_from('<8I', d, off + 32 * i) for i in range(n)):
        if t != 1:
            continue
        if al != 0x1000 or (o - v) % 0x1000 or v < end:
            raise SystemExit(f'{f.name}: segment at 0x{v:x} (file 0x{o:x}, align 0x{al:x}) cannot be mapped on the CIC')
        end = (v + ms + 0xfff) & ~0xfff


b.compile_all = compile_all


def build_android(t, out):
    """CPAndroid.so, the menu entry Android Screen: with build.py's own function for CPPlugin.so (same flags, stubs, checks)."""
    class One(b.Tool):
        def run(self, tool, args, **k):
            return super().run(tool, [str(x).replace('CPPlugin', 'CPAndroid') if 'CPPlugin' in str(x) else x for x in args], **k)
    keep = b.check_no_imported_sfuncs
    b.check_no_imported_sfuncs = lambda f: None   # it looks at the path it is given: checked below under the real name
    try:
        b.build_plugin(One(), out)
    finally:
        b.check_no_imported_sfuncs = keep
    keep(out / 'CPAndroid.so')
    return out / 'CPAndroid.so'


t = b.Tool()
only = os.environ.get('ONLY')
for f in () if only else (
          b.build_libcicplay(t, out, b.AA / 'third_party/mbedtls'), b.build_plugin(t, out), build_android(t, out), b.build_auxsrc(t, out),
          b.build_cicaalive(t, out), b.build_dspload(t, out)):
    check_pages(f)
    print(f'{f.stat().st_size:9d}  {f}')

aa = importlib.util.spec_from_file_location('aabuild', cpl.parent / 'aa/tools/build.py')
a = importlib.util.module_from_spec(aa); aa.loader.exec_module(a)
tmp = out / 'aa/build'; tmp.mkdir(parents=True, exist_ok=True)
# Not in this toolchain's headers; the values are those in release 1.1.3's own libaahmi.so (its calls at 0x1186a, 0x11eaa).
(tmp / 'compat.h').write_text('#define _NTO_TCTL_IO 1\n#define SCHED_FIFO 1\nint ThreadCtl(int, void *);\n')

if only != 'aa':   # the install menu: an executable, libgf and the layer manager client are stubs of what the car has
    import re, time
    ver = os.environ.get('MENU_VERSION') or time.strftime('%Y.%m.%d')
    if not re.fullmatch(r'\d{4}\.\d{1,2}\.\d{1,2}', ver):
        raise SystemExit(f'MENU_VERSION {ver!r} is not a date YYYY.MM.DD')
    m = out / 'menu'; m.mkdir(exist_ok=True); src = cpl.parent / 'com/instmenu/src'
    code = (src / 'instmenu.c').read_text()
    gf = a.stub_lib(t, m, 'libgf.so.1', set(re.findall(r'^extern .*?\b(gf_\w+)\(', code, re.M)))
    lm = a.stub_lib(t, m, 'libproject_qnxapp_collect_srvlayermanager_client.so', set(re.findall(r'^extern .*?\b(lmgr\w+)\(', code, re.M)))
    t.run('ntosh-gcc-3.3.5', ['-m4', '-ml', '-std=gnu99', '-D_QNX_SOURCE', '-Os', '-Wall', '-fno-strict-aliasing', '-fwrapv',
                              f'-DIM_VERSION="{ver}"', '-I' + str(src), '-I' + str(cpl / 'src/plugin'), '-c', src / 'instmenu.c', '-o', m / 'instmenu.o'])
    f = out / 'instmenu'
    t.run('ntosh-gcc-3.3.5', ['-m4', '-ml', m / 'instmenu.o', lm, gf, '-o', f]); t.run('ntosh-strip', [f]); check_pages(f)
    print(f'{f.stat().st_size:9d}  {f}')
if only == 'menu':
    raise SystemExit

class AaTool(a.Tool):
    def run(self, tool, args, quiet=False):
        pre = ['-include', tmp / 'compat.h'] if tool == 'ntosh-gcc-3.3.5' else []
        if tool.startswith('ntosh-g'):   # written for GCC 3.3.5: no optimisations built on what the C standard leaves open
            pre += ['-fno-strict-aliasing', '-fwrapv', '-fno-delete-null-pointer-checks']
        if tool == 'ntosh-ld' and tmp / 'libaahmi.so' in args:
            args = [libc if str(x).endswith('/lib/libc.so.2') else x for x in args]
        return super().run(tool, pre + args, quiet)
at = AaTool(); (tmp / 'libc').mkdir(exist_ok=True)
# This toolchain's libc.so.2 lacks ThreadCtl, which the CIC's has: linked against a stub with it and that one's names.
nm = os.popen(f"'{os.environ['NM']}' -D --defined-only '{at.target}/shle/lib/libc.so.2'").read()
libc = a.stub_lib(at, tmp / 'libc', 'libc.so.2', {l.split()[-1].split('@')[0] for l in nm.splitlines()} | {'ThreadCtl'})
a.build_plugin(at, tmp)
f = out / 'aa/libaahmi.so'; a.package_binary(at, tmp / 'libaahmi.so', f); check_pages(f)
(out / 'aa/texts.bin').write_bytes((tmp / 'texts.bin').read_bytes())
print(f'{f.stat().st_size:9d}  {f}')
PY
