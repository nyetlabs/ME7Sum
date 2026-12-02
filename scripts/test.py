#!/usr/bin/env python3
import csv, os, subprocess, sys
from pathlib import Path

from corpus import corpus_dir, shown

root = Path(__file__).resolve().parent.parent
os.chdir(root)
corpus = corpus_dir(root)
me7sum = os.environ.get("ME7SUM", "./me7sum")
err = []

def check(image):
    label = shown(image)
    print(label, flush=True)
    if not Path(image).is_file():
        err.append(f"MISSING {label}")
        return
    proc = subprocess.run([me7sum, str(image)], text=True, capture_output=True)
    if proc.returncode:
        err.append(f"FAIL {label}")
        err.extend(l for l in proc.stdout.splitlines() if any(s in l for s in ("ABORT", "WARNING", "ERROR")))

tsv = corpus / "corpus.tsv"
if tsv.is_file():
    with tsv.open(newline="") as fh:
        rows = csv.DictReader(fh, delimiter="\t")
        missing = {"name", "checksums"} - set(rows.fieldnames or ())
        if missing:
            sys.exit("corpus.tsv: missing " + ", ".join(sorted(missing)))
        for row in rows:
            if row["checksums"] != "ok":
                continue
            name = row["name"]
            # ecu-corpus manifest.Group: drop a letter index, keep a digit.
            part = name.split("-", 1)[0]
            if len(part) > 9 and "A" <= part[9] <= "Z":
                part = part[:9]
            check(corpus / "images" / part / f"{name}.bin")
elif os.environ.get("REQUIRE_CORPUS") == "1":
    sys.exit(f"no corpus at {shown(corpus)} and REQUIRE_CORPUS=1 (see BUILD.md)")
else:
    print(f"no corpus at {shown(corpus)}, skipping corpus images (see BUILD.md)", file=sys.stderr)

for image in sorted(Path("testdata/modified").glob("*.bin")):
    check(image)
if err:
    sys.exit("\n".join(err))
