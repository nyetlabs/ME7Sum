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

from corpus import corpus_dir, image_path, shown

E_FAIL = 0x80004005
E_INVALIDARG = 0x80070057
E_BADSIZE = 0x80070666
E_BADINDEX = 0x80070585
ROOT = Path(__file__).resolve().parent.parent
GUID = bytes([
    0x07, 0x1E, 0xC9, 0xA3, 0x46, 0x5B, 0x18, 0x4D,
    0x9F, 0x2A, 0x6E, 0x8D, 0x4C, 0x0B, 0x71, 0xF5,
])
SLOTS = (
    "ME7.1 / ME7.5",
    "ME7.2",
    "ME7.4",
    "ME7.8",
    "M3.8 / M5.9",
)
FAMILY = {
    "ME7.1": "ME7.1 / ME7.5",
    "ME7.1.1": "ME7.1 / ME7.5",
    "ME7.5": "ME7.1 / ME7.5",
    "ME71": "ME7.1 / ME7.5",
    "ME7.2": "ME7.2",
    "ME7.4": "ME7.4",
    "ME7.8": "ME7.8",
    "M3.82": "M3.8 / M5.9",
    "M5.92": "M3.8 / M5.9",
}
EXPECTED_VARIOUS = 0xFFFFFFFF


class PluginInfo(ctypes.Structure):
    _fields_ = [
        ("cbStructSize", ctypes.c_uint32),
        ("dwContractVersion", ctypes.c_uint32),
        ("ID", ctypes.c_uint8 * 16),
        ("dwChecksumCount", ctypes.c_uint32),
        ("strName", ctypes.c_char * 50),
        ("strDesc", ctypes.c_char * 512),
        ("strAuthor", ctypes.c_char * 100),
        ("strVersion", ctypes.c_char * 15),
    ]


class ChecksumInfo(ctypes.Structure):
    _fields_ = [
        ("cbStructSize", ctypes.c_uint32),
        ("strName", ctypes.c_char * 50),
        ("strDesc", ctypes.c_char * 512),
        ("strVersion", ctypes.c_char * 15),
        ("cbExpectedDataSize", ctypes.c_uint32),
    ]


class CalcInfo(ctypes.Structure):
    _fields_ = [
        ("cbStructSize", ctypes.c_uint32),
        ("dwChecksumIndex", ctypes.c_uint32),
        ("pBaseData", ctypes.c_void_p),
        ("cbBaseData", ctypes.c_uint32),
        ("dwRegionStartAddress", ctypes.c_uint32),
        ("dwRegionEndAddress", ctypes.c_uint32),
        ("dwChecksumFlags", ctypes.c_uint32),
        ("dwStoreAddress", ctypes.c_uint32),
        ("dwStoreSizeBits", ctypes.c_uint32),
        ("dwStoreTypeFlags", ctypes.c_uint32),
        ("dwElementSizeBits", ctypes.c_uint32),
        ("dwElementTypeFlags", ctypes.c_uint32),
        ("pUserData", ctypes.c_void_p),
        ("cbUserdata", ctypes.c_uint32),
    ]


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
    lib.MMCSGetChecksumInfo.argtypes = [ctypes.c_uint32, ctypes.POINTER(ChecksumInfo)]
    lib.MMCSGetChecksumInfo.restype = ctypes.c_uint32
    lib.MMCSCalculateChecksum.argtypes = [ctypes.POINTER(CalcInfo)]
    lib.MMCSCalculateChecksum.restype = ctypes.c_uint32
    lib.MMCSGetLastErrorMessage.argtypes = [ctypes.c_char_p, ctypes.c_uint32]
    lib.MMCSGetLastErrorMessage.restype = ctypes.c_uint32
    return lib


def load_libc():
    if sys.platform == "cygwin":
        return ctypes.CDLL("cygwin1.dll")
    if sys.platform == "win32":
        return ctypes.CDLL("msvcrt")
    return ctypes.CDLL(None)


def last_error(lib):
    buf = ctypes.create_string_buffer(512)
    rc = lib.MMCSGetLastErrorMessage(buf, len(buf))
    if rc != 0:
        return f"GetLastErrorMessage rc={rc:#x}"
    return buf.value.decode("ascii", "replace")


