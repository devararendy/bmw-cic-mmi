"""Exercise the actual installer cleanup in a temporary HDD directory."""
from pathlib import Path
import subprocess
import tempfile

src = (Path(__file__).resolve().parents[1] / "installer/copie_scr.plain.sh").read_text()
shell = Path("C:/Program Files/Git/bin/bash.exe")
bash = str(shell) if shell.exists() else "bash"
subprocess.run([bash, "-n"], input=src, text=True, check=True)
start = src.index("for OLD in ")
assert start > src.index("PLUGIN_WRITE_FAILED")
cleanup = src[start:src.index("\ndone", start)+5]
old = set("""zoom.on center.on wide.on right.on full.on fullscreen.txt full_video.txt
full_geom.txt geom.txt geomzoom.txt geomwide.txt dspl2.on fastswitch.on cpr.on
carmine.txt voice_out.txt""".split())
keep = set("""video.txt hd.on maxfps.txt keymap.txt logs.on custom.on aahistory.txt
autoconnect.on aaaudio.on hu.crt hu.key h264blob.bin mic_voice.txt segt.on
driver.txt gps.txt vlead_ms.txt dra300_ms.txt hmi_profile.txt""".split())
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    for folder in ("usb", "hdd"):
        (root/folder).mkdir()
        for name in old | keep:
            (root/folder/name).write_text("keep")
    for changed in (0, 1):
        script = f"DIR=hdd; USB=usb; CHANGED={changed}\n" + cleanup + f'\n[ "$CHANGED" = {changed} ]\n'
        result = subprocess.run([bash], input=script, cwd=tmp, text=True, capture_output=True, check=True)
        assert not result.stderr, result.stderr
        assert set(result.stdout.splitlines()) == (set() if changed else {"OBSOLETE_REMOVED "+n for n in old})
        assert {p.name for p in (root/"hdd").iterdir()} == keep
        assert {p.name for p in (root/"usb").iterdir()} == old | keep
        assert all(p.read_text()=="keep" for p in root.glob("*/*"))
print("PASS installer syntax, obsolete files, preserved files, USB, repeat and reboot flag")
