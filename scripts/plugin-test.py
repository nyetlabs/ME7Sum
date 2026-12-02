#!/usr/bin/env python3
"""Load libme7sum and call the TunerPro exports. One stock bin per family
must match `me7sum in out`. A wrong slot and a short buffer must fail.
"""
import csv
import ctypes
import os
import subprocess
import sys
import tempfile
from pathlib import Path

from corpus import corpus_dir, shown

E_FAIL = 0x80004005
ROOT = Path(__file__).resolve().parent.parent
GUID = bytes([
    0x07, 0x1E, 0xC9, 0xA3, 0x46, 0x5B, 0x18, 0x4D,
    0x9F, 0x2A, 0x6E, 0x8D, 0x4C, 0x0B, 0x71, 0xF5,
])
SLOTS = ("ME7VAG", "ME72", "ME74", "ME78", "M38M59")
FAMILY = {
    "ME7.1": "ME7VAG",
    "ME7.1.1": "ME7VAG",
    "ME7.5": "ME7VAG",
    "ME71": "ME7VAG",
    "ME7.2": "ME72",
    "ME7.4.4": "ME74",
    "ME7.8": "ME78",
    "M3.82": "M38M59",
    "M5.92": "M38M59",
}


class PluginInfo(ctypes.Structure):
    _fields_ = [
        ("cbSize", ctypes.c_uint32),
        ("version", ctypes.c_uint32),
        ("guid", ctypes.c_uint8 * 16),
        ("count", ctypes.c_uint32),
        ("name", ctypes.c_char * 50),
        ("desc", ctypes.c_char * 512),
        ("author", ctypes.c_char * 100),
        ("version_text", ctypes.c_char * 16),
    ]


class ChecksumInfo(ctypes.Structure):
    _fields_ = [
        ("cbSize", ctypes.c_uint32),
        ("name", ctypes.c_char * 50),
        ("desc", ctypes.c_char * 512),
        ("id", ctypes.c_char * 16),
        ("flags", ctypes.c_uint32),
    ]


class CalcInfo(ctypes.Structure):
    _fields_ = [
        ("cbSize", ctypes.c_uint32),
        ("index", ctypes.c_uint32),
        ("bin", ctypes.c_void_p),
        ("binsize", ctypes.c_uint32),
        ("datastart", ctypes.c_uint32),
        ("dataend", ctypes.c_uint32),
        ("unused18", ctypes.c_uint32),
        ("storeaddress", ctypes.c_uint32),
        ("storesizebits", ctypes.c_uint32),
        ("storeflags", ctypes.c_uint32),
        ("elementsizebits", ctypes.c_uint32),
        ("dataflags", ctypes.c_uint32),
        ("unused30", ctypes.c_uint32),
        ("unused34", ctypes.c_uint32),
    ]


def image_path(corpus, name):
    part = name.split("-", 1)[0]
    if len(part) > 9 and "A" <= part[9] <= "Z":
        part = part[:9]
    return corpus / "images" / part / f"{name}.bin"


def corpus_samples(corpus):
    tsv = corpus / "corpus.tsv"
    if not tsv.is_file():
        return {}
    picked = {}
    with tsv.open(newline="") as fh:
        for row in csv.DictReader(fh, delimiter="\t"):
            slot = FAMILY.get(row["family"])
            if not slot or row["checksums"] != "ok":
                continue
            if slot in picked and picked[slot][0] == "none":
                continue
            if slot in picked and row["rsa"] != "none":
                continue
            path = image_path(corpus, row["name"])
            picked[slot] = (row["rsa"], path)
    return {slot: path for slot, (rsa, path) in picked.items()}


def load_lib(path):
    lib = ctypes.CDLL(path)
    lib.MMCSGetChecksumPluginInfo.argtypes = [ctypes.POINTER(PluginInfo)]
    lib.MMCSGetChecksumPluginInfo.restype = ctypes.c_uint32
    lib.MMCSGetChecksumInfo.argtypes = [ctypes.c_int, ctypes.POINTER(ChecksumInfo)]
    lib.MMCSGetChecksumInfo.restype = ctypes.c_uint32
    lib.MMCSCalculateChecksum.argtypes = [ctypes.POINTER(CalcInfo)]
    lib.MMCSCalculateChecksum.restype = ctypes.c_uint32
    lib.MMCSGetLastErrorMessage.argtypes = [ctypes.c_char_p, ctypes.c_int]
    lib.MMCSGetLastErrorMessage.restype = ctypes.c_uint32
    lib.MMMH.argtypes = [ctypes.c_uint32, ctypes.c_void_p]
    lib.MMMH.restype = ctypes.c_uint32
    return lib


def last_error(lib):
    buf = ctypes.create_string_buffer(512)
    lib.MMCSGetLastErrorMessage(buf, len(buf))
    return buf.value.decode("ascii", "replace")


