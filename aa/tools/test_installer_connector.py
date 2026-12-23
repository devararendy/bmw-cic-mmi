"""Installer's automatic MOST connector id (0 <-> 124), in an isolated tree with mocked CIC tools."""
from pathlib import Path
import tempfile
import subprocess

root = Path(__file__).resolve().parents[1]
src = (root / "installer/copie_scr.plain.sh").read_text()
shell = Path("C:/Program Files/Git/bin/bash.exe")
bash = str(shell) if shell.exists() else "bash"
src = src[src.index("umask 022"):]
for path in ("mnt", "fs", "tmp", "dev"):
    src = src.replace("/"+path+"/", "./"+path+"/")
src = src.replace("/bin/sync", "sync").replace("./dev/null", "/dev/null")
mock = r"""
sleep() { :; }
sync() { :; }
mount() { case "$1" in -uw|-ur) return 0;; -u) return 1;; *) echo EFS_RO;; esac; }
"""
helper = """#!/bin/sh
case "$1" in
 verify) cmp -s "$2" "$3";;
 image) [ "$2" = 2363004 ];;
 patch) echo image > "$2";;
 sysreboot) rm -f dev/shmem/aap.reboot_pending; echo reboot >> reboots;;
 *) exit 0;;
esac
"""
coding = """#!/bin/sh
echo "codingtool set  gHMI fREMOTE_HMI v$RH # 0x1"
"""
with tempfile.TemporaryDirectory() as tmp:
    base = Path(tmp)
    usb = base/"fs/usb0"; pay = usb/"AAP"; hdd = base/"mnt/hbdebug/aap"
    flash = base/"mnt/EFS_RO/Hmi/data/ro/Plugins/AAP"; shm = base/"dev/shmem"
    ct = base/"mnt/EFS_RO/opt/bin/codingtool"
    for folder in (pay/"cpldsp", hdd, flash, shm, base/"tmp", ct.parent):
        folder.mkdir(parents=True, exist_ok=True)
    for name in ("dspload", "cpldsp/dspload"):
        (pay/name).write_bytes(helper.encode())
    ct.write_bytes(coding.encode()); ct.chmod(0o755)
    for name in ("AAPlugin.so","libcicaa.so","libaahmi.so","aadsp","cicaalive","cpldsp/h264blob_2363004.bin"):
        (pay/name).write_text("new")
    for name in ("AAPlugin.xml", "AAPlugin.manifest"):
        (pay/name).write_bytes((root/"src/plugin"/name).read_bytes())
    (pay/"cpldsp/hd.on").write_bytes(b"2363004\n")
    auto = hdd/"connector_auto.txt"; loaded = shm/"aap.loaded"
    def flash_id():
        t = (flash/"AAPlugin.manifest").read_text()
        return t[t.index("<id>")+4:t.index("</id>")]
    def reboots():
        f = base/"reboots"
        return len(f.read_text().splitlines()) if f.exists() else 0
    def run(rh="AKTIV", is_loaded=False):
        loaded.unlink(missing_ok=True)
        if is_loaded: loaded.write_text("1")
        r = subprocess.run([bash], input=(mock+"export RH="+rh+"\n"+src).encode(),
                           cwd=base, capture_output=True, timeout=120)
        log = (usb/"AAINSTALL.TXT").read_text()
        assert r.returncode == 0, (r.returncode, r.stderr, log[-1500:])
        return log
    log = run()                                    # first install: no check, payload id 0
    assert "PLUGIN_WAIT" not in log and flash_id() == "0" and not auto.exists() and reboots() == 1
    log = run(is_loaded=True)                      # loads with 0: remembered, nothing changes
    assert "PLUGIN_LOADED connector 0" in log and auto.read_text().split() == ["0","ok"] and reboots() == 1
    log = run(rh="NICHT_AKTIV")                    # not loaded, REMOTE_HMI off: id kept
    assert "REMOTE_HMI=nicht_aktiv" in log and flash_id() == "0" and reboots() == 1
    log = run()                                    # not loaded, REMOTE_HMI on: try 124
    assert "trying 124" in log and flash_id() == "124" and auto.read_text().split() == ["124","try:0"] and reboots() == 2
    log = run()                                    # 124 does not load either: back to 0, give up
    assert "back to 0" in log and flash_id() == "0" and auto.read_text().split() == ["0","gave_up"] and reboots() == 3
    log = run()                                    # given up: no more flips
    assert "gave up" in log and flash_id() == "0" and reboots() == 3
    (pay/"AAPlugin.so").write_text("newer")
    log = run()                                    # new plugin files: installed, check re-armed
    assert auto.read_text().split() == ["0","ok"] and reboots() == 4
    log = run()                                    # try 124 again ...
    assert flash_id() == "124" and reboots() == 5
    log = run(is_loaded=True)                      # ... and it loads: kept
    assert "PLUGIN_LOADED connector 124" in log and auto.read_text().split() == ["124","ok"] and reboots() == 5
    (pay/"AAPlugin.so").write_text("newest")
    log = run(is_loaded=True)                      # a later install keeps the found 124
    assert "CONNECTOR 124 (auto)" in log and flash_id() == "124" and reboots() == 6
    (usb/"connector.txt").write_bytes(b"0\r\n")
    log = run()                                    # connector.txt on the stick always wins, no check
    assert "CONNECTOR 0 (stick)" in log and "PLUGIN_WAIT" not in log and flash_id() == "0" and reboots() == 7
print("PASS connector auto id: wait, REMOTE_HMI gate, try, give up, re-arm, keep found id, stick override")
