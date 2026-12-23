#!/bin/ksh
# AAPlugin installer for the BMW CIC HIGH. Runs from the USB stick at CIC boot
# (the CIC executes /fs/usb0/copie_scr.sh, encoded, when the stick is plugged
# in after the CIC has fully started; a stick already in at boot is not run).
#
#  1. Copies existing AAPlugin logs from the CIC to the stick (AALOGS/) and
#     deletes them from the CIC.
#  2. Installs every file that differs from the stick payload (AAP/):
#       HDD   /mnt/hbdebug/aap : libcicaa.so libaahmi.so cicaalive dspload aadsp hu.crt hu.key
#                                dvd_dm642_aa.bin (patched from the car's own DSP image)
#       flash /mnt/EFS_RO/Hmi/data/ro/Plugins/AAP : AAPlugin.so .xml .manifest
#       alt   /mnt/hbuser/*/ro/Plugins/AAP (if present) : AAPlugin.xml .manifest
#  3. Removes the old development plugin (Plugins/CMD with CicMenuDemo.so),
#     backing it up to the stick (AALEGACY/).
#  4. Removes retired AA settings from the HDD after installation.
#  5. Reboots only for payload changes, never for cleanup alone.
# Its own report goes to the stick only: AAINSTALL.TXT.
# Progress is shown on the CIC screen by AAP/aapsplash (independent of the HMI,
# shows its own layer-manager displayable); it reads /tmp/aap_progress and quits on its own.
PATH=/bin:/usr/bin:/sbin:/usr/sbin:/opt/bin:/mnt/EFS_RO/opt/bin:/mnt/EFS_RO/bin:/proc/boot
export PATH
umask 022
# Some CICs have no rmdir in PATH (car 2026-12-20: "rmdir: not found" -> BACKUP_DIR_FAILED). Same meaning:
# remove only an empty directory.
if ! type rmdir >/dev/null 2>&1; then
 rmdir() {
  for RD in "$@"; do
   for RF in "$RD"/* "$RD"/.[!.]*; do [ -e "$RF" ] && { echo "rmdir: $RD: not empty"; return 1; }; done
   rm -r "$RD" || return 1
  done
 }
fi
USB=/fs/usb0
# Some units mount the stick elsewhere (/fs/usb1, /mnt/usb0, /fs/umass*): use the folder this
# script was started from, else the first mount that holds the AAP payload.
for C in "${0%/*}" /fs/usb0 /fs/usb1 /fs/usb2 /mnt/usb0 /mnt/usb1 /fs/umass0 /fs/umass1 /mnt/umass0 /mnt/umass1; do
 [ -d "$C/AAP" ] && { USB=$C; break; }
done
PAY="$USB/AAP"
LOG="$USB/AAINSTALL.TXT"
DIR=/mnt/hbdebug/aap
PLUG=/mnt/EFS_RO/Hmi/data/ro/Plugins
TARGET="$PLUG/AAP"
LEGACY="$PLUG/CMD"
V=/tmp/aap_dspload
[ -d "$PAY" ] || exit 0
echo "AAPlugin installer @VERSION@ (verified rollback v1)" > "$LOG" || exit 80
exec >> "$LOG" 2>&1
flush() { /bin/sync 2>/dev/null; sync 2>/dev/null; }
# mkd DIR: mkdir -p that never touches existing ancestors. On some CICs "mkdir -p"
# tries /mnt first and gets ENOSYS ("Function not implemented"), which aborted the install.
mkd() {
 [ -d "$1" ] && return 0
 [ -n "${1%/*}" ] && [ "${1%/*}" != "$1" ] && mkd "${1%/*}"
 mkdir "$1"
 [ -d "$1" ]
}
prog() { echo "$*" > /tmp/aap_progress; }
RW=0
TX=0
PREV="$DIR/.install-prev"
flash_rw() {
 [ "$RW" = 1 ] && return 0
 mount -uw /mnt/EFS_RO || mount -u -w /dev/fs0p3 /mnt/EFS_RO || return 1
 RW=1
}
flash_ro() {
 [ "$RW" = 1 ] || return 0
 flush
 mount -ur /mnt/EFS_RO || mount -u -r /dev/fs0p3 /mnt/EFS_RO || { echo REMOUNT_RO_FAILED; return 1; }
 RW=0
}
finish() {
 RC=$1
 trap '' HUP INT TERM
 if [ "$TX" = 1 ]; then rollback || echo "ROLLBACK_FAILED retry with USB"; fi
 flash_ro || RC=86
 if [ "$RC" != 0 ]; then
  echo "INSTALL_ERROR rc=$RC"
  prog "ERR ERROR $RC - SEE AAINSTALL.TXT"; sleep 3
 fi
 flush
}
trap 'finish $?' EXIT
trap 'exit 89' HUP INT TERM
date 2>/dev/null
prog "2 STARTING"
if [ -f "$PAY/aapsplash" ]; then
 cp "$PAY/aapsplash" /tmp/aapsplash && chmod 755 /tmp/aapsplash && { LD_LIBRARY_PATH=/usr/lib:/lib:/lib/dll:/proc/boot:$LD_LIBRARY_PATH /tmp/aapsplash </dev/null >/dev/null 2>&1 & echo "SPLASH_STARTED"; }
fi

# Verify the helper before using it for log and payload comparisons.
cp "$PAY/dspload" "$V" && chmod 755 "$V" || { echo NO_HELPER; exit 81; }
"$V" verify "$V" "$PAY/dspload" || { echo HELPER_BAD; exit 81; }
# RAM markers describe this boot, never the payload about to be installed.
RESTART=/dev/shmem/aap.reboot_pending
LOADED=/dev/shmem/aap.loaded
PLUGIN_VER=unknown
RUNTIME_VER=unknown
[ -s "$LOADED" ] && read PLUGIN_VER < "$LOADED"
[ "$PLUGIN_VER" = 1 ] && PLUGIN_VER=legacy
[ -s /dev/shmem/aap.runtime ] && read RUNTIME_VER < /dev/shmem/aap.runtime
boot_info() {
 echo "plugin_seen_this_boot=${PLUGIN_VER:-unknown}"
 echo "last_libcicaa_started_this_boot=${RUNTIME_VER:-unknown}"
}
boot_info
prog "5 SAVING LOGS"
# Preserve previous USB collections. A failed or short copy stays on the CIC.
LOGSET=
for F in "$DIR"/logs/*; do
 [ -f "$F" ] || continue
 if [ -z "$LOGSET" ]; then
  mkd "$USB/AALOGS" || { echo LOG_DIR_FAILED; break; }
  I=1
  while [ "$I" -le 99 ]; do
   if mkdir "$USB/AALOGS/$I" 2>/dev/null; then LOGSET="$USB/AALOGS/$I"; break; fi
   I=$((I+1))
  done
  [ -n "$LOGSET" ] || { echo LOG_DIR_FULL; break; }
  echo "LOGS -> AALOGS/$I"
  boot_info > "$LOGSET/VERSIONS.TXT" || echo LOG_VERSION_WRITE_FAILED
 fi
 B=${F##*/}
 cp "$F" "$LOGSET/$B" && "$V" verify "$LOGSET/$B" "$F" && rm -f "$F" && echo "LOG_COPIED $B" || echo "LOG_RETAINED $B"
