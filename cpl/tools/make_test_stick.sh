#!/bin/bash
# Two USB stick folders for testing binaries of build_gcc14.sh on a CIC that already has CarPlay:
#   SCRCPY_SERVER=<scrcpy-server-v5.1> cpl/tools/make_test_stick.sh <unpacked cic_install-* release> [binaries, default cpl/out/gcc14-android] [out, default cpl/out]
#   <out>/stick-recovery  removes CarPlay completely, no menu (the CIC runs it by itself)
#   <out>/stick-test      the release's install-menu stick with our libcicplay.so, CPPlugin.so/.xml, CPAndroid.*, install.sh,
#                         android.txt and scrcpy's server. The DSP decoder and the helper programs stay the release's.
# The test stick carries no name, drive side, button, frame rate or auto-open setting and no MFi identity: the CIC keeps
# its own. (nosvs.on is the exception: install.sh always removes it when it is not on the stick.)
# AA_STICK=<a stick-test of this script with Android Auto> instead of AA_ZIP takes Android Auto's files from there.
# With AA_ZIP=<AAPlugin-1.1.3.zip> (github.com/josemalm32/bmw-cic-androidauto, release 1.1.3) both sticks also carry
# Android Auto: the menu then offers Install both, and stick-recovery removes both. Its files are the release's,
# but for libaahmi.so (its HMI part) when build_gcc14.sh made one: the DSP decoder needs TI's C6000 compiler to build. AAHU.CRT / AAHU.KEY come with that zip.
set -euo pipefail
CPL=$(cd "$(dirname "$0")/.." && pwd); REL=$(cd "${1:?release folder}" && pwd); BIN=$(cd "${2:-$CPL/out/gcc14-android}" && pwd); OUT=${3:-$CPL/out}
R=$OUT/stick-recovery K=$OUT/stick-test
# github.com/Genymobile/scrcpy, release v5.1 (Apache-2.0): android_mirror.c speaks exactly this version's protocol.
echo "7adb82c9634e015df3b34d7eef44a2a0fde4cd2a5d302a886e438e47f15c1739  ${SCRCPY_SERVER:?scrcpy-server-v5.1 from scrcpy release v5.1}" | shasum -a 256 -c - >/dev/null || { echo "not scrcpy-server-v5.1" >&2; exit 1; }
[ -z "${AA_ZIP:-}" ] || echo "aa186519c56946203c95786815c6e589d07cbd34d2d445f24f9f47b7a801dc9e  $AA_ZIP" | shasum -a 256 -c - >/dev/null || { echo "not AAPlugin-1.1.3.zip" >&2; exit 1; }
for d in "$R" "$K"; do [ ! -e "$d" ] || { echo "$d exists: remove it first" >&2; exit 1; }; done
enc() { python3 -B -c 'import sys; sys.path.insert(0, sys.argv[1]); from encdec_sh import transform
d = open(sys.argv[2], "rb").read().replace(b"\r\n", b"\n"); e = transform(d); assert transform(e) == d; open(sys.argv[3], "wb").write(e)' "$CPL/../aa/tools" "$1" "$2"; }
mkdir -p "$R/CPL"; enc "$CPL/installer/recovery_copie_scr.plain.sh" "$R/copie_scr.sh"
cp "$REL/CPL/dspload" "$R/CPL/dspload"          # only the restart helper, should the CIC's own copy be gone
cp "$CPL/LICENSE" "$R/LICENSE"
mkdir "$K"; (cd "$REL" && tar -cf - --exclude .DS_Store .) | tar -xf - -C "$K"
rm -f "$K"/CPLSET/{switches.list,maxfps.txt,name.txt,drive.txt,buttons.txt}
cp "$BIN/libcicplay.so" "$BIN/CPPlugin.so" "$CPL/src/plugin/CPPlugin.xml" "$K/CPL/"
cp "$BIN/CPAndroid.so" "$CPL"/src/plugin/CPAndroid.{xml,manifest} "$K/CPL/"   # the menu entry Android Screen
tr -d '\r' < "$CPL/../com/instmenu/installer/uninstall.plain.sh" > "$K/INSTMENU/uninstall.sh"   # knows that entry
cp "$CPL/installer/cpl_install.sh" "$K/CPL/install.sh"; cp "$CPL/stick/CPLSET/android.txt" "$K/CPLSET/"
cp "$SCRCPY_SERVER" "$K/CPL/scrcpy-server"
if [ -f "$BIN/instmenu" ]; then cp "$BIN/instmenu" "$K/INSTMENU/"; cp "$CPL/../com/instmenu/NOTICE.md" "$K/INSTMENU-NOTICE.md"; fi   # the menu with this fork's line and date
{ echo "CPL/scrcpy-server: the unchanged server of scrcpy v5.1, https://github.com/Genymobile/scrcpy"; echo "Copyright (C) 2018 Genymobile, (C) 2018-2026 Romain Vimont. Apache License 2.0:"; echo; awk "/Apache License/ {p = 1} p; /END OF TERMS/ {exit}" "$CPL/../aa/third_party/mbedtls/LICENSE"; } > "$K/SCRCPY-LICENSE.txt"
echo "$(cat "$REL/VERSION")-${STICK_TAG:-test}" > "$K/VERSION"
if [ -n "${AA_STICK:-}" ]; then   # its files from an older test stick of this script, once that one's checksums are right
  (cd "$AA_STICK" && shasum -a 256 -c SHA256SUMS.txt >/dev/null) || { echo "$AA_STICK: a file is not the one listed" >&2; exit 1; }
fi
if [ -n "${AA_ZIP:-}${AA_STICK:-}" ]; then
  A=$(mktemp -d); trap 'rm -rf "$A"' EXIT
  if [ -n "${AA_ZIP:-}" ]; then unzip -q "$AA_ZIP" -d "$A"
  else cp -R "$AA_STICK/AAP" "$AA_STICK"/AAHU.* "$AA_STICK"/AAPLUGIN-*.md "$AA_STICK/MBEDTLS-LICENSE.txt" "$A/"; enc "$AA_STICK/INSTMENU/aa.sh" "$A/copie_scr.sh"; fi
  cp -R "$A/AAP" "$A"/AAHU.* "$A"/AAPLUGIN-*.md "$A/MBEDTLS-LICENSE.txt" "$K/"
  # libaahmi.so with this repository's fixes, over the release's; its texts are found by size and hash in texts.bin
  if [ -f "$BIN/aa/libaahmi.so" ]; then cmp "$BIN/aa/texts.bin" "$K/AAP/texts.bin"; cp "$BIN/aa/libaahmi.so" "$K/AAP/"; fi
  [ -z "${AA_DRIVER:-}" ] || echo "$AA_DRIVER" > "$K/driver.txt"   # right: right-hand drive (Android Auto keeps its own setting)
  # its own installer, decoded (the code is its own inverse)
  python3 -B -c 'import sys; sys.path.insert(0, sys.argv[1]); from encdec_sh import transform
open(sys.argv[3], "wb").write(transform(open(sys.argv[2], "rb").read()))' "$CPL/../aa/tools" "$A/copie_scr.sh" "$K/INSTMENU/aa.sh"
  sed 's/@VERSION@/1.1.3/' "$CPL/../aa/installer/copie_scr.plain.sh" | cmp - "$K/INSTMENU/aa.sh"
  enc "$CPL/../com/instmenu/installer/recovery_all.plain.sh" "$R/copie_scr.sh"
  mkdir "$R/INSTMENU"; cp "$K/INSTMENU/uninstall.sh" "$R/INSTMENU/"; cp "$A"/AAPLUGIN-*.md "$R/"
fi
for d in "$R" "$K"; do (cd "$d" && find . -type f ! -name SHA256SUMS.txt | sort | xargs shasum -a 256 > SHA256SUMS.txt); done
echo "$R"; echo "$K"
