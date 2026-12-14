#!/usr/bin/env python3
"""
patch_awb_core.py — Fix MediaTek lib3a.awb.core.so NULL-pointer SIGSEGV on duchamp
when Front Screen-Light / Torch (flashValue 104/105) dynamically switches db_AppID
from 12 -> 23 mid-stream.

Root cause:
  awb_initialize_done (0x233ec) only calls the allocator 0x34ed8 (which allocates
  the 26 KB struct at *(this + 0x23f50)) if *(this + 0x1ec0c) == 1 o
  *(this + 0x1ec20) == 1 at camera-open time. When front camera opens in normal
  mode (db_AppID=12), both flags are 0 so *(this + 0x23f50) stays NULL. Turning on
  Selfie Torch switches db_AppID -> 23 mid-stream, flipping those flags to 1 without
  re-running awb_initialize_done; AWBThread immediately dereferences *(this + 0x23f50)
  at 0x3dda0 / 0x35c20 / 0x44208 -> SIGSEGV in camerahalserver.

Fix:
  At 0x233fc: change `b.eq 0x23414` (c0000054) -> `b 0x23414` (06000014) so
  awb_initialize_done unconditionally runs the idempotent allocator 0x34ed8 + 0x35354
  (and awb_deinit at 0x21714 already frees *(this + 0x23f50) unconditionally).

Author: @yooitachiijod
"""
import sys

OFF = 0x233FC
ORIG = bytes.fromhex("c0000054")  # b.eq 0x23414
PATCH = bytes.fromhex("06000014")  # b    0x23414


def main() -> int:
    args = sys.argv[1:]
    check_only = False
    if args and args[0] == "--check":
        check_only = True
        args = args[1:]
    if len(args) not in (1, 2):
        print(f"Usage: {sys.argv[0]} [--check] <in_lib3a.awb.core.so> [out.so]")
        return 2

    src = args[0]
    dst = args[1] if len(args) == 2 else src
    data = bytearray(open(src, "rb").read())
    if len(data) < OFF + 4:
        print(f"ERROR: file too small ({len(data)} bytes): {src}")
        return 1

    cur = bytes(data[OFF : OFF + 4])
    if check_only:
        return 0 if cur == PATCH else 1

    if cur == PATCH:
        if dst != src:
            open(dst, "wb").write(data)
        print(f"Already patched: {dst}")
        return 0

    if cur != ORIG:
        print(f"ERROR: unexpected bytes at 0x{OFF:x}: {cur.hex()} (expected {ORIG.hex()})")
        return 1

    data[OFF : OFF + 4] = PATCH
    open(dst, "wb").write(data)
    print(f"Patched lib3a.awb.core.so @ 0x{OFF:x} (c0000054 -> 06000014) -> {dst}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
