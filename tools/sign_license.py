#!/usr/bin/env python3
"""
sign_license.py — Pure-Python host/Termux signer for itachi.lic v2 Ed25519 manifest.
Produces the exact same 360-byte ITL2 manifest as tools/sign_license.cpp (zero C++ deps).

Usage:
  python3 tools/sign_license.py <signing_key.bin> <out_itachi.lic> [MiuiCamera.apk]
  (or pass explicit target paths with --hal ... --cam-apk ...)
"""
import argparse
import hashlib
import os
import struct
import sys

# Must match src/itachi-hal/src/AuthorGate.h
AUTHOR_TAG = b"@yooitachiijod"
PUBLIC_KEY = bytes([
    0xb3, 0xd2, 0x2b, 0x81, 0x13, 0x82, 0x75, 0x46,
    0xad, 0xa0, 0xab, 0x1f, 0x0a, 0x17, 0x85, 0x9d,
    0x74, 0xe0, 0xc4, 0xb9, 0xa5, 0xde, 0x40, 0x5e,
    0x65, 0xe4, 0x64, 0x04, 0xcc, 0x96, 0xac, 0x3a,
])

# RFC 8032 / TweetNaCl Ed25519 field & curve constants
_Q = 2**255 - 19
_L = 2**252 + 27742317777372353535851937790883648493
_D = (-121665 * pow(121666, _Q - 2, _Q)) % _Q
_I = pow(2, (_Q - 1) // 4, _Q)


def _inv(x: int) -> int:
    return pow(x, _Q - 2, _Q)


def _xrecover(y: int) -> int:
    xx = (y * y - 1) * _inv(_D * y * y + 1) % _Q
    x = pow(xx, (_Q + 3) // 8, _Q)
    if (x * x - xx) % _Q != 0:
        x = (x * _I) % _Q
    if x % 2 != 0:
        x = _Q - x
    return x


_BY = (4 * _inv(5)) % _Q
_BX = _xrecover(_BY)
_B = (_BX % _Q, _BY % _Q, 1, (_BX * _BY) % _Q)


def _ed_add(p, q):
    x1, y1, z1, t1 = p
    x2, y2, z2, t2 = q
    a = ((y1 - x1) * (y2 - x2)) % _Q
    b = ((y1 + x1) * (y2 + x2)) % _Q
    c = (2 * _D * t1 * t2) % _Q
    d = (2 * z1 * z2) % _Q
    e = (b - a) % _Q
    f = (d - c) % _Q
    g = (d + c) % _Q
    h = (b + a) % _Q
    return ((e * f) % _Q, (g * h) % _Q, (f * g) % _Q, (e * h) % _Q)


def _scalarmult(pt, e: int):
    res = (0, 1, 1, 0)
    cur = pt
    while e > 0:
        if e & 1:
            res = _ed_add(res, cur)
        cur = _ed_add(cur, cur)
        e >>= 1
    return res


def _encodepoint(pt) -> bytes:
    x, y, z, _ = pt
    zi = _inv(z)
    xp = (x * zi) % _Q
    yp = (y * zi) % _Q
    out = bytearray(yp.to_bytes(32, "little"))
    if xp & 1:
        out[31] |= 0x80
    return bytes(out)


def _decodepoint(s: bytes):
    y = int.from_bytes(s, "little") & ((1 << 255) - 1)
    if y >= _Q:
        raise ValueError("invalid y")
    x = _xrecover(y)
    if (x & 1) != ((s[31] >> 7) & 1):
        x = _Q - x
    pt = (x, y, 1, (x * y) % _Q)
    if (-x * x + y * y - 1 - _D * x * x * y * y) % _Q != 0:
        raise ValueError("point not on curve")
    return pt


def _hint(m: bytes) -> int:
    return int.from_bytes(hashlib.sha512(m).digest(), "little")


def ed25519_sign(msg: bytes, sk64: bytes) -> bytes:
    seed = sk64[:32]
    pk = sk64[32:64]
    h = hashlib.sha512(seed).digest()
    a = int.from_bytes(h[:32], "little")
    a &= (1 << 254) - 8
    a |= 1 << 254
    r = _hint(h[32:64] + msg)
    R = _encodepoint(_scalarmult(_B, r))
    k = _hint(R + pk + msg)
    S = (r + k * a) % _L
    return R + S.to_bytes(32, "little")


def ed25519_verify(msg: bytes, sig: bytes, pk: bytes) -> bool:
    if len(sig) != 64 or len(pk) != 32:
        return False
    try:
        A = _decodepoint(pk)
        R = _decodepoint(sig[:32])
    except ValueError:
        return False
    S = int.from_bytes(sig[32:64], "little")
    if S >= _L:
        return False
    k = _hint(sig[:32] + pk + msg)
    return _encodepoint(_scalarmult(_B, S)) == _encodepoint(_ed_add(R, _scalarmult(A, k)))


def sha256_file(path: str) -> bytes:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            chunk = f.read(16384)
            if not chunk:
                break
            h.update(chunk)
    return h.digest()


def sha256_zip_central_dir(zip_path: str) -> bytes:
    # Match AuthorGate.cpp sha256ZipCentralDir() byte-for-byte
    fsize = os.path.getsize(zip_path)
    if fsize < 22:
        raise ValueError(f"Invalid zip size: {zip_path}")
    tail_max = min(fsize, 65558)
    with open(zip_path, "rb") as f:
        f.seek(fsize - tail_max)
        tail = f.read(tail_max)
        found = False
        cd_size = 0
        cd_off = 0
        for i in range(tail_max - 22, -1, -1):
            if tail[i : i + 4] == b"PK\x05\x06":
                cmt_len = struct.unpack_from("<H", tail, i + 20)[0]
                if i + 22 + cmt_len == tail_max:
                    cd_size, cd_off = struct.unpack_from("<II", tail, i + 12)
                    found = True
                    break
        if not found or cd_size == 0 or cd_off + cd_size > fsize:
            raise ValueError(f"EOCD/CD not found in {zip_path}")
        f.seek(cd_off)
        h = hashlib.sha256()
        rem = cd_size
        while rem > 0:
            chunk = f.read(min(rem, 16384))
            if not chunk:
                raise EOFError(f"Unexpected EOF in {zip_path}")
            h.update(chunk)
            rem -= len(chunk)
        return h.digest()


def main() -> int:
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
    ap = argparse.ArgumentParser(description="Sign itachi.lic v2 Ed25519 manifest (pure Python)")
    ap.add_argument("key", help="Path to 64-byte itachi_signing_key.bin")
    ap.add_argument("out", help="Output path for signed itachi.lic")
    ap.add_argument("cam_apk", nargs="?", default="", help="Optional signed MiuiCamera.apk")
    ap.add_argument("--rom-dir", default=os.path.join(root, "rom"), help="ROM tree root containing vendor/ & system_ext/")
    ap.add_argument("--vendor", default="", help="Override vendor directory path")
    ap.add_argument("--system-ext", default="", help="Override system_ext directory path")
    ap.add_argument("--cam-apk", dest="cam_apk_opt", default="", help="Optional signed MiuiCamera.apk")
    args = ap.parse_args()
    if args.cam_apk_opt and not args.cam_apk:
        args.cam_apk = args.cam_apk_opt

    with open(args.key, "rb") as kf:
        sk = kf.read()
    if len(sk) != 64:
        print(f"Error: signing key must be 64 bytes ({args.key})", file=sys.stderr)
        return 2
    if sk[32:64] != PUBLIC_KEY:
        print("Error: signing key public bytes do not match kPublicKey!", file=sys.stderr)
        return 3

    rom = args.rom_dir
    vendor = args.vendor if args.vendor else os.path.join(rom, "vendor")
    system_ext = args.system_ext if args.system_ext else os.path.join(rom, "system_ext")
    targets = [
        os.path.join(vendor, "bin/hw/itachi-hal"),
        os.path.join(vendor, "bin/hw/itachi-fod"),
        os.path.join(vendor, "bin/hw/itachi-aod"),
        os.path.join(vendor, "bin/hw/itachi-vibrator"),
        os.path.join(system_ext, "bin/itachi-sensors"),
        os.path.join(system_ext, "lib64/libcsextimpl.so"),
        os.path.join(system_ext, "lib64/libpersist.sys.mu_itachi_duchamp.so"),
    ]
    hashes = []
    for i, path in enumerate(targets):
        if not os.path.isfile(path):
            print(f"Error: missing slot {i} target: {path}", file=sys.stderr)
            return 4
        hashes.append(sha256_file(path))

    if args.cam_apk:
        hashes.append(sha256_zip_central_dir(args.cam_apk))
    else:
        hashes.append(b"\x00" * 32)

    # LicenseManifestV2 payload = 4s I 32s + 8*32s = 296 bytes
    author_padded = AUTHOR_TAG.ljust(32, b"\x00")
    payload = struct.pack("<4sI32s", b"ITL2", 2, author_padded) + b"".join(hashes)
    assert len(payload) == 296

    sig = ed25519_sign(payload, sk)
    if not ed25519_verify(payload, sig, PUBLIC_KEY):
        print("Error: self-verify failed!", file=sys.stderr)
        return 7

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "wb") as of:
        of.write(payload + sig)
    cam_label = args.cam_apk if args.cam_apk else "none"
    print(f"Signed {args.out} ({len(payload) + len(sig)} bytes, cam_apk={cam_label})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