done
CHANGED=0
if [ -f "$RESTART" ]; then
 echo REBOOT_PENDING_RETRY
 CHANGED=1
fi
prog "10 CHECKING FILES"
# Back up changed files only, outside NOR flash. A .missing marker means
# this install created the file. Never interpret paths read from disk.
save_old() {
 [ -d "$2" ] || { mkd "$2" && chmod 700 "$2" || return 1; }
 if [ -f "$1" ]; then
  cp "$1" "$2/$3.part" && "$V" verify "$2/$3.part" "$1" &&
   mv -f "$2/$3.part" "$2/$3" || return 1
 else
  : > "$2/$3.missing" || return 1
 fi
 # Persist the backup before replacing the only live copy.
 flush
 return 0
}
# QNX df: available blocks precede Capacity. Unknown output leaves the
# verified temporary copy as the final check. Never credit the old file.
flash_room() {
 FREEKB=; LAST=
 for TOKEN in $(df -k "$TARGET" 2>/dev/null); do
  case "$TOKEN" in *%) FREEKB=$LAST;; esac
  LAST=$TOKEN
 done
 BYTES=$(set -- $(ls -ln "$1" 2>/dev/null); echo "$5")
 case "$FREEKB" in ''|*[!0-9]*) return 0;; esac
 case "$BYTES" in ''|*[!0-9]*) return 0;; esac
 NEEDKB=$(((BYTES + 1023) / 1024))
 echo "FLASH_SPACE $1 need=$NEEDKB free=$FREEKB KB"
 [ "$FREEKB" -ge "$NEEDKB" ] || { echo "PLUGIN_NO_SPACE $1"; return 1; }
}
# apply_one SRC DEST MODE BACKUP_DIR. Settings pass an empty backup dir.
apply_one() {
 if "$V" verify "$2" "$1"; then echo "SAME $2"; return 0; fi
 case "$2" in "$TARGET"/AAPlugin.*) flash_room "$1" || return 1;; esac
 if [ -n "$4" ]; then save_old "$2" "$4" "${2##*/}" || { echo "BACKUP_FAILED $2"; return 1; }; fi
 if ! cp "$1" "$2.new" || ! chmod "$3" "$2.new" || ! "$V" verify "$2.new" "$1" ||
    ! mv -f "$2.new" "$2" || ! "$V" verify "$2" "$1"; then
  rm -f "$2.new"; echo "WRITE_FAILED $2"; df -k "${2%/*}"; return 1
 fi
 echo "INSTALLED $2"
 if [ -n "$4" ]; then CHANGED=1; fi
 return 0
}
inst() { apply_one "$1" "$2" "$3" "$PREV"; }
# Process a fixed list on rollback or discard. Keep verified backups if
# restoration fails so the next run can retry using the verified USB helper.
previous() {
 # DEST_DIR BACKUP_DIR NAME MODE
 [ -f "$2/$3" ] || [ -f "$2/$3.missing" ] || [ -f "$2/$3.part" ] || return 0
 if [ "$RESTORE" = 1 ]; then
  if [ -f "$1/$3.new" ]; then rm -f "$1/$3.new" || return 1; fi
  if [ -f "$2/$3" ]; then
   if [ "$1" = "$TARGET" ]; then
    apply_one "$2/$3" "$1/$3" "$4" "" || return 1
   else
    # Backup and destination share a filesystem. Restore even on a full HDD.
    chmod "$4" "$2/$3" && mv -f "$2/$3" "$1/$3" || return 1
   fi
  elif [ -f "$2/$3.missing" ]; then
   rm -f "$1/$3" || return 1
  fi
 fi
 rm -f "$2/$3" "$2/$3.missing" "$2/$3.part"
}
backups() {
 RESTORE=$1
 BAD=0
 if [ -d "$PREV/flash" ]; then
  if [ "$RESTORE" = 0 ] || flash_rw; then
   for X in so xml manifest; do previous "$TARGET" "$PREV/flash" "AAPlugin.$X" 555 || BAD=1; done
   rmdir "$PREV/flash" || BAD=1
  else BAD=1; fi
 fi
 for D in /mnt/hbuser/*/ro/Plugins/AAP; do
  [ -d "$D/.install-prev" ] || continue
  for X in xml manifest; do previous "$D" "$D/.install-prev" "AAPlugin.$X" 644 || BAD=1; done
  rmdir "$D/.install-prev" || BAD=1
 done
 for X in libcicaa.so libaahmi.so texts.bin cicaalive dspload aadsp hu.crt hu.key h264blob.bin dvd_dm642_aa.bin hd.on; do
  case "$X" in hu.*) MODE=600;; cicaalive|dspload|aadsp) MODE=755;; *) MODE=644;; esac
  previous "$DIR" "$PREV" "$X" "$MODE" || BAD=1
 done
 [ "$BAD" = 0 ]
}
rollback() {
 echo ROLLBACK_START
 backups 1 && flash_ro || return 1
 flush
 rm -f "$PREV/pending" || return 1
 TX=0
 echo ROLLBACK_OK
}
# ---- 2a. HDD files ----
mkd "$DIR" || { echo NO_HDD_DIR; flush; exit 82; }
if [ -f "$PREV/pending" ]; then
 echo INTERRUPTED_INSTALL
 rollback || { echo ROLLBACK_FAILED; exit 88; }
 CHANGED=1
fi
for REQUIRED in libcicaa.so libaahmi.so cicaalive aadsp AAPlugin.so AAPlugin.xml AAPlugin.manifest cpldsp/dspload; do
 [ -s "$PAY/$REQUIRED" ] || { echo "PAYLOAD_MISSING $REQUIRED"; exit 81; }
done
mkd "$PREV" && chmod 700 "$PREV" && backups 0 && : > "$PREV/pending" || { echo BACKUP_DIR_FAILED; exit 88; }
TX=1
flush
prog "20 INSTALLING LIBCICAA"
if [ -f "$PAY/texts.bin" ]; then
 inst "$PAY/texts.bin" "$DIR/texts.bin" 644 || echo "Translations unavailable, English fallback"
fi
inst "$PAY/libcicaa.so" "$DIR/libcicaa.so" 644 || { flush; exit 82; }
inst "$PAY/libaahmi.so" "$DIR/libaahmi.so" 644 || { flush; exit 82; }
prog "30 INSTALLING CICAALIVE"
inst "$PAY/cicaalive" "$DIR/cicaalive" 755 || { flush; exit 82; }
inst "$PAY/dspload" "$DIR/dspload" 755 || { flush; exit 82; }
inst "$PAY/aadsp" "$DIR/aadsp" 755 || { flush; exit 82; }
if [ -s "$USB/AAHU.CRT" ] && [ -s "$USB/AAHU.KEY" ]; then
 inst "$USB/AAHU.CRT" "$DIR/hu.crt" 600 || { flush; exit 82; }
 inst "$USB/AAHU.KEY" "$DIR/hu.key" 600 || { flush; exit 82; }
elif [ -f "$USB/AAHU.CRT" ] || [ -f "$USB/AAHU.KEY" ]; then
 echo "WARNING incomplete USB certificate pair; keeping installed pair"
elif [ ! -s "$DIR/hu.crt" ] || [ ! -s "$DIR/hu.key" ]; then
 echo "WARNING no AAHU.CRT/AAHU.KEY on the stick and none installed: Android Auto will not connect"
fi
prog "45 PATCHING DSP"
# DSP image: always rebuilt from the car's own copy, installed only if different
# Unknown image: copy the car's DSP image to the stick (AADUMP/) so support can be added.
dump() {   # dump SRC NAME PCT LABEL: copy to the stick once, keep an existing copy
 mkd "$USB/AADUMP"
 if [ -f "$USB/AADUMP/$2" ]; then echo "DUMP_EXISTS AADUMP/$2"; return 0; fi
 # copy in the background and show the MB written so far on the splash
 cp "$1" "$USB/AADUMP/$2.part" & CP=$!
 DP="$3"; DL="$4"; DF="$USB/AADUMP/$2.part"
 TOT=$(set -- $(ls -l "$1" 2>/dev/null); echo "$5"); echo "DUMP_SIZE $1 ${TOT:-?}"
 while kill -0 $CP 2>/dev/null; do
  SZ=$(set -- $(ls -l "$DF" 2>/dev/null); echo "$5")
  if [ -n "$SZ" ] && [ -n "$DL" ]; then
   if [ "${TOT:-0}" -gt 0 ]; then   # bar from DP to DP+19 % while copying
    prog "$(( DP + SZ * 19 / TOT )) $DL $(( SZ / 1048576 ))/$(( TOT / 1048576 )) MB"
   else prog "$DP $DL $(( SZ / 1048576 )) MB"; fi
  fi
  sleep 2
 done
 wait $CP && CPRC=0 || CPRC=1
 if [ "$CPRC" = 0 ] && mv -f "$USB/AADUMP/$2.part" "$USB/AADUMP/$2"; then
  echo "DUMP_COPIED $1 -> AADUMP/$2"; ls -l "$USB/AADUMP/$2"
 else rm -f "$USB/AADUMP/$2.part"; echo "DUMP_FAILED $1 (stick full?)"; fi
 flush
}
# Step B DSP block (inert until cicaalive sends its config SEI at each AA session).
# CPR route (AAP/cpldsp/ on the stick): the CarPlay port's DSP decoder blob, linked by its own
# dspload (blob path /mnt/hbdebug/aap/h264blob.bin); cicaalive then speaks its host-block
# contract (cpr.inc). The only DSP decoder (src/c64avc).
CPLD="$PAY/cpldsp"; CV=/tmp/aap_cpldspload; DSPP=
if [ -f "$CPLD/dspload" ] && cp "$CPLD/dspload" "$CV" && chmod 755 "$CV" && "$V" verify "$CV" "$CPLD/dspload"; then
 # The stock path may be linked (RAM) to the image in use (ours or an older one): their dspload
 # only knows the stock image and its own blob record, so unlink first (car run 10: it saw our
 # aargb image, "unknown DSP image size 2896756", and picked the C13 blob).
 "$V" off || { echo DSP_RESET_FAILED; exit 83; }
 HDREADY=0
 if "$CV" image 2363004; then
  SB="$CPLD/h264blob_2363004.bin"; DSPMODEL=C1A; DSPSIZE=2363004
 elif "$CV" image 2356132-20100420; then   # dspload's name for the C13 image
  SB="$CPLD/h264blob.bin"; DSPMODEL=C13; DSPSIZE=2356132
 elif "$CV" image 2362340; then            # CIC 1023C (CarPlay port, untested with AA)
  SB="$CPLD/h264blob_2362340.bin"; DSPMODEL=2362340; DSPSIZE=2362340
 elif "$CV" image 2362232; then            # CIC 1023B
  SB="$CPLD/h264blob_2362232.bin"; DSPMODEL=2362232; DSPSIZE=2362232
 elif "$CV" image 2026684; then            # CIC 0947B (2009)
  SB="$CPLD/h264blob_2026684.bin"; DSPMODEL=2026684; DSPSIZE=2026684
 else
  echo DSP_PATCH_FAILED_UNKNOWN_DSP_IMAGE; prog "ERR UNKNOWN DSP IMAGE"; flush; exit 83
 fi
 echo "CPR_BLOB_FILE $SB"
 if [ -f "$SB" ] && "$CV" blob "$SB"; then
  inst "$SB" "$DIR/h264blob.bin" 644 || exit 83
  "$CV" patch /tmp/aap_dsp.bin; RC=$?
  # their image keeps the BMW size limits (720 px, 46 MBs): AA is 800 wide -> our word patches
  [ "$RC" = 0 ] && { "$V" words /tmp/aap_dsp.bin || RC=7; }
  # Only enable HD for an image explicitly listed by this package.
  if [ "$RC" = 0 ] && [ -f "$CPLD/hd.on" ]; then
   HDIMAGES=
   read HDIMAGES < "$CPLD/hd.on"
   case " $HDIMAGES " in
    *" $DSPSIZE "*)
     "$V" hdwords /tmp/aap_dsp.bin "$DSPMODEL"; HDRC=$?
     case "$HDRC" in
      0) HDREADY=1 ;;
      1) echo "HD_WORDS_FAILED: SD only" ;;
      *) RC=8 ;;
     esac ;;
   esac
  fi
  if [ "$RC" = 0 ]; then DSPP=cpr; echo "CPR_DSP_PATCHED"
  # The user wants the CarPlay port's decoder: no silent fallback to libavc (it hid rc 7 for
  # two days). Stop with an error on the splash; nothing of the DSP side changes.
  else echo "CPR_DSP_PATCH_FAILED rc=$RC: STOPPED (no fallback to libavc)"; prog "ERR CPR DSP PATCH FAILED RC $RC"; flush; exit 87; fi
 else echo "CPR_BLOB_BAD: STOPPED (no fallback to libavc)"; prog "ERR CPR BLOB REFUSED"; flush; exit 87; fi
else echo "CPR_DSP_MISSING: no cpldsp/ on the stick: STOPPED"; prog "ERR NO DSP DECODER ON THE STICK"; flush; exit 87; fi
if [ -z "$DSPP" ]; then
 echo DSP_PATCH_FAILED_UNKNOWN_DSP_IMAGE
 prog "46 COPYING DSP IMAGE TO USB"
 dump /mnt/EFS_RO/DSP/DM642/dvd_dm642.bin dvd_dm642.bin 46 "COPYING DSP IMAGE"
 flush; exit 83
fi
inst /tmp/aap_dsp.bin "$DIR/dvd_dm642_aa.bin" 644 || { flush; exit 83; }
rm -f /tmp/aap_dsp.bin
if [ "$HDREADY" = 1 ]; then
 if [ ! -f "$DIR/hd.on" ]; then
  save_old "$DIR/hd.on" "$PREV" hd.on && : > "$DIR/hd.on" || exit 83
  CHANGED=1
 fi
elif [ -f "$DIR/hd.on" ]; then
 save_old "$DIR/hd.on" "$PREV" hd.on && rm -f "$DIR/hd.on" || exit 83
 CHANGED=1
fi

# ---- 2a'. flash copy for HmiMain support: always (once per stick, an existing copy is kept).
# HmiMain is not a file on the CIC (it lives in the second boot image), so the raw flash
# is copied (read only): tools/hmi_profile.py --extract fs0.img HmiMain
# hmi_profile.txt (written by the plugin) says which profile matched at its last run.
[ -f "$DIR/hmi_profile.txt" ] && { read HP < "$DIR/hmi_profile.txt"; echo "HMI_PROFILE $HP"; }
# Slow (minutes): only when the stick asks for it with an AAP/dumpflash file.
if [ -f "$PAY/dumpflash" ]; then
 prog "50 COPYING FLASH TO USB"
 dump /dev/fs0 fs0.img 50 "COPYING FLASH"
fi

# ---- 2b. plugin on flash ----
prog "70 INSTALLING PLUGIN"
# MOST connector id of the plugin manifest (payload: 0). Some firmwares (HmiMain B1003-500-0947B
# Build 51: E82/E90/E91) only list the menu entry with 124. Order: connector.txt in the stick root,
# else the id this installer found working before ($AUTO), else the payload's.
# $AUTO holds "<id> <state>": ok, try:<id before> (the other id is on test), gave_up (neither loaded).
AUTO="$DIR/connector_auto.txt"
set_id() {
 while IFS= read -r L || [ -n "$L" ]; do
  case "$L" in *"<id>"*) echo "${L%%<id>*}<id>$1</id>${L#*</id>}";; *) echo "$L";; esac   # only the number changes
 done < "$PAY/AAPlugin.manifest" > /tmp/aap_manifest || exit 84
 grep "<id>$1</id>" /tmp/aap_manifest >/dev/null || { echo CONNECTOR_FAILED; exit 84; }
 MAN=/tmp/aap_manifest
}
manifest_id() {
 MI=
 [ -f "$1" ] || return 1
 while IFS= read -r L || [ -n "$L" ]; do
  case "$L" in *"<id>"*) MI=${L#*<id>}; MI=${MI%%</id>*}; break;; esac
 done < "$1"
 case "$MI" in ''|*[!0-9]*) return 1;; esac
}
remote_hmi() {
 RCT=
 for C in /opt/bin/codingtool /mnt/EFS_RO/opt/bin/codingtool; do [ -x "$C" ] && { RCT=$C; break; }; done
 [ -n "$RCT" ] || { echo no_codingtool; return; }
 case "$("$RCT" get gHMI fREMOTE_HMI 2>&1)" in
 *NICHT_AKTIV*|*nicht_aktiv*) echo nicht_aktiv;;
 *RESTRICTED*|*restricted*) echo restricted;;
 *AKTIV*|*aktiv*) echo aktiv;;
 *) echo unknown;;
 esac
}
MAN="$PAY/AAPlugin.manifest"
CN=; CN_SRC=
for C in "$USB/connector.txt" "$USB/CONNECTOR.TXT"; do
 [ -f "$C" ] || continue
 read CN < "$C"
 CN=${CN%[[:space:]]}
 case "$CN" in ''|*[!0-9]*) echo "CONNECTOR_IGNORED '$CN' (digits only)"; CN=;; *) CN_SRC=stick;; esac
 break
done
AID=; AST=
[ -f "$AUTO" ] && read AID AST < "$AUTO"
case "$AID" in ''|*[!0-9]*) AID=; AST=;; esac
if [ -z "$CN_SRC" ] && [ -n "$AID" ]; then CN=$AID; CN_SRC=auto; fi
[ -n "$CN" ] && { set_id "$CN"; echo "CONNECTOR $CN ($CN_SRC)"; }
# Did this plugin load in this boot? Only asked when the flash already holds this payload, so a
# missing menu is not a pending install. The plugin writes $LOADED at start (RAM: gone at reboot).
if [ ! -f "$RESTART" ] && [ "$CN_SRC" != stick ] && "$V" verify "$TARGET/AAPlugin.so" "$PAY/AAPlugin.so" &&
   "$V" verify "$TARGET/AAPlugin.xml" "$PAY/AAPlugin.xml" && manifest_id "$TARGET/AAPlugin.manifest"; then
 CUR=$MI
 I=0
 while [ ! -f "$LOADED" ] && [ "$I" -lt 60 ]; do
  [ "$I" = 0 ] && { prog "70 WAITING FOR THE PLUGIN"; echo "PLUGIN_WAIT up to 60 s"; }
  sleep 1; I=$((I+1))
 done
 if [ -f "$LOADED" ]; then
  echo "PLUGIN_LOADED connector $CUR"
  [ "$AST" = ok ] && [ "$AID" = "$CUR" ] || { echo "$CUR ok" > "$AUTO"; set_id "$CUR"; }
 else
  RH=$(remote_hmi)
  if [ "$RH" != aktiv ]; then
   echo "PLUGIN_NOT_LOADED REMOTE_HMI=$RH: connector $CUR kept (code REMOTE_HMI=aktiv first)"
  else
   case "$AST" in
   try:*)
    ORIG=${AST#try:}
    echo "$ORIG gave_up" > "$AUTO"; set_id "$ORIG"
    echo "PLUGIN_NOT_LOADED with connector $CUR nor $ORIG: back to $ORIG (check the plugin files, or put connector.txt)";;
   gave_up)
    echo "PLUGIN_NOT_LOADED: connector check already gave up with $CUR (connector.txt on the stick to force one)";;
   *)
    case "$CUR" in 0) NEW=124;; *) NEW=0;; esac
    echo "$NEW try:$CUR" > "$AUTO"; set_id "$NEW"
    echo "PLUGIN_NOT_LOADED with connector $CUR and REMOTE_HMI aktiv: trying $NEW";;
   esac
  fi
 fi
elif [ "$AST" = gave_up ]; then
 echo "$AID ok" > "$AUTO"   # new plugin files: the check may run again after them
fi
src() { case "$1" in manifest) echo "$MAN";; *) echo "$PAY/AAPlugin.$1";; esac; }
PCHG=0
for S in so xml manifest; do "$V" verify "$TARGET/AAPlugin.$S" "$(src $S)" || PCHG=1; done
LCHG=0
[ -f "$LEGACY/CicMenuDemo.so" ] && LCHG=1
if [ "$PCHG" = 1 ] || [ "$LCHG" = 1 ]; then
 if [ "$LCHG" = 1 ]; then
  mkd "$USB/AALEGACY" || exit 84
  cp "$LEGACY"/* "$USB/AALEGACY/" || { echo LEGACY_BACKUP_FAILED_NO_CHANGE; flush; exit 84; }
  for LF in "$LEGACY"/*; do
   [ -f "$LF" ] && "$V" verify "$USB/AALEGACY/${LF##*/}" "$LF" || { echo LEGACY_BACKUP_FAILED; exit 84; }
  done
  echo "LEGACY_BACKED_UP"
 fi
 flush
 echo "EFS_BEFORE: $(mount 2>&1 | grep EFS_RO)"; ls -ld "$PLUG" "$TARGET" 2>&1
 flash_rw || { echo REMOUNT_RW_FAILED; exit 85; }
 if [ "$PCHG" = 1 ]; then
  mkd "$TARGET" || { echo "PLUGIN_DIR_FAILED $TARGET"; exit 86; }
  # Only changed files consume flash. Never unlink the working copy to make space.
  for S in so xml manifest; do
   [ ! -f "$TARGET/.AAPlugin.$S.new" ] || rm -f "$TARGET/.AAPlugin.$S.new"
   [ ! -f "$TARGET/AAPlugin.$S.new" ] || rm -f "$TARGET/AAPlugin.$S.new"
  done
  for S in so xml manifest; do
   apply_one "$(src "$S")" "$TARGET/AAPlugin.$S" 555 "$PREV/flash" || {
    echo "PLUGIN_WRITE_FAILED AAPlugin.$S"; ls -ld "$PLUG" "$TARGET"; exit 86
   }
  done
 fi
 if [ "$LCHG" = 1 ]; then
  rm -f "$LEGACY"/* && rmdir "$LEGACY" && echo "LEGACY_REMOVED" || echo "LEGACY_REMOVE_FAILED"
 fi
 flash_ro || exit 86
 echo PLUGIN_INSTALLED; CHANGED=1
else
 echo PLUGIN_SAME
fi
# ---- 2c. alternative HmiMain from /mnt/hbuser (e.g. F30 Rev 76617, run with
# -ro=/mnt/hbuser/f30/ro): it reads plugin manifests from its own ro/Plugins.
# The manifest points to the flash .so, so only .xml/.manifest are needed.
# Skipped when that folder does not exist.
for ALT in /mnt/hbuser/*/ro/Plugins; do
 [ -d "$ALT" ] || continue
 mkd "$ALT/AAP" || { echo "ALT_DIR_FAIL $ALT"; exit 86; }
 for S in xml manifest; do
  apply_one "$(src "$S")" "$ALT/AAP/AAPlugin.$S" 644 "$ALT/AAP/.install-prev" || { echo "ALT_WRITE_FAILED $ALT $S"; exit 86; }
 done
 ls -l "$ALT/AAP"
