#!/bin/ksh
# Removes CarPlay (with the Android screen) and Android Auto from the BMW CIC HIGH without a menu or a question
# (encoded as the stick's copie_scr.sh). For when the install menu does not come up.
# Each one goes with the menu's own INSTMENU/uninstall.sh: a problem with one does not stop the other.
# Restarts the CIC once if something was removed; with nothing left to remove it does nothing.
# Report: RECOVERY.TXT. Logs of both: UNINSTALL/<aa|cpl>/.
PATH=/bin:/usr/bin:/sbin:/usr/sbin:/opt/bin:/mnt/EFS_RO/opt/bin:/mnt/EFS_RO/bin:/proc/boot
export PATH
umask 022
# The stick: the folder the CIC's script launcher found copie_scr.sh in ($1), as in CarPlay's own recovery script.
USB=$1
[ -n "$USB" ] && [ -f "$USB/copie_scr.sh" ] || USB=/fs/usb0
RB=/tmp/rec_reboot
V=/tmp/rec_dspload
echo "=== CarPlay and Android Auto removal ===" >>"$USB/RECOVERY.TXT" || exit 80
exec >>"$USB/RECOVERY.TXT" 2>&1
date
[ -f "$USB/INSTMENU/uninstall.sh" ] || {
    echo NO_UNINSTALL_SCRIPT
    exit 81
}
rm -f "$RB" "$V"
# The restart helper goes to RAM before anything is removed.
for H in "$USB/CPL/dspload" /mnt/hbdebug/cpl/dspload /mnt/hbdebug/aap/dspload; do
    [ -f "$H" ] || continue
    cp "$H" "$V" && chmod 755 "$V" && "$V" verify "$V" "$H" && break
    rm -f "$V"
done
BAD=0
for P in aa cpl; do
    INST_STICK="$USB" UN_REBOOT="$RB" ksh "$USB/INSTMENU/uninstall.sh" "$P" || {
        echo "FAILED $P"
        BAD=1
    }
done
/bin/sync 2>/dev/null
sync 2>/dev/null
[ "$BAD" = 0 ] && echo ALL_REMOVED || echo "NOT_ALL_REMOVED (see above)"
if [ ! -f "$RB" ]; then
    echo NOTHING_CHANGED_NO_REBOOT
elif [ -x "$V" ]; then
    echo REBOOTING
    sync 2>/dev/null
    "$V" sysreboot
else
    echo "NO_REBOOT_HELPER (restart the CIC by hand: hold the volume knob 25 s)"
fi
rm -f "$V" "$RB"
exit "$BAD"
