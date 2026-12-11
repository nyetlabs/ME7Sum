#!/usr/bin/env python3
"""Print one checksums=ok image for each M/ME family, one path per line.

Without a corpus, print the two local modified images. REQUIRE_CORPUS=1
makes a missing corpus or a missing family image a failure.
"""
import os
import sys
from pathlib import Path

from corpus import corpus_dir, one_per_family, shown

ROOT = Path(__file__).resolve().parent.parent
FALLBACK = (
    Path("testdata/modified/4Z7907551AA-disable-P1681.bin"),
    Path("testdata/modified/8D0907551M-0002-5120.bin"),
)


def main():
    os.chdir(ROOT)
    corpus = corpus_dir(ROOT)
    paths = one_per_family(corpus)
    existing = [p for p in paths if p.is_file()]
    missing = [p for p in paths if not p.is_file()]
    required = os.environ.get("REQUIRE_CORPUS") == "1"
    if missing and required:
        sys.exit("\n".join(f"MISSING {shown(p)}" for p in missing))
    if not existing:
        if required:
            sys.exit(f"no corpus at {shown(corpus)} and REQUIRE_CORPUS=1 (see BUILD.md)")
        if paths:
            print("\n".join(f"MISSING {shown(p)}" for p in missing), file=sys.stderr)
        print(f"no corpus images at {shown(corpus)}, using testdata/modified", file=sys.stderr)
        existing = list(FALLBACK)
    elif missing:
        print("\n".join(f"MISSING {shown(p)}" for p in missing), file=sys.stderr)
    for path in existing:
        print(shown(path))


if __name__ == "__main__":
    main()
