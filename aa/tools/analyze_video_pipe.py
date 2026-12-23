"""Read cicaalive.log. DSP work overlaps, so subtract wall service only.
The residual includes input transport, queueing and completion polling.
Tile sizes are ideal payload on sampled changed strips, excluding PCI setup.
"""
import re
import sys
from pathlib import Path
from statistics import median

host = re.compile(r"PIPE id=(\d+) rx_send_us=(\d+) send_ready_us=(\d+)")
dsp = re.compile(r"rgb: PIPE id=(\d+) service_us=(\d+) dec=(\d+) conv=(\d+) pci=(\d+)")
tiles = re.compile(r"rgb: tiles n=(\d+) full_B=(\d+) b64=(\d+) b128=(\d+)")


def analyze(text):
    for num, session in enumerate(re.split(r"cicaalive [^\n]* start pid=", text), 0):
        def index(pattern):
            result = {}
            for key, *values in pattern.findall(session):
                result[key] = None if key in result else tuple(map(int, values))
            return result
        h, d = index(host), index(dsp)
        samples = []
        for key in h.keys() & d.keys():
            if not h[key] or not d[key]:
                continue
            rx, elapsed = h[key]
            service, dec, conv, pci = d[key]
            if elapsed >= service > 0:
                samples.append((rx, elapsed-service, service, dec, conv, pci))
        if samples:
            labels = "rx_send queue_est service decode convert pci".split()
            print(f"Session {num} paired={len(samples)} host_ids={len(h)} dsp_ids={len(d)} median_ms",
                  *(f"{name}={median(col)/1000:.2f}" for name,col in zip(labels,zip(*samples))))
        counts = tiles.findall(session)
        if counts:
            n, full, a, b = [sum(map(int,col)) for col in zip(*counts)]
            if full:
                print(f"Session {num} strips={n} ideal savings vs full strips: 64px={1-a/full:.1%} 128px={1-b/full:.1%}")


if __name__ == "__main__":
    analyze(Path(sys.argv[1]).read_text(errors="replace"))
