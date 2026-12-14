#!/usr/bin/env python3
"""
patch_miuicamera.py — Patch HyperOS MiuiCamera.apk (6.4.000540.0) classes2.dex + classes5.dex
for Nothing OS 5.0 on POCO X6 Pro (duchamp):
  1. Lw7/c.<clinit>: read ro.product.mod_device ("duchamp") instead of global Build.DEVICE (gate-free).
  2. Lb6/N0;->J: null-guard Lb6/D0;->e (tuning ImageReader surface).
  3. Common->R3, Common->v2, Common->w8: return true (Leica CV/shutter/watermark + VideoSAT 60fps).
  4. LH3/b->U, LH3/e->v, Lb6/c.<init>: bypass LBg/C;->r() gate locally and enumerate CameraCharacteristics$Key.
  5. OfflineImageData.isDataReady(): don't block 64MP/Burst capture when mTuningImage is null.
  6. Lb6/D0;->u: DepthReader format 0x20363159 (Y16) -> 0x23 (YUV_420_888) for Portrait.
  7. Redirect MizoneReprocessorUtil & ReprocessorFactory ISP_INTERFACE -> SoftwareCodecReprocessor.
  8. SoftwareCodecReprocessor.submit(): pass original ArrayList<Image> to onImageClosed().
  9. Ln4/o;.run() (ParallelSaveRequest): when SoftwareCodecReprocessor produces a 0-EXIF JPEG,
     propagate Ln4/b;.k (mOrientation) and preserve raw (W, H) without swapping so EXIF
     Orientation (0x112) and MediaStore ORIENTATION save upright portrait/landscape photos.

Usage:
  python3 tools/patch_miuicamera.py <input_MiuiCamera.apk> <output_unsigned.apk>
Then 16KB-align via tools/zipalign_py.py and sign with apksigner, placing at:
  /system_ext/priv-app/MiuiCamera/MiuiCamera.apk (and remove /system_ext/priv-app/NTCamera/)
"""
import hashlib
import os
import struct
import sys
import zipfile
import zlib

if len(sys.argv) != 3:
    print(f"Usage: {sys.argv[0]} <in.apk> <out_unsigned.apk>")
    sys.exit(1)

src_apk, out_apk = sys.argv[1], sys.argv[2]


def fix_dex_checksum(dex: bytearray) -> None:
    dex[12:32] = hashlib.sha1(dex[32:]).digest()
    struct.pack_into("<I", dex, 8, zlib.adler32(dex[12:]) & 0xFFFFFFFF)


with zipfile.ZipFile(src_apk, "r") as zin:
    dex1 = bytearray(zin.read("classes.dex"))
    dex2 = bytearray(zin.read("classes2.dex"))
    dex4 = bytearray(zin.read("classes4.dex"))
    dex5 = bytearray(zin.read("classes5.dex"))

# 0. classes.dex: LC/J2;->d (0x1e8db4): return false (0 = valid) to bypass Gallery URI validation
j2_base = 0x1E8DB4 + 16
assert dex1[j2_base : j2_base + 4].hex() == "12101a01", f"LC/J2;->d mismatch: {dex1[j2_base:j2_base+4].hex()}"
dex1[j2_base : j2_base + 6] = bytes.fromhex("12000f000000")
fix_dex_checksum(dex1)

# 1. classes2.dex: Lw7/c.<clinit> -> ro.product.mod_device ("duchamp") gate-free
base = 0x64AC80 + 16
orig_sput_a = bytes(dex2[base + 0x002 * 2 : base + 0x004 * 2])
orig_const_mod = bytes(dex2[base + 0x0A7 * 2 : base + 0x0A9 * 2])
orig_inv_getprop = bytes(dex2[base + 0x0B7 * 2 : base + 0x0BA * 2])
assert orig_sput_a[0] == 0x69, f"Unexpected sput-object at +002: {orig_sput_a.hex()}"
assert orig_const_mod[0] == 0x1A, f"Unexpected const-string at +0a7: {orig_const_mod.hex()}"
assert orig_inv_getprop[0] == 0x71, f"Unexpected invoke-static at +0b7: {orig_inv_getprop.hex()}"
assert dex2[base + 0x0BD * 2] == 0x1A, f"Unexpected opcode at +0bd: {dex2[base+0x0bd*2:base+0x0bf*2].hex()}"
assert dex2[base + 0x0D3 * 2 : base + 0x0D4 * 2] == b"\x0e\x00", "Unexpected return-void at +0d3"
patch_words = orig_const_mod + orig_inv_getprop + b"\x0c\x00" + orig_sput_a + (b"\x00\x00" * 14)
assert len(patch_words) == (0x0D3 - 0x0BD) * 2
dex2[base + 0x0BD * 2 : base + 0x0D3 * 2] = patch_words

