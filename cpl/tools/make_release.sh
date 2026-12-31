#!/bin/bash
# The two zips of a release of this fork, for a FAT32 USB stick:
#   SCRCPY_SERVER=<scrcpy-server-v5.1> cpl/tools/make_release.sh <upstream's cic_install-*.zip> <version> [binaries] [out]
#   <out>/cic_install-<version>.zip    upstream's install-menu stick with our CarPlay plugin and the Android screen
#   <out>/cic_uninstall-<version>.zip  removes CarPlay and the Android screen by itself, without the menu
# With AA_ZIP=<AAPlugin-1.1.3.zip> or AA_STICK=<an older stick-test> both also carry Android Auto (see make_test_stick.sh), without its head-unit
# certificate and private key (AAHU.*): not ours to hand out. Its installer keeps an installed pair, or warns.
# Built on make_test_stick.sh, but with upstream's default settings (CPLSET), as a first install needs them. No MFi identity.
set -euo pipefail
CPL=$(cd "$(dirname "$0")/.." && pwd); ZIP=${1:?upstream zip}; V=${2:?version}; BIN=${3:-$CPL/out/gcc14}; OUT=${4:-$CPL/out/release-$V}
[ ! -e "$OUT" ] || { echo "$OUT exists: remove it first" >&2; exit 1; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; mkdir -p "$T/rel" "$T/out" "$OUT"; OUT=$(cd "$OUT" && pwd)
unzip -q "$ZIP" -d "$T/rel"
bash "$CPL/tools/make_test_stick.sh" "$T/rel" "$BIN" "$T/out" >/dev/null
K=$T/out/stick-test R=$T/out/stick-recovery
cp "$T/rel"/CPLSET/* "$K/CPLSET/"
rm -f "$K"/AAHU.*
echo "$V" > "$K/VERSION"
cp "$T/rel"/{NOTICE,AAPLUGIN-LICENSE.md,AAPLUGIN-NOTICE.md} "$R/"   # its CPL/dspload is AAPlugin's
cat > "$K/README.txt" <<E
Apple CarPlay and Android screen (scrcpy) for the BMW CIC HIGH - $V
https://github.com/devararendy/bmw-cic-mmi  (based on https://github.com/wdijahah/bmw-cic-mmi)

The Android screen has been used in one car only (BMW E84, HmiMain 9283417A). At your own risk.
The menu shows the date of this build; it is based on upstream's $(cat "$T/rel/VERSION").

INSTALL
1. Code the CIC: REMOTE_HMI = aktiv, SVS = aktiv.
2. Copy everything in this zip to the root of an empty FAT32 USB stick.
3. CarPlay also needs your own MFi identity: MFI/certificate.p7b and MFI/identity.pk8 on the stick. It is not included.
   The Android screen does not need it.
   RIGHT-HAND DRIVE: write 1 in CPLSET/drive.txt first, also before an update.
4. Start the CIC fully, plug the stick into the glove box port, choose Install CarPlay (or Update CarPlay).
   Do not switch the ignition off or pull the stick before the CIC has restarted.

ANDROID SCREEN
Phone: Android 11 or later, Developer options > USB debugging on. Connect it to the glove box port, unlocked, then
Multimedia > Android Screen > Connect, and accept "Allow USB debugging" on the phone. Use your own phone only.
Settings: CPLSET/android.txt, then Update CarPlay again. Do not watch video or operate apps while driving.

UNINSTALL
Plug this stick in again and choose Uninstall CarPlay. If the menu does not come up, use cic_uninstall-$V.zip.
E
cat > "$R/README.txt" <<E
Removes Apple CarPlay and the Android screen from the BMW CIC, with settings and pairing - $V

There is no menu and no question: it starts by itself. Android Auto (AAPlugin) stays.
1. Copy everything in this zip to the root of an EMPTY FAT32 USB stick.
2. Start the CIC fully, plug the stick into the glove box port and wait until the CIC has restarted.
3. Take the stick out and delete these files from it.
E
for d in "$K" "$R"; do (cd "$d" && find . -type f ! -name SHA256SUMS.txt | sort | tr '\n' '\0' | xargs -0 shasum -a 256 > SHA256SUMS.txt); done
[ ! -e "$K/MFI" ] || { echo "MFi identity in the package" >&2; exit 1; }
! grep -rlE "PRIVATE KEY-----" "$K" "$R" --include="*.KEY" --include="*.pem" --include="*.pk8" || { echo "private key in the package" >&2; exit 1; }
if [ -n "${AA_ZIP:-}${AA_STICK:-}" ]; then
  cat >> "$K/README.txt" <<E

ANDROID AUTO (AAPlugin 1.1.3, https://github.com/josemalm32/bmw-cic-androidauto, noncommercial licence)
The menu offers Install both, Install CarPlay (with Android Screen) and Install Android Auto, and removes each alone.
Its AAHU.CRT and AAHU.KEY are not in this zip. Copy both from the install zip of the release 1.1.3 at the address above
to the root of this stick before installing; without them the phone refuses Android Auto. An installed pair is kept.
Android Auto is an entry of its own in Multimedia. Use one at a time: press Disconnect before you start another.
Music and the steering-wheel skip keys: choose AA Audio on its page. In BT Audio (the default) music comes over Bluetooth.
Right-hand drive: a file driver.txt with the word right in the root of the stick, before installing.
E
  sed -i.bak -e 's/^Removes Apple CarPlay and the Android screen/Removes Apple CarPlay, the Android screen and Android Auto/' -e 's/ Android Auto (AAPlugin) stays\.//' "$R/README.txt"; rm "$R/README.txt.bak"
  for d in "$K" "$R"; do (cd "$d" && find . -type f ! -name SHA256SUMS.txt | sort | tr '\n' '\0' | xargs -0 shasum -a 256 > SHA256SUMS.txt); done
fi
(cd "$K" && zip -qrX "$OUT/cic_install-$V.zip" .); (cd "$R" && zip -qrX "$OUT/cic_uninstall-$V.zip" .)
(cd "$OUT" && shasum -a 256 *.zip | tee SHA256SUMS.txt)
