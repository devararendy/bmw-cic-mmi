#!/bin/bash
# Two USB stick folders for testing binaries of build_gcc14.sh on a CIC that already has CarPlay:
#   SCRCPY_SERVER=<scrcpy-server-v5.1> cpl/tools/make_test_stick.sh <unpacked cic_install-* release> [binaries, default cpl/out/gcc14-android] [out, default cpl/out]
#   <out>/stick-recovery  removes CarPlay completely, no menu (the CIC runs it by itself)
#   <out>/stick-test      the release's install-menu stick with our libcicplay.so, CPPlugin.so/.xml, install.sh,
#                         android.txt and scrcpy's server. The DSP decoder and the helper programs stay the release's.
# The test stick carries no name, drive side, button, frame rate or auto-open setting and no MFi identity: the CIC keeps
# its own. (nosvs.on is the exception: install.sh always removes it when it is not on the stick.)
set -euo pipefail
CPL=$(cd "$(dirname "$0")/.." && pwd); REL=$(cd "${1:?release folder}" && pwd); BIN=$(cd "${2:-$CPL/out/gcc14-android}" && pwd); OUT=${3:-$CPL/out}
R=$OUT/stick-recovery K=$OUT/stick-test
# github.com/Genymobile/scrcpy, release v5.1 (Apache-2.0): android_mirror.c speaks exactly this version's protocol.
echo "7adb82c9634e015df3b34d7eef44a2a0fde4cd2a5d302a886e438e47f15c1739  ${SCRCPY_SERVER:?scrcpy-server-v5.1 from scrcpy release v5.1}" | shasum -a 256 -c - >/dev/null || { echo "not scrcpy-server-v5.1" >&2; exit 1; }
for d in "$R" "$K"; do [ ! -e "$d" ] || { echo "$d exists: remove it first" >&2; exit 1; }; done
enc() { python3 -B -c 'import sys; sys.path.insert(0, sys.argv[1]); from encdec_sh import transform
d = open(sys.argv[2], "rb").read().replace(b"\r\n", b"\n"); e = transform(d); assert transform(e) == d; open(sys.argv[3], "wb").write(e)' "$CPL/../aa/tools" "$1" "$2"; }
mkdir -p "$R/CPL"; enc "$CPL/installer/recovery_copie_scr.plain.sh" "$R/copie_scr.sh"
cp "$REL/CPL/dspload" "$R/CPL/dspload"          # only the restart helper, should the CIC's own copy be gone
cp "$CPL/LICENSE" "$R/LICENSE"
mkdir "$K"; (cd "$REL" && tar -cf - --exclude .DS_Store .) | tar -xf - -C "$K"
rm -f "$K"/CPLSET/{switches.list,maxfps.txt,name.txt,drive.txt,buttons.txt}
cp "$BIN/libcicplay.so" "$BIN/CPPlugin.so" "$CPL/src/plugin/CPPlugin.xml" "$K/CPL/"
cp "$CPL/installer/cpl_install.sh" "$K/CPL/install.sh"; cp "$CPL/stick/CPLSET/android.txt" "$K/CPLSET/"
cp "$SCRCPY_SERVER" "$K/CPL/scrcpy-server"
{ echo "CPL/scrcpy-server: the unchanged server of scrcpy v5.1, https://github.com/Genymobile/scrcpy"; echo "Copyright (C) 2018 Genymobile, (C) 2018-2026 Romain Vimont. Apache License 2.0:"; echo; awk "/Apache License/ {p = 1} p; /END OF TERMS/ {exit}" "$CPL/../aa/third_party/mbedtls/LICENSE"; } > "$K/SCRCPY-LICENSE.txt"
echo "$(cat "$REL/VERSION")-android3" > "$K/VERSION"
for d in "$R" "$K"; do (cd "$d" && find . -type f ! -name SHA256SUMS.txt | sort | xargs shasum -a 256 > SHA256SUMS.txt); done
echo "$R"; echo "$K"