# 2. classes2.dex: Lb6/N0;->J null-check Lb6/D0;->e (tuning ImageReader)
n0_base = 0x2ADD24 + 16
orig_iget_e = bytes(dex2[n0_base + 0x0D9 * 2 : n0_base + 0x0DB * 2])
orig_get_surf = bytes(dex2[n0_base + 0x0DB * 2 : n0_base + 0x0DE * 2])
orig_add_target = bytes(dex2[n0_base + 0x0F6 * 2 : n0_base + 0x0F9 * 2])
dex2[n0_base + 0x0D9 * 2 : n0_base + 0x0FA * 2] = (
    orig_iget_e
    + b"\x38\x02\x1f\x00"
    + orig_get_surf
    + b"\x0c\x02"
    + b"\x38\x02\x19\x00"
    + orig_add_target
    + b"\x28\x1b"
    + b"\x00\x00" * 19
)

# 3. classes2.dex: Leica & VideoSAT feature gates in Common
for co, expected_hex, label in [
    (0x5B66D0, "2000fa290f00", "Common->R3 (Leica CV/shutter/filter)"),
    (0x5B6010, "2000fa290f00", "Common->v2 (leicaDevice/watermark)"),
    (0x5B7A54, "2000f4290f00", "Common->w8 (supportVideoSAT -> id0 for 60fps)"),
]:
    off = co + 16
    assert dex2[off : off + 6].hex() == expected_hex, f"{label} mismatch: {dex2[off:off+6].hex()}"
    dex2[off : off + 6] = bytes.fromhex("121000000f00")

# 4. classes2.dex: Bypass LBg/C;->r() gate for vendor tag setup & enumerate CameraCharacteristics$Key
for label, off, exp in [
    ("LH3/b->U +0x053", 0x1F35DC + 16 + 0x053 * 2, "38020500"),
    ("LH3/e->v +0x088", 0x1F3018 + 16 + 0x088 * 2, "38000500"),
    ("Lb6/c.<init> +0x325", 0x27F630 + 16 + 0x325 * 2, "38052a00"),
]:
    assert dex2[off : off + 4].hex() == exp, f"{label} mismatch: {dex2[off:off+4].hex()}"
    dex2[off : off + 4] = b"\x00\x00\x00\x00"

c_base = 0x27F630 + 16
assert dex2[c_base + 0x32D * 2 : c_base + 0x32F * 2].hex() == "1c00f60a", "Lb6/c const-class mismatch"
assert dex2[c_base + 0x333 * 2 : c_base + 0x335 * 2].hex() == "38053c00", "Lb6/c if-eqz v5 mismatch"
assert dex2[c_base + 0x33D * 2 : c_base + 0x33F * 2].hex() == "38003200", "Lb6/c if-eqz v0 mismatch"
assert dex2[c_base + 0x343 * 2 : c_base + 0x345 * 2].hex() == "1f00f60a", "Lb6/c check-cast mismatch"
assert dex2[c_base + 0x347 * 2 : c_base + 0x349 * 2].hex() == "6e10eb28", "Lb6/c getName mismatch"
dex2[c_base + 0x32E * 2 : c_base + 0x32F * 2] = bytes.fromhex("ed0a")
dex2[c_base + 0x334 * 2 : c_base + 0x335 * 2] = bytes.fromhex("1c00")
dex2[c_base + 0x33E * 2 : c_base + 0x33F * 2] = bytes.fromhex("1200")
dex2[c_base + 0x344 * 2 : c_base + 0x345 * 2] = bytes.fromhex("ed0a")
dex2[c_base + 0x348 * 2 : c_base + 0x349 * 2] = bytes.fromhex("d228")

# 6. classes2.dex: Lb6/D0;->u DepthReader ImageReader format Y16 (0x20363159) -> YUV_420_888 (0x23)
depth_off = 0x2AA564 + 16 + 0x00E * 2
assert dex2[depth_off : depth_off + 6].hex() == "140259313620", (
    f"Unexpected Lb6/D0;->u format const: {dex2[depth_off:depth_off+6].hex()}"
)
dex2[depth_off + 2 : depth_off + 6] = bytes.fromhex("23000000")