done
# Persist across installer invocations, including a failed sysreboot. Only
# a CIC restart clears RAM. Do this before dropping rollback protection.
if [ "$CHANGED" = 1 ]; then
 echo "@VERSION@" > "$RESTART" || { echo REBOOT_MARK_FAILED; exit 88; }
fi
# Commit after all required destinations have been verified.
flush
rm -f "$PREV/pending" || exit 88
TX=0
flush
backups 0 || echo WARNING_BACKUP_CLEANUP
rmdir "$PREV" 2>/dev/null
# Optional settings from the stick root (keymap.txt, vlead_ms.txt,
# video.txt, driver.txt, gps.txt, dra300_ms.txt, maxfps.txt (video ACK pacing, 5..60, 0 off), any letter case).
# File on the stick -> installed; not on the stick (or first word "default") -> the
# copy on the CIC is removed and the built-in default applies.
# Settings are read at each AA start: they never trigger a reboot.
# A stick pulled out early must take nothing off the car (as the CarPlay port): every file then
# looks "not on the stick". Removals only while the stick's payload is still there.
stick_here() { [ -f "$PAY/AAPlugin.so" ] && [ -f "$PAY/AAPlugin.xml" ]; }
for N in keymap vlead_ms video driver gps dra300_ms maxfps; do
 stick_here || { echo "STICK_GONE: settings left as they are"; break; }
 typeset -u U=$N
 F=
 for S in "$USB/$N.txt" "$USB/$N.TXT" "$USB/$U.TXT"; do
  [ -f "$S" ] && { F=$S; break; }
 done
 if [ -z "$F" ]; then
  [ -f "$DIR/$N.txt" ] && { rm -f "$DIR/$N.txt"; echo "SETTING_REMOVED $N.txt (not on stick -> built-in default)"; }
  continue
 fi
 read W < "$F"
 case "$W" in
 default*) rm -f "$DIR/$N.txt"; echo "SETTING_REMOVED $N.txt"; continue;;
 esac
 if "$V" verify "$DIR/$N.txt" "$F"; then echo "SETTING_SAME $N.txt"
 else apply_one "$F" "$DIR/$N.txt" 644 "" || echo "WARNING SETTING_FAILED $N.txt"; fi
