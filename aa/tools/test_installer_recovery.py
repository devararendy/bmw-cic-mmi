"""Run the AA installer in an isolated tree with mocked CIC devices and failures."""
from pathlib import Path
import tempfile
import subprocess
from build import compact_descriptor

root = Path(__file__).resolve().parents[1]
src = (root / "installer/copie_scr.plain.sh").read_text()
shell = Path("C:/Program Files/Git/bin/bash.exe")
bash = str(shell) if shell.exists() else "bash"
# Redirect all CIC paths, including absolute paths used by the exit trap.
src = src[src.index("umask 022"):]
for path in ("mnt", "fs", "tmp", "dev"):
    src = src.replace("/"+path+"/", "./"+path+"/")
src = src.replace("/bin/sync", "sync").replace("./dev/null", "/dev/null")
mock = r"""
sleep() { :; }
sync() { :; }
df() { if [ "$FAIL" = space ]; then echo "flash 512 512 0 100% /mnt/EFS_RO"; else echo "unknown"; fi; }
mount() {
 echo "$*" >> mounts
 case "$1" in
 -uw) [ "$FAIL" != rw ];;
 -ur) [ "$FAIL" != ro ];;
 -u) return 1;;
 *) echo EFS_RO;;
 esac
}
cp() {
 case "$FAIL:$2" in
 manifest:*/EFS_RO/*/AAPlugin.so.new|flash:*/EFS_RO/*/AAPlugin.xml.new|alt:*/hbuser/*/AAPlugin.xml.new|log:*/AALOGS/*/plugin.log|hdd:*/cicaalive.new) return 1;;
 esac
 command cp "$@"
}
"""
helper = """#!/bin/sh
case "$1" in
 verify) cmp -s "$2" "$3";;
 image) [ "$2" = 2363004 ];;
 patch) [ "$FAIL" != dsp ] && echo image > "$2";;
 sysreboot) [ "$FAIL" != restart ] || exit 1
 rm -f dev/shmem/aap.reboot_pending dev/shmem/aap.runtime dev/shmem/aap.loaded
 echo reboot >> reboots;;
 *) exit 0;;
esac
"""
with tempfile.TemporaryDirectory() as tmp:
    base = Path(tmp)
    usb = base / "fs/usb0"
    pay = usb / "AAP"
    hdd = base / "mnt/hbdebug/aap"
    flash = base / "mnt/EFS_RO/Hmi/data/ro/Plugins/AAP"
    alt = base / "mnt/hbuser/f30/ro/Plugins/AAP"
    for folder in (pay/"cpldsp", hdd/"logs", flash, alt, base/"tmp", base/"dev/shmem"):
        folder.mkdir(parents=True)
    for name in ("dspload", "cpldsp/dspload"):
        (pay/name).write_bytes(helper.encode())
    for name in ("AAPlugin.so","libcicaa.so","libaahmi.so","aadsp","cicaalive","cpldsp/h264blob_2363004.bin"):
        (pay/name).write_text("new")
    for name in ("AAPlugin.xml", "AAPlugin.manifest"):
        (pay/name).write_bytes(compact_descriptor(root/"src/plugin"/name))
    (usb/"connector.txt").write_bytes(b"124\r\n")
    (pay/"cpldsp/hd.on").write_bytes(b"2363004\n")
    (hdd/"logs/plugin.log").write_text("first")
    for folder in (flash,alt):
        for name in ("AAPlugin.xml","AAPlugin.manifest"):
            (folder/name).write_text("old")
    (flash/"AAPlugin.so").write_text("old")
    (hdd/"libcicaa.so").write_text("old")
    def run(fail, rc):
        r = subprocess.run([bash], input=(mock+"export FAIL="+fail+"\n"+src).encode(),
                           cwd=base, capture_output=True, timeout=90)
        assert (usb/"AAINSTALL.TXT").exists(), (r.returncode,r.stderr)
        log = (usb/"AAINSTALL.TXT").read_text()
        assert r.returncode==rc,(fail,r.returncode,r.stderr,log[-1500:])
        print(fail or "install",rc,flush=True)
        return log
    for fail, rc in (("space",86),("hdd",82),("dsp",87),("rw",85),("flash",86),("alt",86),("ro",86)):
        log = run(fail,rc)
        if fail == "space": assert "PLUGIN_NO_SPACE" in log
        assert not (hdd/"libaahmi.so").exists()
        assert "ROLLBACK_OK" in log or fail=="ro",log
        assert (hdd/"libcicaa.so").read_text()=="old"
        assert not (hdd/"cicaalive").exists() and not (hdd/"hd.on").exists()
        assert (flash/"AAPlugin.so").read_text()=="old"
        for folder in (flash,alt):
            assert (folder/"AAPlugin.xml").read_text()=="old"
        assert not (base/"reboots").exists()
    assert (usb/"AALOGS/1/plugin.log").read_text()=="first"
    # Simulate power loss after replacing the library but before committing.
    prev=hdd/".install-prev"
    (prev/"pending").touch()
    (prev/"libcicaa.so").write_text("old")
    (hdd/"libcicaa.so").write_text("interrupted")
    (pay/"aadsp").write_text("")
    assert "INTERRUPTED_INSTALL" in run("",81)
    assert (hdd/"libcicaa.so").read_text()=="old"
    (pay/"aadsp").write_text("new")
    (hdd/"logs/plugin.log").write_text("second")
    assert "LOG_RETAINED" in run("log",0)
    assert (hdd/"logs/plugin.log").read_text()=="second"
    for folder in (flash,alt):
        assert (folder/"AAPlugin.manifest").read_bytes() == (pay/"AAPlugin.manifest").read_bytes().replace(b"<id>0</id>", b"<id>124</id>")
    assert (flash/"AAPlugin.so").read_text()=="new"
    assert (base/"mounts").read_text().splitlines()[-1].startswith("-ur ")
    mounts=(base/"mounts").read_bytes()
    assert "UP_TO_DATE_NO_REBOOT" in run("",0)
    assert (base/"mounts").read_bytes()==mounts
    assert (base/"reboots").read_text().splitlines()==["reboot"]
    assert (usb/"AALOGS/1/plugin.log").read_text()=="first"
    assert (usb/"AALOGS/3/plugin.log").read_text()=="second"
    assert not prev.exists()
    (usb/"connector.txt").write_bytes(b"0")
    assert "PLUGIN_INSTALLED" in run("manifest",0)
    for folder in (flash,alt):
        assert (folder/"AAPlugin.manifest").read_bytes() == (pay/"AAPlugin.manifest").read_bytes()
    assert (base/"reboots").read_text().splitlines()==["reboot","reboot"]
    shm = base/"dev/shmem"
    pending = shm/"aap.reboot_pending"
    (shm/"aap.loaded").write_text("1.1.2\n")
    (shm/"aap.runtime").write_text("1.1.2\n")
    (hdd/"logs/cicaa.log").write_text("=== libcicaa 1.1.2 ===")
    (pay/"libcicaa.so").write_text("updated")
    log = run("restart",90)
    assert "REBOOT_FAILED" in log and pending.exists()
    assert (hdd/"libcicaa.so").read_text()=="updated"
    versions = next((usb/"AALOGS").glob("*/cicaa.log")).with_name("VERSIONS.TXT").read_text()
    assert "last_libcicaa_started_this_boot=1.1.2" in versions
    assert "plugin_seen_this_boot=1.1.2" in versions
    assert "reboot_pending=yes" in (usb/"AASETTINGS.TXT").read_text()
    log = run("",0)
    assert "REBOOT_PENDING_RETRY" in log and "INSTALLED_REBOOTING" in log
    assert not pending.exists()
    (hdd/"logs/cicaa.log").write_text("after reboot")
    assert "UP_TO_DATE_NO_REBOOT" in run("",0)
    assert "reboot_pending=no" in (usb/"AASETTINGS.TXT").read_text()
    assert (base/"reboots").read_text().splitlines()==["reboot"]*3
print("PASS rollback, recovery, connector, logs, failed reboot retry, repeat install")