# 9. classes2.dex: Ln4/o;.run() (ParallelSaveRequest) EXIF & MediaStore orientation fix
# When SoftwareCodecReprocessor emits JFIF with no EXIF (Lg8/b;.r() == 0), propagate mOrientation
# (Ln4/b;.k) into orientation (v12) and keep raw pixel dimensions (no W/H swap).
# Skip propagating mOrientation if width < height (watermark pipeline already rotated pixels upright).
o_base = 0x603218 + 16
assert dex2[o_base + 0x007F * 2 : o_base + 0x0081 * 2].hex() == "390aa700", "Ln4/o +007f mismatch"
assert dex2[o_base + 0x0090 * 2 : o_base + 0x0092 * 2].hex() == "390e9600", "Ln4/o +0090 mismatch"
assert dex2[o_base + 0x00EA * 2 : o_base + 0x00EB * 2].hex() == "2827", "Ln4/o +00ea mismatch"
exp_0111_0145 = (
    "1a02325a220c3e2370206dd08c0054088ea36e2076d08c006e1083d00c000c08233c272b71308b55820c"
    "5202b0a35208b1a3540caba3540daca354cce40e6e20c714dc000c0c6e107cca0c000a0c520db2a3"
    "b0cdd4ddb400390d0300280602250800012802022500"
)
assert dex2[o_base + 0x0111 * 2 : o_base + 0x0145 * 2].hex() == exp_0111_0145, "Ln4/o 0111..0145 mismatch"
orig_0126_0139 = bytes(dex2[o_base + 0x0126 * 2 : o_base + 0x013A * 2])
dex2[o_base + 0x007F * 2 : o_base + 0x0081 * 2] = bytes.fromhex("390a9200")
dex2[o_base + 0x0090 * 2 : o_base + 0x0092 * 2] = bytes.fromhex("390e8100")
dex2[o_base + 0x0111 * 2 : o_base + 0x0145 * 2] = orig_0126_0139 + bytes.fromhex(
    # If pixels are already portrait (v2 < v8, watermarked), force v12 = 0 (no EXIF rotation).
    # Else if v12 != 0, keep v12.
    # Else read v38 (Ln4/b)->d (LS9/q)->r (LS9/r)->y (mJpegRotation). Never swap W/H.
    "35820400"      # 0125: if-ge v2, v8 -> 0129 (skip zeroing when width >= height)
    "120c"          # 0127: const/4 v12, 0
    "281d"          # 0128: goto 0145
    "380c0300"      # 0129: if-eqz v12 -> 012c
    "281a"          # 012b: goto 0145
    "080d2600"      # 012c: move-object/from16 v13, v38
    "54ddaba3"      # 012e: iget-object v13, v13, Ln4/b;->d (0xa3ab)
    "380d1500"      # 0130: if-eqz v13 -> 0145
    "54dde30e"      # 0132: iget-object v13, v13, LS9/q;->r (0x0ee3)
    "380d1100"      # 0134: if-eqz v13 -> 0145
    "52dc360f"      # 0136: iget v12, v13, LS9/r;->y (0x0f36)
    "280d"          # 0138: goto 0145
    + "0000" * 12   # 0139..0144: nop slide
)
# Always update thumbnail in Ln4/o;.i
assert dex2[o_base + 0x0276 * 2 : o_base + 0x0278 * 2].hex() == "39040a00", "Ln4/o +0276 mismatch"
dex2[o_base + 0x0276 * 2 : o_base + 0x0278 * 2] = bytes.fromhex("00000000")

# 4c. classes2.dex: Lx3/c;->b() (0x64cda4): disable broken BGRA preview thumbnail (return-void)
x3_base = 0x64CDA4 + 16
assert dex2[x3_base : x3_base + 4].hex() == "12041206", f"Lx3/c;->b mismatch: {dex2[x3_base:x3_base+4].hex()}"
dex2[x3_base : x3_base + 2] = bytes.fromhex("0e00")

# 4d. Keep Ln4/A;-><init> parallel flag stock so PreviewSaveRequest + ParallelSaveRequest share one MediaStore row (no ~2.jpg duplicates).

