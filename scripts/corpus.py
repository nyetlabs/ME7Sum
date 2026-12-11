"""One ecu-corpus checkout for the tests.

CORPUS, when set. Otherwise ../ecu-corpus beside this repo when that
checkout has corpus.tsv. Otherwise the ecu-corpus/ submodule.
"""
import csv
import os
from pathlib import Path


def corpus_dir(root):
    chosen = os.environ.get("CORPUS")
    if chosen:
        return Path(chosen)
    sibling = Path(root).resolve().parent / "ecu-corpus"
    if (sibling / "corpus.tsv").is_file():
        return sibling
    return Path(root) / "ecu-corpus"


def shown(path):
    """Path relative to the current directory, for the lines the tests print."""
    try:
        return Path(os.path.relpath(path, Path.cwd()))
    except ValueError:
        return Path(path)


def image_path(corpus, name):
    """ecu-corpus manifest.Group: drop a letter index, keep a digit."""
    part = name.split("-", 1)[0]
    if len(part) > 9 and "A" <= part[9] <= "Z":
        part = part[:9]
    return Path(corpus) / "images" / part / f"{name}.bin"


def one_per_family(corpus):
    """One checksums=ok image per M/ME family.

    An image with rsa=none wins over a Bosch signature when both exist,
    and a file on disk wins over a missing one. Order is the family name.
    """
    tsv = Path(corpus) / "corpus.tsv"
    if not tsv.is_file():
        return []
    best = {}
    with tsv.open(newline="") as fh:
        for row in csv.DictReader(fh, delimiter="\t"):
            if row.get("checksums") != "ok" or not row.get("family"):
                continue
            path = image_path(corpus, row["name"])
            rank = (not path.is_file(), row.get("rsa") != "none")
            prev = best.get(row["family"])
            if prev is None or rank < prev[0]:
                best[row["family"]] = (rank, path)
    return [best[fam][1] for fam in sorted(best)]