done
# Test switches (flag files): segt.on on the stick root -> installed, missing -> removed.
for N in segt; do
 if [ -f "$USB/$N.on" ] || [ -f "$USB/$N.ON" ]; then
  [ -f "$DIR/$N.on" ] && echo "SWITCH_SAME $N.on" || { : > "$DIR/$N.on" && echo "SWITCH_ON $N.on"; }
 else
  stick_here && [ -f "$DIR/$N.on" ] && { rm -f "$DIR/$N.on"; echo "SWITCH_OFF $N.on"; }
 fi
done
# Retired AA files only. Run after the DSP and main plugin checks, even on
# an unchanged install. Leave USB contents and the reboot decision alone.
for OLD in zoom.on center.on wide.on right.on full.on fullscreen.txt \
           full_video.txt full_geom.txt geom.txt geomzoom.txt geomwide.txt \
           dspl2.on fastswitch.on cpr.on carmine.txt voice_out.txt; do
 [ -f "$DIR/$OLD" ] || continue
 if rm -f "$DIR/$OLD"; then
  echo "OBSOLETE_REMOVED $OLD"
 else
  echo "WARNING OBSOLETE_REMOVE_FAILED $OLD"
 fi
done
# Read-only settings check (idea from PR #99): what AA needs and whether it is in place.
# codingtool here only reads (its "set" is compiled out); no pidin, nothing written on the CIC.
# Report on the stick: AASETTINGS.TXT.
settings_check() {
 have() { [ -s "$1" ] && echo yes || echo no; }
 echo "SETTINGS_CHECK AAPlugin @VERSION@"
 boot_info
 if [ -f "$RESTART" ]; then echo reboot_pending=yes; else echo reboot_pending=no; fi
 echo "plugin_files=$(have "$TARGET/AAPlugin.so")"
 echo "runtime=$(have "$DIR/libcicaa.so")"
 echo "certificate=$(have "$DIR/hu.crt")"
 HP=missing; [ -f "$DIR/hmi_profile.txt" ] && read HP < "$DIR/hmi_profile.txt"
 echo "hmi_profile=$HP"
 CT=
 for C in /opt/bin/codingtool /mnt/EFS_RO/opt/bin/codingtool; do [ -x "$C" ] && { CT=$C; break; }; done
 RH=unknown
 if [ -z "$CT" ]; then RH=no_codingtool
 else
  L=$("$CT" get gHMI fREMOTE_HMI 2>&1)
  echo "REMOTE_HMI_RAW $L"
  case "$L" in
  *NICHT_AKTIV*|*nicht_aktiv*) RH=nicht_aktiv;;
  *RESTRICTED*|*restricted*) RH=restricted;;
  *AKTIV*|*aktiv*) RH=aktiv;;
  esac
 fi
 echo "REMOTE_HMI=$RH"
 case "$RH" in
 aktiv) echo "RESULT OK: Android Auto menu enabled";;
 nicht_aktiv) echo "RESULT CODE HU_CIC REMOTE_HMI=aktiv (NCS Expert / E-Sys / BimmerCode), then restart the CIC";;
 *) echo "RESULT REMOTE_HMI not read: check it with a coding app (wanted: aktiv)";;
 esac
}
prog "95 CHECKING SETTINGS"
settings_check > "$USB/AASETTINGS.TXT" 2>&1 || echo "WARNING SETTINGS_CHECK_FAILED"
cat "$USB/AASETTINGS.TXT"
ls -l "$TARGET" "$DIR"
flush
if [ "$CHANGED" = 1 ]; then
 echo "INSTALLED_REBOOTING"
 prog "100 DONE - RESTARTING CIC"
 sleep 4
 flush
 "$V" sysreboot || { echo REBOOT_FAILED; exit 90; }
else
 echo "UP_TO_DATE_NO_REBOOT"
 prog "100 ALREADY UP TO DATE"
fi
flush
exit 0