# 4b. classes2.dex: Lb6/c;->z0() (isSupportedQcfa) - return true for front camera (b == 1)
# so Lx3/n;->o() doubles 2304x1728 -> 4608x3456 (16MP selfie via doFrontY2YScale).
z0_base = 0x27D370 + 16
assert dex2[z0_base + 0x0E * 2 : z0_base + 0x10 * 2].hex() == "38011e00", "Lb6/c;->z0 0x0e mismatch"
assert dex2[z0_base + 0x23 * 2 : z0_base + 0x24 * 2].hex() == "2802", "Lb6/c;->z0 0x23 mismatch"
assert dex2[z0_base + 0x24 * 2 : z0_base + 0x30 * 2].hex() == "1201711046cf01000c005b3075242805620079875b307524", "Lb6/c;->z0 0x24..0x30 mismatch"
dex2[z0_base + 0x0E * 2 : z0_base + 0x10 * 2] = bytes.fromhex("38011600")
dex2[z0_base + 0x23 * 2 : z0_base + 0x24 * 2] = bytes.fromhex("2806")
dex2[z0_base + 0x24 * 2 : z0_base + 0x30 * 2] = bytes.fromhex("5231d82412103201050062007a872803620079875b307524")

# 4e. classes2.dex: Lb6/G0;->handleQuickViewImageIfNeed (0x2abd84): never disable QuickView on flash capture
qv_off = 0x2ABD84 + 16 + 0x005F * 2
assert dex2[qv_off : qv_off + 4].hex() == "38001b00", f"Lb6/G0;->handleQuickViewImageIfNeed mismatch: {dex2[qv_off:qv_off+4].hex()}"
dex2[qv_off : qv_off + 4] = bytes.fromhex("281b0000")

# 4f. classes2.dex: Camera2Module;->initPreviewDecoders (0x3a9f0c): return 0 for Front Portrait (0x9003)
# so PreviewImageReader is not attached to S_AiBokeh PostTPI (which never returns extra outYUV buffers, stalling at max_buffers=12).
ipd_off = 0x3A9F0C
ipd_regs, ipd_ins, ipd_outs, ipd_tries, ipd_dbg, ipd_sz = struct.unpack_from("<HHHHII", dex2, ipd_off)
assert ipd_tries == 0 and ipd_sz == 57, f"initPreviewDecoders header mismatch: tries={ipd_tries} sz={ipd_sz}"
ipd_base = ipd_off + 16
ipd_orig = bytes(dex2[ipd_base : ipd_base + ipd_sz * 2])
assert ipd_orig[0:4].hex() == "2200000e", f"initPreviewDecoders start mismatch: {ipd_orig[0:4].hex()}"
ipd_prefix = bytes.fromhex(
    "5250c635"      # 0000: iget v0, v5, BaseModule;->mOperatingMode:I
    "140103900000"  # 0002: const v1, 0x9003
    "33100400"      # 0005: if-ne v0, v1 -> 0009
    "1200"          # 0007: const/4 v0, 0
    "0f00"          # 0008: return v0
)
dex2[ipd_base : ipd_base + ipd_sz * 2] = (
    ipd_prefix
    + ipd_orig[0x00 * 2 : 0x12 * 2]
    + ipd_orig[0x19 * 2 : 0x1C * 2]
    + ipd_orig[0x21 * 2 : 0x39 * 2]
    + (b"\x00\x00" * 3)
)

# 4g. classes2.dex: Lb6/X;->m1 (0x29f61c): bypass switchToOffline (unsupported on Camera 1; throws uncaught IllegalArgumentException)
m1_off = 0x29F61C + 16 + 0x0014 * 2
assert dex2[m1_off : m1_off + 4].hex() == "380ac700", f"Lb6/X;->m1 mismatch: {dex2[m1_off:m1_off+4].hex()}"
dex2[m1_off : m1_off + 4] = bytes.fromhex("2900c700")

fix_dex_checksum(dex2)

# 5. classes5.dex: OfflineImageData.isDataReady()
oid_base = 0x11F01C + 16
assert dex5[oid_base + 0x05F * 2] == 0x38, f"Unexpected +05f: {hex(dex5[oid_base + 0x05F * 2])}"
assert dex5[oid_base + 0x06E * 2] == 0x38, f"Unexpected +06e: {hex(dex5[oid_base + 0x06E * 2])}"
dex5[oid_base + 0x05F * 2 : oid_base + 0x061 * 2] = b"\x00\x00\x00\x00"
dex5[oid_base + 0x06E * 2 : oid_base + 0x070 * 2] = b"\x00\x00\x00\x00"

