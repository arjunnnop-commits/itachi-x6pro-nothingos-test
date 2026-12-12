#!/usr/bin/env python3
"""
zipalign_py.py — Pure-Python zipalign fallback (-p 4, 16KB page align for .so)
for environments like Termux when Android build-tools zipalign is absent.

Usage:
  python3 tools/zipalign_py.py <in.apk> <out_aligned.apk> [page_align=4096]
"""
import os
import struct
import sys
import zipfile


def align_apk(src_apk: str, out_apk: str, page_align: int = 16384) -> None:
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
    if len(sys.argv) < 3 or len(sys.argv) > 4:
        print(f"Usage: {sys.argv[0]} <in.apk> <out_aligned.apk> [page_align]")
        return 1
    page_align = int(sys.argv[3]) if len(sys.argv) == 4 else 16384
    align_apk(sys.argv[1], sys.argv[2], page_align)
    print(f"Aligned -> {sys.argv[2]} (page_align={page_align})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
