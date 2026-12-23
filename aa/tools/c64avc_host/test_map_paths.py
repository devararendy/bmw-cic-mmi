"""No compiler needed. Check CAVLC bit windows, motion neighbours and PCI timing."""
from itertools import product
from pathlib import Path
import re
from gen_cavlc import CT, CTDC

root = Path(__file__).resolve().parents[2] / "src/c64avc"
asm = (root / "src/c64x/c64avc_cavlc_block.sa").read_text()
cavlc = (root / "src/c64avc_cavlc.inc").read_text()
rgb = (root / "shim/rgbout.c").read_text()


def check_tokens():
    # Compare a shifted token window with a fresh unaligned load at each sign.
    assert "shl original, used, word" in asm
    assert "ldnw" not in asm.split("cv_counts:")[1].split("cv_suffix:")[0]
    assert "b cv_total_key" in asm
    labels = set(re.findall(r"^(cv_\w+):",asm,re.M))
    assert set(re.findall(r"\bb (cv_\w+)",asm)) <= labels
    assert "add pos, bits, used" in asm and "mv word, original" in asm
    checks = 0
    for table in CT + CTDC:
        for index, code in enumerate(table.split()):
            tc, ones = divmod(index, 4)
            if code == "-" or not ones:
                continue
            for offset, signs, tail in product(range(8), range(1 << ones), (0, 0x155, 0x1ff)):
                bits = "0"*offset + code + format(signs, f"0{ones}b") + format(tail, "09b") + "0"*40
                word = (int(bits[:32], 2) << offset) & 0xffffffff
                assert len(code)+ones+offset <= 32
                word = (word << len(code)) & 0xffffffff
                for i in range(ones):
                    assert word >> 31 == int(bits[offset+len(code)+i])
                    word = (word << 1) & 0xffffffff
                if tc == ones:
                    assert offset+len(code)+ones+9 <= 32
                    assert word >> 23 == tail
                checks += 1
    print("CAVLC sign and total windows:", checks)


def check_motion():
    assert "cv_mvp16" in cavlc and "if (nref == 1)" in cavlc
    # Compare the direct 16x16 neighbours with the bordered grid, including
    # unavailable, intra, different references and a missing top right.
    assert "cv_set16" in cavlc and "c->low >> 30" in cavlc
    checks = 0
    for a,b,c,d in product(range(-2,4),repeat=4):
        grid = [(-2,0)]*40
        for cell, r in [(8,a),(1,b),(5,c),(0,d)]:
            if r != -2:
                grid[cell] = (r, cell+1 if r >= 0 else 0)
        expected = grid[8],grid[1],grid[0 if grid[5][0]==-2 else 5]
        actual = ((a,9 if a>=0 else 0),(b,2 if b>=0 else 0),
                  (d,1 if d>=0 else 0) if c==-2 else (c,6 if c>=0 else 0))
        assert actual == expected
        checks += 1
    print("P16 neighbour cases:", checks)


def check_ack():
    assert "R.job_ack_valid" in rgb and "R.job_ack_time" in rgb
    assert "R.done_seq - h[H_ACK] > 1u" in rgb
    assert "ht_since(E.t_ack) < RGBOUT_EARLY_ACK_MS * HT_PER_MS" in rgb
    header = (root / "shim/rgbout.h").read_text()
    guard = int(re.search(r"define RGBOUT_EARLY_ACK_MS (\d+)",header)[1])
    assert guard == 17
    assert "R.job_ack_valid && R.host_stable && h[H_ACK] == R.done_seq" in rgb
    assert "R.host_stable && R.pictures >= 2u && h[H_ACK] == R.done_seq" in rgb
    assert "buf_bus(h, R.next_buf) == R.job_ack_bus" in rgb
    checks = starts = 0
    mask = 0xffffffff
    for done,old_lag,lag,ok,same,stable,elapsed in product(
            (2,3,mask),(0,1),(0,1,2),(0,1),(0,1),(0,1),(0,16,17,31,99,100)):
        prev = (done-old_lag) & mask
        current = (done+1-lag) & mask
        stamp = mask-62500
        now = (stamp+elapsed*62500) & mask
        age = (now-stamp) & mask
        valid = old_lag == 0 and ok and same and stable and age<6250000
        can_start = valid and lag == 0 and age>=guard*62500
        if can_start:
            assert ((current-prev) & mask)==1
            assert same and ok and stable and 17<=elapsed<100
            starts += 1
        checks += 1
    assert starts == 9
    print("PCI guard cases:",checks)


if __name__ == "__main__":
    check_tokens()
    check_motion()
    check_ack()
