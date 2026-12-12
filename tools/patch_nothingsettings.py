#!/usr/bin/env python3
"""
patch_nothingsettings.py — Lower NothingSettings.apk RAM Booster free-space thresholds
so 2 GB / 4 GB / 8 GB options remain selectable whenever free /data space exceeds each
expansion size (> 2 GiB / > 4 GiB / > 8 GiB) instead of Nothing's hardcoded 10 / 15 / 20 GiB.

Also supports both DSU (e.g. 20 GB userdata -> ~14 GB free) and full flash builds.

Usage:
  python3 tools/patch_nothingsettings.py <in_NothingSettings.apk> <out_unsigned.apk>
  python3 tools/patch_nothingsettings.py --check <NothingSettings.apk>
"""
import argparse
import hashlib
import os
import struct
import sys
import zipfile
import zlib

TARGET_CLASS = "Lcom/nothing/settings/ram/RamExpandForMemorySizePreferenceController;"
TARGET_METHOD = "refreshUi"

ORIG_THRESHOLDS = (
    0x280000000,  # 10 GiB -> 2 GB gate
    0x3C0000000,  # 15 GiB -> 4 GB gate
    0x500000000,  # 20 GiB -> 8 GB gate
)
NEW_THRESHOLDS = (
    0x080000000,  # 2 GiB
    0x100000000,  # 4 GiB
    0x200000000,  # 8 GiB
)


def fix_dex_checksum(dex: bytearray) -> None:
    dex[12:32] = hashlib.sha1(dex[32:]).digest()
    struct.pack_into("<I", dex, 8, zlib.adler32(dex[12:]) & 0xFFFFFFFF)


def read_uleb128(buf: bytes, off: int):
    res = 0
    shift = 0
    while True:
        b = buf[off]
        off += 1
        res |= (b & 0x7F) << shift
        if (b & 0x80) == 0:
            return res, off
        shift += 7


def _dex_str_idx(d: bytes, s: str):
    str_sz, str_off = struct.unpack_from("<II", d, 0x38)
    target = s.encode("utf-8") + b"\x00"
    n = len(target)
    for i in range(str_sz):
        off = struct.unpack_from("<I", d, str_off + i * 4)[0]
        _, p = read_uleb128(d, off)
        if d[p : p + n] == target:
            return i
    return None


def find_refresh_ui(dex: bytes):
    target_sidx = _dex_str_idx(dex, TARGET_CLASS)
    target_nidx = _dex_str_idx(dex, TARGET_METHOD)
    if target_sidx is None or target_nidx is None:
        return None
    type_sz, type_off = struct.unpack_from("<II", dex, 0x40)
    target_cidx = None
    for i in range(type_sz):
        if struct.unpack_from("<I", dex, type_off + i * 4)[0] == target_sidx:
            target_cidx = i
            break
    if target_cidx is None:
        return None
    _, mth_off = struct.unpack_from("<II", dex, 0x58)
    cls_sz, cls_off = struct.unpack_from("<II", dex, 0x60)

    for i in range(cls_sz):
        cidx, _, _, _, _, _, cdata, _ = struct.unpack_from("<IIIIIIII", dex, cls_off + i * 32)
        if cidx != target_cidx or not cdata:
            continue
        p = cdata
        sf, p = read_uleb128(dex, p)
        inf, p = read_uleb128(dex, p)
        dm, p = read_uleb128(dex, p)
        vm, p = read_uleb128(dex, p)
        for _ in range(sf + inf):
            _, p = read_uleb128(dex, p)
            _, p = read_uleb128(dex, p)
        for cnt in (dm, vm):
            mid = 0
            for _ in range(cnt):
                diff, p = read_uleb128(dex, p)
                mid += diff
                _, p = read_uleb128(dex, p)
                coff, p = read_uleb128(dex, p)
                if not coff:
                    continue
                _, _, nidx = struct.unpack_from("<HHI", dex, mth_off + mid * 8)
                if nidx == target_nidx:
                    regs, ins, outs, tries, _, sz = struct.unpack_from("<HHHHII", dex, coff)
                    return coff, sz
    return None


