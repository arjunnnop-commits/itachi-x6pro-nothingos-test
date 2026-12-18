#!/usr/bin/env python3
"""
zipalign_py.py — Pure-Python zipalign fallback (-p 4, 16KB page align for .so)
for environments like Termux when Android build-tools zipalign is absent.

Usage:
  python3 tools/zipalign_py.py <in.apk> <out_aligned.apk> [page_align=16384] [--preserve-sig-from <orig.apk>]
"""
import argparse
import os
import struct
import sys
import zipfile


def extract_apk_sig_block(apk_path: str) -> bytes:
    """Extract raw APK Signing Block (v2/v3) from immediately before Central Directory, if present."""
    with open(apk_path, "rb") as f:
        f.seek(0, os.SEEK_END)
        fsize = f.tell()
        tail_off = max(0, fsize - 65557)
        f.seek(tail_off)
        tail = f.read()
        eocd_idx = tail.rfind(b"PK\x05\x06")
        if eocd_idx < 0:
            return b""
        cd_off = struct.unpack_from("<I", tail, eocd_idx + 16)[0]
        if cd_off < 32:
            return b""
        f.seek(cd_off - 24)
        blk_sz_tail, magic = struct.unpack("<Q16s", f.read(24))
        if magic != b"APK Sig Block 42" or blk_sz_tail < 24 or blk_sz_tail + 8 > cd_off:
            return b""
        blk_start = cd_off - 8 - blk_sz_tail
        f.seek(blk_start)
        blk_sz_head = struct.unpack("<Q", f.read(8))[0]
        if blk_sz_head != blk_sz_tail:
            return b""
        f.seek(blk_start)
        return f.read(8 + blk_sz_tail)


def align_apk(src_apk: str, out_apk: str, page_align: int = 16384, preserve_sig_from: str = "") -> None:
    sig_block = extract_apk_sig_block(preserve_sig_from) if preserve_sig_from else b""
    cd_records = []
    with zipfile.ZipFile(src_apk, "r") as zin, open(src_apk, "rb") as fsrc, open(out_apk, "wb") as fout:
        for info in zin.infolist():
            fsrc.seek(info.header_offset)
            lfh = fsrc.read(30)
            if lfh[:4] != b"PK\x03\x04":
                raise ValueError(f"Bad local file header for {info.filename}")
            (
                _sig, ver_need, flag, comp_method, mod_time, mod_date,
                crc, comp_size, uncomp_size, fname_len, extra_len
            ) = struct.unpack("<IHHHHHIIIHH", lfh)

            fname_bytes = fsrc.read(fname_len)
            fsrc.seek(extra_len, os.SEEK_CUR)
            payload = fsrc.read(comp_size)

            # Strip data-descriptor bit since we write exact sizes in LFH
            flag_clean = flag & ~0x0008
            cur_offset = fout.tell()

            pad_len = 0
            if comp_method == 0:  # STORED
                target_align = page_align if info.filename.endswith(".so") else 4
                data_pos = cur_offset + 30 + fname_len
                rem = data_pos % target_align
                if rem != 0:
                    pad_len = target_align - rem
                    # Keep extra_len small and valid; if pad < 4 use raw NULs, else 0xD935 zipalign tag
                    if pad_len >= 4 and (pad_len - 4) <= 65531:
                        extra_bytes = struct.pack("<HH", 0xD935, pad_len - 4) + (b"\x00" * (pad_len - 4))
                    else:
                        extra_bytes = b"\x00" * pad_len
                else:
                    extra_bytes = b""
            else:
                extra_bytes = b""

            new_lfh = struct.pack(
                "<IHHHHHIIIHH",
                0x04034B50, ver_need, flag_clean, comp_method, mod_time, mod_date,
                crc, comp_size, uncomp_size, fname_len, len(extra_bytes)
            )
            fout.write(new_lfh)
            fout.write(fname_bytes)
            fout.write(extra_bytes)
            fout.write(payload)

            cd_rec = struct.pack(
                "<IHHHHHHIIIHHHHHII",
                0x02014B50,
                info.create_version,
                ver_need,
                flag_clean,
                comp_method,
                mod_time,
                mod_date,
                crc,
                comp_size,
                uncomp_size,
                fname_len,
                0,  # CD extra len
                0,  # comment len
                0,  # disk number start
                info.internal_attr,
                info.external_attr,
                cur_offset,
            ) + fname_bytes
            cd_records.append(cd_rec)

        if sig_block:
            # Pad to 4KB boundary before APK Signing Block 42 so CD stays 4KB-aligned
            cur = fout.tell()
            rem = cur % 4096
            if rem != 0:
                fout.write(b"\x00" * (4096 - rem))
            fout.write(sig_block)

        cd_offset = fout.tell()
        cd_blob = b"".join(cd_records)
        fout.write(cd_blob)
        eocd = struct.pack(
            "<IHHHHIIH",
            0x06054B50,
            0, 0,
            len(cd_records),
            len(cd_records),
            len(cd_blob),
            cd_offset,
            0,
        )
        fout.write(eocd)


def main() -> int:
    ap = argparse.ArgumentParser(description="Pure-Python zipalign with optional APK Sig Block preservation")
    ap.add_argument("in_apk")
    ap.add_argument("out_apk")
    ap.add_argument("page_align", nargs="?", type=int, default=16384)
    ap.add_argument("--preserve-sig-from", default="", help="Copy APK Signing Block 42 from this APK without re-signing")
    args = ap.parse_args()
    align_apk(args.in_apk, args.out_apk, args.page_align, preserve_sig_from=args.preserve_sig_from)
    sig_note = f", preserved_sig=yes" if args.preserve_sig_from else ""
    print(f"Aligned -> {args.out_apk} (page_align={args.page_align}{sig_note})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
