#!/usr/bin/env python3
"""
patch_nothingsystemui.py — Fix Nothing OS 5.0 AOD-OFF single-tap FOD icon display:
  1. DozeTriggersEx.handleSingleTapEvent() (classes16.dex):
     - Always take the showFingerprintIcon("tap to show") + requestState(DOZE_AOD) +
       delayDismissAod() branch when !shouldShowAODView() (even if mCurState stayed
       in DOZE_AOD after dismissFp).
     - Never fire WAKE_REASON_TAP on single tap when !shouldShowAODView(), so single tap
       only shows the FOD icon/doze pulse and double-tap wakes the full lockscreen.
  2. DozeMachine$State.screenState() (classes12.dex):
     - Allow DOZE_AOD to use Display.STATE_DOZE when screenOffUdfpsEnabled() would
       otherwise return STATE_OFF while AOD is turned off.

Usage:
  python3 tools/patch_nothingsystemui.py <in_NothingSystemUI.apk> <out_unsigned.apk>
  python3 tools/patch_nothingsystemui.py --check <NothingSystemUI.apk>
"""
import argparse
import hashlib
import os
import struct
import sys
import zipfile
import zlib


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


def find_method_code(dex: bytes, cls_desc: str, mname: str):
    str_off = struct.unpack_from("<I", dex, 0x3C)[0]
    type_off = struct.unpack_from("<I", dex, 0x44)[0]
    mth_off = struct.unpack_from("<I", dex, 0x5C)[0]
    cls_sz, cls_off = struct.unpack_from("<II", dex, 0x60)

    def gs(i: int) -> str:
        off = struct.unpack_from("<I", dex, str_off + i * 4)[0]
        _, p = read_uleb128(dex, off)
        return dex[p : dex.find(b"\x00", p)].decode("utf-8", "replace")

    def gt(i: int) -> str:
        return gs(struct.unpack_from("<I", dex, type_off + i * 4)[0])

    for i in range(cls_sz):
        cidx, _, _, _, _, _, cdata, _ = struct.unpack_from("<IIIIIIII", dex, cls_off + i * 32)
        if not cdata or gt(cidx) != cls_desc:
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
                if gs(nidx) == mname:
                    sz = struct.unpack_from("<I", dex, coff + 12)[0]
                    return coff, sz
    return None


def is_patched(apk_path: str) -> bool:
    with zipfile.ZipFile(apk_path, "r") as zin:
        d16 = None
        d12 = None
        for n in zin.namelist():
            if not (n.startswith("classes") and n.endswith(".dex")):
                continue
            b = zin.read(n)
            if b"Lcom/nothing/systemui/doze/DozeTriggersEx;" in b:
                r = find_method_code(b, "Lcom/nothing/systemui/doze/DozeTriggersEx;", "handleSingleTapEvent")
                if r:
                    d16 = (b, *r)
            if b"Lcom/android/systemui/doze/DozeMachine$State;" in b:
                r = find_method_code(b, "Lcom/android/systemui/doze/DozeMachine$State;", "screenState")
                if r:
                    d12 = (b, *r)
        if not d16 or not d12:
            return False
        b16, c16, s16 = d16
        b12, c12, s12 = d12
        w16 = struct.unpack_from(f"<{s16}H", b16, c16 + 16)
        w12 = struct.unpack_from(f"<{s12}H", b12, c12 + 16)
        r_fp = find_method_code(b16, "Lcom/nothing/systemui/doze/DozeTriggersEx;", "delayDismissFingerprint")
        r_tm = find_method_code(b16, "Lcom/nothing/systemui/doze/ScreenOffFpDismissTiming;", "screenOffDismissFpDuration")
        if not r_fp or not r_tm:
            return False
        w_fp = struct.unpack_from(f"<{r_fp[1]}H", b16, r_fp[0] + 16)
        w_tm = struct.unpack_from(f"<{r_tm[1]}H", b16, r_tm[0] + 16)
        return (
            (w16[0x0C], w16[0x0D]) == (0x1B28, 0x0000)
            and (w16[0x29], w16[0x2A]) == (0x0000, 0x0000)
            and (w16[0x6C], w16[0x6D]) == (0x0D28, 0x0000)
            and (w12[0x55], w12[0x56]) == (0x0328, 0x0000)
            and (w_fp[0x51], w_fp[0x52]) == (0x0316, 0x2710)
            and (w_tm[0x02], w_tm[0x03]) == (0x0013, 0x2710)
            and (w_tm[0x05], w_tm[0x06]) == (0x0013, 0x2710)
        )


