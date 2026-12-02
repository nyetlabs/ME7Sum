#!/usr/bin/env python3
"""Correct a mutated testdata image twice and require the same output.

Uses testdata/ so the private corpus is not required. The RSA case depends
on the fixed resign seed: two corrections of one broken signature match.
"""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ME7SUM = os.environ.get("ME7SUM", "./me7sum")
IMAGE_RSA = ROOT / "testdata/modified/4Z7907551AA-disable-P1681.bin"
IMAGE_SUM = ROOT / "testdata/modified/8D0907551M-0002-5120.bin"

CSUM_RE = re.compile(r"^0x([0-9a-fA-F]+)-0x([0-9a-fA-F]+) (.+) CSUM$")
RANGE_RE = re.compile(r"^ 0x([0-9a-fA-F]+)-0x([0-9a-fA-F]+)$")


def run(args):
    proc = subprocess.run(args, text=True, capture_output=True)
    return proc.returncode, proc.stdout + proc.stderr


def parse_report(text):
    records = []
    cur = None
    for line in text.splitlines():
        csum = CSUM_RE.match(line)
        if csum:
            cur = {
                "start": int(csum.group(1), 16),
                "end": int(csum.group(2), 16),
                "name": csum.group(3),
                "ranges": [],
            }
            records.append(cur)
            continue
        rng = RANGE_RE.match(line)
        if rng and cur is not None:
            cur["ranges"].append((int(rng.group(1), 16), int(rng.group(2), 16)))
    return records


def stored_spans(records):
    return [(r["start"], r["end"]) for r in records]


def inside(off, spans):
    return any(s <= off <= e for s, e in spans)


def data_offset(records, name):
    spans = stored_spans(records)
    fallback = None
    for rec in records:
        if rec["name"] != name:
            continue
        for start, end in rec["ranges"]:
            if start <= end and not inside(start, spans):
                if start:
                    return start
                fallback = start
    return fallback


def record(records, name):
    for rec in records:
        if rec["name"] == name:
            return rec
    return None


def correct_twice(raw, off, label):
    blob = bytearray(raw)
    blob[off] ^= 0x01
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        src1 = d / "a.bin"
        src2 = d / "b.bin"
        out1 = d / "o1.bin"
        out2 = d / "o2.bin"
        src1.write_bytes(blob)
        src2.write_bytes(blob)
        rc1, text1 = run([ME7SUM, str(src1), str(out1)])
        rc2, text2 = run([ME7SUM, str(src2), str(out2)])
        if rc1 or rc2 or not out1.is_file() or not out2.is_file():
            sys.exit(f"{label}: correction failed\n{text1}\n{text2}")
        if out1.read_bytes() != out2.read_bytes():
            sys.exit(f"{label}: two corrections differ")
        rc3, text3 = run([ME7SUM, str(out1)])
        if rc3:
            sys.exit(f"{label}: third run failed\n{text3}")
        return text1


def load(image):
    if not image.is_file():
        sys.exit(f"missing {image}")
    with tempfile.TemporaryDirectory() as tmp:
        report = Path(tmp) / "report.txt"
        rc, text = run([ME7SUM, "-r", str(report), str(image)])
        if rc:
            sys.exit(f"report failed for {image}\n{text}")
        records = parse_report(report.read_text())
    return image.read_bytes(), records


def main():
    raw_sum, rec_sum = load(IMAGE_SUM)
    raw_rsa, rec_rsa = load(IMAGE_RSA)
    cases = [
        (raw_sum, rec_sum, "multipoint word sum", "data"),
        (raw_sum, rec_sum, "CRC32 blocks", "data"),
        (raw_sum, rec_sum, "main program word sum", "data"),
        (raw_sum, rec_sum, "CRC32 blocks", "stored"),
        (raw_rsa, rec_rsa, "RSA signature", "stored"),
    ]
    for raw, records, name, kind in cases:
        rec = record(records, name)
        if rec is None:
            sys.exit(f"no record {name}")
        if kind == "data":
            off = data_offset(records, name)
            if off is None:
                sys.exit(f"no data byte outside stored checksums for {name}")
        else:
            off = rec["start"]
        text = correct_twice(raw, off, f"{name} {kind}")
        if kind == "stored" and "FIXED" not in text and "ERROR" not in text:
            sys.exit(f"{name} stored flip did not report a failure")
        print(f"ok {name} {kind} @0x{off:x}")


if __name__ == "__main__":
    main()
