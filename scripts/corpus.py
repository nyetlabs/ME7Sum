"""One ecu-corpus checkout for the tests.

CORPUS, when set. Otherwise ../ecu-corpus beside this repo when that
checkout has corpus.tsv. Otherwise the ecu-corpus/ submodule.
"""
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