def patch_apk(in_apk: str, out_apk: str, preserve_sig: bool = False) -> None:
    patched_blobs = {}
    with zipfile.ZipFile(in_apk, "r") as zin:
        for n in zin.namelist():
            if not (n.startswith("classes") and n.endswith(".dex")):
                continue
            b = bytearray(zin.read(n))
            changed = False
            if b"Lcom/nothing/systemui/doze/DozeTriggersEx;" in b:
                r = find_method_code(bytes(b), "Lcom/nothing/systemui/doze/DozeTriggersEx;", "handleSingleTapEvent")
                if r:
                    coff, sz = r
                    w = list(struct.unpack_from(f"<{sz}H", b, coff + 16))
                    assert (w[0x0C], w[0x0D]) == (0x0039, 0x001B), f"Unexpected 0x0c: {w[0x0c]:04x} {w[0x0d]:04x}"
                    assert (w[0x29], w[0x2A]) == (0x0333, 0x0029), f"Unexpected 0x29: {w[0x29]:04x} {w[0x2a]:04x}"
                    assert (w[0x6C], w[0x6D]) == (0x0338, 0x000D), f"Unexpected 0x6c: {w[0x6c]:04x} {w[0x6d]:04x}"
                    # 0x0c: if-nez v0 -> 0x27 becomes goto 0x27 so AOD-OFF black-screen single tap
                    # ALWAYS draws the FOD icon ("tap to show") instead of waking full lockscreen.
                    struct.pack_into("<HH", b, coff + 16 + 0x0C * 2, 0x1B28, 0x0000)
                    struct.pack_into("<HH", b, coff + 16 + 0x29 * 2, 0x0000, 0x0000)
                    struct.pack_into("<HH", b, coff + 16 + 0x6C * 2, 0x0D28, 0x0000)
                    changed = True
                    print(f"  Patched {n} DozeTriggersEx->handleSingleTapEvent @ 0x0c, 0x29 & 0x6c")
                # Extend FOD/AOD single-tap dismiss timers from 4.5-4.8s -> 10000ms (10s)
                r_fp = find_method_code(bytes(b), "Lcom/nothing/systemui/doze/DozeTriggersEx;", "delayDismissFingerprint")
                if r_fp:
                    coff, sz = r_fp
                    w = list(struct.unpack_from(f"<{sz}H", b, coff + 16))
                    assert (w[0x51], w[0x52]) == (0x0316, 0x12C0), f"Unexpected delayDismissFingerprint 0x51: {w[0x51]:04x} {w[0x52]:04x}"
                    struct.pack_into("<HH", b, coff + 16 + 0x51 * 2, 0x0316, 0x2710)
                    changed = True
                    print(f"  Patched {n} DozeTriggersEx->delayDismissFingerprint 4800ms -> 10000ms")
                r_tm = find_method_code(bytes(b), "Lcom/nothing/systemui/doze/ScreenOffFpDismissTiming;", "screenOffDismissFpDuration")
                if r_tm:
                    coff, sz = r_tm
                    w = list(struct.unpack_from(f"<{sz}H", b, coff + 16))
                    assert (w[0x02], w[0x03]) == (0x0013, 0x11F8), f"Unexpected screenOffDismissFpDuration 0x02: {w[0x02]:04x} {w[0x03]:04x}"
                    assert (w[0x05], w[0x06]) == (0x0013, 0x1194), f"Unexpected screenOffDismissFpDuration 0x05: {w[0x05]:04x} {w[0x06]:04x}"
                    struct.pack_into("<HH", b, coff + 16 + 0x02 * 2, 0x0013, 0x2710)
                    struct.pack_into("<HH", b, coff + 16 + 0x05 * 2, 0x0013, 0x2710)
                    changed = True
                    print(f"  Patched {n} ScreenOffFpDismissTiming->screenOffDismissFpDuration 4500/4600ms -> 10000ms")
            if b"Lcom/android/systemui/doze/DozeMachine$State;" in b:
                r = find_method_code(bytes(b), "Lcom/android/systemui/doze/DozeMachine$State;", "screenState")
                if r:
                    coff, sz = r
                    w = list(struct.unpack_from(f"<{sz}H", b, coff + 16))
                    assert (w[0x55], w[0x56]) == (0x0538, 0x0003), f"Unexpected 0x55: {w[0x55]:04x} {w[0x56]:04x}"
                    struct.pack_into("<HH", b, coff + 16 + 0x55 * 2, 0x0328, 0x0000)
                    changed = True
                    print(f"  Patched {n} DozeMachine$State->screenState @ 0x55")
            if changed:
                fix_dex_checksum(b)
                patched_blobs[n] = bytes(b)

        assert len(patched_blobs) == 2, f"Expected 2 patched dex files, got {list(patched_blobs.keys())}"
        with zipfile.ZipFile(out_apk, "w") as zout:
            for item in zin.infolist():
                fn = item.filename
                if not preserve_sig and fn.startswith("META-INF/"):
                    up = fn.upper()
                    if fn == "META-INF/MANIFEST.MF" or up.endswith((".SF", ".RSA", ".DSA", ".EC", ".SIG")):
                        continue
                data = patched_blobs.get(fn, zin.read(fn))
                zi = zipfile.ZipInfo(fn, date_time=item.date_time)
                zi.compress_type = item.compress_type
                zi.external_attr = item.external_attr
                zout.writestr(zi, data)
    print(f"Patched -> {out_apk} ({os.path.getsize(out_apk)} bytes, preserve_sig={preserve_sig})")


def main() -> int:
    ap = argparse.ArgumentParser(description="Patch NothingSystemUI.apk for AOD-off single-tap FOD icon display")
    ap.add_argument("--check", action="store_true", help="Exit 0 if APK is already patched")
    ap.add_argument("--preserve-sig", action="store_true", help="Keep META-INF signature files instead of stripping them (pair with zipalign_py.py --preserve-sig-from)")
    ap.add_argument("in_apk")
    ap.add_argument("out_apk", nargs="?")
    args = ap.parse_args()
    if args.check:
        return 0 if is_patched(args.in_apk) else 1
    if not args.out_apk:
        ap.error("out_apk is required unless --check is set")
    patch_apk(args.in_apk, args.out_apk, preserve_sig=args.preserve_sig)
    return 0


if __name__ == "__main__":
    sys.exit(main())