def calculate(lib, index, data):
    libc = load_libc()
    libc.fflush.argtypes = [ctypes.c_void_p]
    raw = ctypes.create_string_buffer(len(data) if data else 1)
    if data:
        ctypes.memmove(raw, data, len(data))
    info = CalcInfo()
    info.cbStructSize = ctypes.sizeof(CalcInfo)
    info.dwChecksumIndex = index
    info.pBaseData = ctypes.addressof(raw) if data else None
    info.cbBaseData = len(data)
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
    return rc, raw.raw[:len(data)] if data else b"", text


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

    calc_size = 0x38 if ctypes.sizeof(ctypes.c_void_p) == 4 else 72
    if (ctypes.sizeof(PluginInfo) != 0x2C4
            or ctypes.sizeof(ChecksumInfo) != 0x24C
            or ctypes.sizeof(CalcInfo) != calc_size):
        sys.exit(
            f"struct size PLUGININFO {ctypes.sizeof(PluginInfo):#x} "
            f"CHECKSUMINFO {ctypes.sizeof(ChecksumInfo):#x} "
            f"CALCINFO {ctypes.sizeof(CalcInfo):#x}"
        )
    if ChecksumInfo.cbExpectedDataSize.offset != 584:
        sys.exit(
            f"cbExpectedDataSize offset {ChecksumInfo.cbExpectedDataSize.offset}"
        )

    lib = load_lib(libpath)
    if lib.MMCSGetLastErrorMessage(None, 16) != E_INVALIDARG:
        err.append("GetLastErrorMessage accepted a null buffer")

    plugin = PluginInfo()
    plugin.cbStructSize = ctypes.sizeof(PluginInfo)
    rc = lib.MMCSGetChecksumPluginInfo(ctypes.byref(plugin))
    version = plugin.strVersion.split(b"\0", 1)[0]
    if (rc != 0 or plugin.dwChecksumCount != len(SLOTS)
            or plugin.dwContractVersion != 1):
        err.append(
            f"plugin info rc={rc:#x} count={plugin.dwChecksumCount} "
            f"ver={plugin.dwContractVersion}"
        )
    if bytes(plugin.ID) != GUID:
        err.append("plugin guid mismatch")
    if not version or len(version) >= 15:
        err.append(f"plugin strVersion is not a bounded C string: {version!r}")

    rc = lib.MMCSGetChecksumPluginInfo(None)
    msg = last_error(lib)
    if rc != E_INVALIDARG or "null" not in msg:
        err.append(f"null plugin info rc={rc:#x} msg={msg!r}")

    names = []
    for i in range(len(SLOTS)):
        info = ChecksumInfo()
        info.cbStructSize = ctypes.sizeof(ChecksumInfo)
        rc = lib.MMCSGetChecksumInfo(i, ctypes.byref(info))
        got = info.strName.split(b"\0", 1)[0].decode()
        ver = info.strVersion.split(b"\0", 1)[0]
        names.append(got)
        if rc != 0 or got != SLOTS[i]:
            err.append(f"slot {i} rc={rc:#x} name={got!r}")
        if ver != version:
            err.append(f"slot {i} strVersion={ver!r}")
        if info.cbExpectedDataSize != EXPECTED_VARIOUS:
            err.append(
                f"slot {i} cbExpectedDataSize={info.cbExpectedDataSize:#x}"
            )

    bad = ChecksumInfo()
    bad.cbStructSize = ctypes.sizeof(ChecksumInfo)
    rc = lib.MMCSGetChecksumInfo(len(SLOTS), ctypes.byref(bad))
    msg = last_error(lib)
    if rc != E_BADINDEX or "index" not in msg:
        err.append(f"bad index rc={rc:#x} msg={msg!r}")

    rc, _, spoken = calculate(lib, names.index("ME7.1 / ME7.5"), b"\xff" * 32)
    msg = last_error(lib)
    if spoken:
        err.append("bad size wrote " + spoken.decode("ascii", "replace"))
    if rc != E_FAIL or "odd size" not in msg:
        err.append(f"bad size rc={rc:#x} msg={msg!r}")
    if msg.endswith("\n") or msg.endswith("\r"):
        err.append(f"last error still has a trailing newline: {msg!r}")

    rc, _, spoken = calculate(lib, names.index("ME7.1 / ME7.5"), b"")
    msg = last_error(lib)
    if spoken:
        err.append("empty buffer wrote " + spoken.decode("ascii", "replace"))
    if rc != E_INVALIDARG or "empty" not in msg:
        err.append(f"empty buffer rc={rc:#x} msg={msg!r}")

    samples = corpus_samples(corpus_dir(ROOT))
    vag = "ME7.1 / ME7.5"
    other = next((samples[slot] for slot in SLOTS if slot != vag and slot in samples), None)
    if other is not None and other.is_file():
        rc, _, spoken = calculate(lib, names.index(vag), other.read_bytes())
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
        rc, got, spoken = calculate(lib, names.index(slot), path.read_bytes())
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