def calculate(lib, index, data):
    libc = ctypes.CDLL(None)
    libc.fflush.argtypes = [ctypes.c_void_p]
    raw = ctypes.create_string_buffer(len(data))
    ctypes.memmove(raw, data, len(data))
    info = CalcInfo()
    info.cbSize = ctypes.sizeof(CalcInfo)
    info.index = index
    info.bin = ctypes.addressof(raw)
    info.binsize = len(data)
    read_fd, write_fd = os.pipe()
    saved = os.dup(1)
    os.dup2(write_fd, 1)
    os.close(write_fd)
    try:
        rc = lib.MMCSCalculateChecksum(ctypes.byref(info))
        libc.fflush(None)
    finally:
        os.dup2(saved, 1)
        os.close(saved)
    text = b""
    while True:
        block = os.read(read_fd, 65536)
        if not block:
            break
        text += block
    os.close(read_fd)
    return rc, raw.raw, text


def cli_result(me7sum, src):
    fd, dst = tempfile.mkstemp(prefix="me7sum-plugin-")
    os.close(fd)
    os.unlink(dst)
    proc = subprocess.run([me7sum, str(src), dst], text=True, capture_output=True)
    if os.path.isfile(dst):
        data = Path(dst).read_bytes()
        os.unlink(dst)
    else:
        data = Path(src).read_bytes()
    return proc.returncode, data, proc.stdout


def main():
    err = []
    me7sum = os.environ.get("ME7SUM", "./me7sum")
    libpath = os.environ.get("ME7LIB")
    if not libpath:
        base = Path(me7sum).resolve().parent
        for name in ("libme7sum.dylib", "libme7sum.so", "me7sum.dll"):
            if (base / name).is_file():
                libpath = str(base / name)
                break
    if not libpath or not Path(libpath).is_file():
        sys.exit("ME7LIB is not set and no shared library was found")

    if ctypes.sizeof(PluginInfo) != 0x2C4 or ctypes.sizeof(ChecksumInfo) != 0x24C:
        sys.exit(
            f"struct size PLUGININFO {ctypes.sizeof(PluginInfo):#x} "
            f"CHECKSUMINFO {ctypes.sizeof(ChecksumInfo):#x}"
        )

    lib = load_lib(libpath)
    if lib.MMMH(0, None) != 0:
        err.append("MMMH did not return S_OK")

    plugin = PluginInfo()
    plugin.cbSize = ctypes.sizeof(PluginInfo)
    rc = lib.MMCSGetChecksumPluginInfo(ctypes.byref(plugin))
    if rc != 0 or plugin.count != len(SLOTS) or plugin.version != 1:
        err.append(f"plugin info rc={rc:#x} count={plugin.count} ver={plugin.version}")
    if bytes(plugin.guid) != GUID:
        err.append("plugin guid mismatch")

    ids = []
    for i in range(len(SLOTS)):
        info = ChecksumInfo()
        info.cbSize = ctypes.sizeof(ChecksumInfo)
        rc = lib.MMCSGetChecksumInfo(i, ctypes.byref(info))
        got = info.id.split(b"\0", 1)[0].decode()
        ids.append(got)
        if rc != 0 or got != SLOTS[i]:
            err.append(f"slot {i} rc={rc:#x} id={got!r}")

    rc, _, spoken = calculate(lib, ids.index("ME7VAG"), b"\xff" * 32)
    msg = last_error(lib)
    if spoken:
        err.append("bad size wrote " + spoken.decode("ascii", "replace"))
    if rc != E_FAIL or "odd size" not in msg:
        err.append(f"bad size rc={rc:#x} msg={msg!r}")

    samples = corpus_samples(corpus_dir(ROOT))
    other = next((samples[slot] for slot in SLOTS if slot != "ME7VAG" and slot in samples), None)
    if other is not None and other.is_file():
        rc, _, spoken = calculate(lib, ids.index("ME7VAG"), other.read_bytes())
        msg = last_error(lib)
        if spoken:
            err.append("wrong slot wrote " + spoken.decode("ascii", "replace"))
        if rc != E_FAIL or "checksum slot does not match" not in msg:
            err.append(f"wrong slot rc={rc:#x} msg={msg!r}")

    missing = [slot for slot in SLOTS if slot not in samples]
    if missing:
        if os.environ.get("REQUIRE_CORPUS") == "1":
            err.append("missing corpus image for " + ", ".join(missing))
        else:
            print("skipping " + ", ".join(missing) + " (no corpus image)", file=sys.stderr)

    cases = [(slot, samples[slot]) for slot in SLOTS if slot in samples]
    for slot, path in cases:
        label = shown(path)
        print(label, flush=True)
        if not path.is_file():
            err.append(f"MISSING {label}")
            continue
        code, expect, out = cli_result(me7sum, path)
        rc, got, spoken = calculate(lib, ids.index(slot), path.read_bytes())
        if spoken:
            err.append(f"plugin wrote stdout for {label}: " + spoken.decode("ascii", "replace"))
        if (rc == 0) != (code == 0) or got != expect:
            err.append(f"FAIL {label} me7sum={code} plugin={rc:#x}")
            if code:
                err.extend(line for line in out.splitlines() if "ERROR" in line or "ABORT" in line)

    if err:
        sys.exit("\n".join(err))


if __name__ == "__main__":
    main()