# 7. classes5.dex: Redirect MizoneReprocessorUtil & ReprocessorFactory ISP_INTERFACE -> SoftwareCodecReprocesso
miz_get = 0x11D9C4 + 16
assert dex5[miz_get : miz_get + 4].hex() == "62008b6b", f"Unexpected Mizone getReprocessor: {dex5[miz_get:miz_get+4].hex()}"
dex5[miz_get + 2 : miz_get + 4] = bytes.fromhex("be6b")

miz_init = 0x11DA00 + 16
assert dex5[miz_init : miz_init + 30].hex() == "71104e0e010062008b6b6e103a0e00000c001f00f2056e20c20e10000e00"
dex5[miz_init + 8 : miz_init + 10] = bytes.fromhex("be6b")
dex5[miz_init + 20 : miz_init + 22] = bytes.fromhex("fd05")
dex5[miz_init + 24 : miz_init + 26] = bytes.fromhex("180f")

rf_isp = 0x10F9C0 + 16 + 0x42 * 2
assert dex5[rf_isp : rf_isp + 4].hex() == "62048b6b", f"Unexpected ReprocessorFactory+0x42: {dex5[rf_isp:rf_isp+4].hex()}"
dex5[rf_isp + 2 : rf_isp + 4] = bytes.fromhex("be6b")

# 8. classes5.dex: SoftwareCodecReprocessor.submit() closing original Image list
scr_sub = 0x11585C + 16 + 0x8E * 2
exp_scr_sub = "6e202d0e17007100a30d00000c026e20a60d12006e100d0e07000c0138010e001a02df3b7120861720006e10110e07000c007220030e0100"
assert dex5[scr_sub : scr_sub + 56].hex() == exp_scr_sub
dex5[scr_sub : scr_sub + 56] = bytes.fromhex(
    "6e202d0e17000c037100a30d00000c026e20a60d12006e100d0e07000c0138010d0007307220030e0100"
    + "0000" * 7
)
# 9. classes4.dex: Per-camera NV21/NV12 in Lt9/e;->j() + nop F4() override in Lt9/e;->e()
# On duchamp: Front (cam 1) needs v2=2 (NV21), Rear (cam 0) needs v2=1 (NV12).
e_base = 0x196858 + 16 + 0x0020 * 2
assert dex4[e_base : e_base + 6].hex() == "014238020400", f"Lt9/e;->e mismatch: {dex4[e_base:e_base+6].hex()}"
dex4[e_base : e_base + 2] = bytes.fromhex("0000")
j_base = 0x1967F4 + 16
assert dex4[j_base : j_base + 4].hex() == "630063e9", f"Lt9/e;->j mismatch: {dex4[j_base:j_base+4].hex()}"
dex4[j_base : j_base + 82] = bytes.fromhex(
    "71004e0e0000"  # invoke-static {}, Lb0/a;->f()Lg0/s;
    "0c00"          # move-result-object v0
    "6e10a31c0000"  # invoke-virtual {v0}, Lg0/s;->K()Z (isFrontCamera)
    "0a00"          # move-result v0
    "0f00"          # return v0 (1=Front->v2=2, 0=Rear->v2=1)
    + "0000" * 32
)
fix_dex_checksum(dex4)
fix_dex_checksum(dex5)

with zipfile.ZipFile(src_apk, "r") as zin, zipfile.ZipFile(out_apk, "w") as zout:
    for item in zin.infolist():
        if item.filename.startswith("META-INF/"):
            continue
        if item.filename == "classes.dex":
            data = bytes(dex1)
        elif item.filename == "classes2.dex":
            data = bytes(dex2)
        elif item.filename == "classes4.dex":
            data = bytes(dex4)
        elif item.filename == "classes5.dex":
            data = bytes(dex5)
        else:
            data = zin.read(item.filename)
        zi = zipfile.ZipInfo(item.filename, date_time=item.date_time)
        zi.compress_type = item.compress_type
        zi.external_attr = item.external_attr
        zout.writestr(zi, data)

print(f"Patched -> {out_apk} ({os.path.getsize(out_apk)} bytes)")