def _locate_threshold_offsets(dex: bytes, coff: int, sz: int, values: tuple):
    code_start = coff + 16
    code_end = code_start + sz * 2
    offsets = []
    pos = code_start
    for target in values:
        needle = struct.pack("<Q", target)
        found = -1
        scan = pos
        while scan <= code_end - 8:
            hit = dex.find(needle, scan, code_end)
            if hit < 0:
                break
            # const-wide opcode 0x18 lies 2 bytes before the 8-byte literal (halfword-aligned)
            if (hit - code_start) % 2 == 0 and hit >= code_start + 2 and (dex[hit - 2] == 0x18):
                found = hit
                pos = hit + 8
                break
            scan = hit + 2
        if found < 0:
            return None
        offsets.append(found)
    return offsets


def check_apk_patched(apk_path: str) -> bool:
    with zipfile.ZipFile(apk_path, "r") as zin:
        for name in zin.namelist():
            if name.startswith("classes") and name.endswith(".dex"):
                blob = zin.read(name)
                if b"RamExpandForMemorySizePreferenceController;" not in blob:
                    continue
                found = find_refresh_ui(blob)
                if found:
                    coff, sz = found
                    return _locate_threshold_offsets(blob, coff, sz, NEW_THRESHOLDS) is not None
    return False


def patch_apk(src_apk: str, out_apk: str) -> None:
    target_dex_name = None
    target_dex = None

    with zipfile.ZipFile(src_apk, "r") as zin:
        for name in zin.namelist():
            if name.startswith("classes") and name.endswith(".dex"):
                blob = zin.read(name)
                if b"RamExpandForMemorySizePreferenceController;" in blob:
                    found = find_refresh_ui(blob)
                    if found:
                        target_dex_name = name
                        target_dex = bytearray(blob)
                        coff, sz = found
                        break
        if target_dex is None:
            raise RuntimeError(f"Could not locate {TARGET_CLASS}->{TARGET_METHOD} in {src_apk}")

        offs = _locate_threshold_offsets(bytes(target_dex), coff, sz, ORIG_THRESHOLDS)
        if offs is None:
            if _locate_threshold_offsets(bytes(target_dex), coff, sz, NEW_THRESHOLDS) is not None:
                raise RuntimeError(f"{src_apk} ({target_dex_name}) is already patched")
            raise RuntimeError(f"Expected 10/15/20 GiB thresholds not found in {target_dex_name} refreshUi")

        for off, old_v, new_v in zip(offs, ORIG_THRESHOLDS, NEW_THRESHOLDS):
            cur = struct.unpack_from("<Q", target_dex, off)[0]
            assert cur == old_v
            struct.pack_into("<Q", target_dex, off, new_v)
            print(
                f"  Patched {target_dex_name} @ 0x{off:x}: "
                f"{old_v // (1024**3)} GiB -> {new_v // (1024**3)} GiB"
            )

        fix_dex_checksum(target_dex)

        with zipfile.ZipFile(out_apk, "w") as zout:
            for item in zin.infolist():
                fn = item.filename
                if fn.startswith("META-INF/"):
                    up = fn.upper()
                    if fn == "META-INF/MANIFEST.MF" or up.endswith((".SF", ".RSA", ".DSA", ".EC", ".SIG")):
                        continue
                data = bytes(target_dex) if fn == target_dex_name else zin.read(fn)
                zi = zipfile.ZipInfo(fn, date_time=item.date_time)
                zi.compress_type = item.compress_type
                zi.external_attr = item.external_attr
                zout.writestr(zi, data)

    print(f"Patched -> {out_apk} ({os.path.getsize(out_apk)} bytes)")


def main() -> int:
    ap = argparse.ArgumentParser(description="Patch NothingSettings.apk RAM Booster free-space gates (2/4/8 GiB)")
    ap.add_argument("--check", action="store_true", help="Exit 0 if APK already has 2/4/8 GiB thresholds")
    ap.add_argument("in_apk")
    ap.add_argument("out_apk", nargs="?")
    args = ap.parse_args()

    if args.check:
        return 0 if check_apk_patched(args.in_apk) else 1
    if not args.out_apk:
        ap.error("out_apk is required unless --check is set")
    patch_apk(args.in_apk, args.out_apk)
    return 0


if __name__ == "__main__":
    sys.exit(main())
