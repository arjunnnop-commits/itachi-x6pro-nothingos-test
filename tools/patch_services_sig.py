#!/usr/bin/env python3
"""
patch_services_sig.py — Minimal, scoped signature-verification helper for Nothing OS 5.0
when including a modified, re-signed NothingSettings.apk (sharedUserId="android.uid.system").

Why needed on cold-boot ROM builds:
  NothingSettings.apk uses android:sharedUserId="android.uid.system". Because we cannot
  re-sign it with Nothing's private platform key after patching DEX, two things happen on boot:
    1. PackageManagerServiceUtils.verifySignatures() rejects NothingSettings.apk against
       android.uid.system unless com.android.settings is allowed.
    2. SELinuxMMAC (system_ext_mac_permissions.xml) must map the signing cert specifically
       for package="com.android.settings" to seinfo="platform" so it runs in
       u:r:system_app:s0 instead of falling back to untrusted/default.

Commands:
  - patch <in_services.jar> <out_services.jar>
  - patch-mac <signed_Settings.apk> <system_ext_mac_permissions.xml> [--pkg ...] [--seinfo ...]
  - cert-hex <signed.apk>
  - check-patched <services.jar>
"""
import argparse
import hashlib
import re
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


class DexIndex:
    def __init__(self, d: bytes):
        self.d = d
        self.str_sz, self.str_off = struct.unpack_from("<II", d, 0x38)
        self.type_sz, self.type_off = struct.unpack_from("<II", d, 0x40)
        self.proto_sz, self.proto_off = struct.unpack_from("<II", d, 0x48)
        self.mth_sz, self.mth_off = struct.unpack_from("<II", d, 0x58)
        self.cls_sz, self.cls_off = struct.unpack_from("<II", d, 0x60)

    def string(self, idx: int) -> str:
        off = struct.unpack_from("<I", self.d, self.str_off + idx * 4)[0]
        _, p = read_uleb128(self.d, off)
        end = self.d.find(b"\x00", p)
        return self.d[p:end].decode("utf-8", "replace")

    def type(self, idx: int) -> str:
        sidx = struct.unpack_from("<I", self.d, self.type_off + idx * 4)[0]
        return self.string(sidx)

    def _str_matches(self, idx: int, target_nul: bytes) -> bool:
        off = struct.unpack_from("<I", self.d, self.str_off + idx * 4)[0]
        _, p = read_uleb128(self.d, off)
        return self.d[p : p + len(target_nul)] == target_nul

    def str_idx(self, s: str) -> int:
        target_nul = s.encode("utf-8") + b"\x00"
        d = self.d
        str_off = self.str_off
        n = len(target_nul)
        for i in range(self.str_sz):
            off = struct.unpack_from("<I", d, str_off + i * 4)[0]
            _, p = read_uleb128(d, off)
            if d[p : p + n] == target_nul:
                return i
        raise KeyError(f"String not found: {s!r}")

    def type_idx(self, t: str) -> int:
        sidx = self.str_idx(t)
        d = self.d
        type_off = self.type_off
        for i in range(self.type_sz):
            if struct.unpack_from("<I", d, type_off + i * 4)[0] == sidx:
                return i
        raise KeyError(f"Type not found: {t}")

    def method_idx(self, cls: str, name: str, shorty: str) -> int:
        cidx = self.type_idx(cls)
        nidx = self.str_idx(name)
        sidx = self.str_idx(shorty)
        d = self.d
        mth_off = self.mth_off
        proto_off = self.proto_off
        for i in range(self.mth_sz):
            ci, pi, ni = struct.unpack_from("<HHI", d, mth_off + i * 8)
            if ni == nidx and ci == cidx:
                if struct.unpack_from("<I", d, proto_off + pi * 12)[0] == sidx:
                    return i
        raise KeyError(f"Method not found: {cls}->{name} ({shorty})")

    def find_method_code(self, cls: str, name: str):
        target_cidx = self.type_idx(cls)
        target_nidx = self.str_idx(name)
        for i in range(self.cls_sz):
            cidx, _, _, _, _, _, cdata, _ = struct.unpack_from("<IIIIIIII", self.d, self.cls_off + i * 32)
            if cidx != target_cidx or not cdata:
                continue
            p = cdata
            sf, p = read_uleb128(self.d, p)
            inf, p = read_uleb128(self.d, p)
            dm, p = read_uleb128(self.d, p)
            vm, p = read_uleb128(self.d, p)
            for _ in range(sf + inf):
                _, p = read_uleb128(self.d, p)
                _, p = read_uleb128(self.d, p)
            for cnt in (dm, vm):
                mid = 0
                for _ in range(cnt):
                    diff, p = read_uleb128(self.d, p)
                    mid += diff
                    _, p = read_uleb128(self.d, p)
                    coff, p = read_uleb128(self.d, p)
                    if not coff:
                        continue
                    _, _, nidx = struct.unpack_from("<HHI", self.d, self.mth_off + mid * 8)
                    if nidx == target_nidx:
                        regs, ins, outs, tries, _, sz = struct.unpack_from("<HHHHII", self.d, coff)
                        return coff, regs, ins, outs, tries, sz
        raise KeyError(f"Method code not found: {cls}->{name}")


def _emit_const_string(out: list, reg: int, sidx: int) -> None:
    if sidx <= 0xFFFF:
        out.extend([0x001A | (reg << 8), sidx])
    else:
        out.extend([0x001B | (reg << 8), sidx & 0xFFFF, (sidx >> 16) & 0xFFFF])


def _find_sysui_matcher(dex: "DexIndex"):
    """Return exact String target for com.android.systemui without mutating string_ids.
    Uses exact 'com.android.systemui' when present (<= 0xFFFF); otherwise selects a
    'com.android.systemui.*' constant <= 0xFFFF so callers verify pkg.length() == 20 && prefix.startsWith(pkg)."""
    try:
        idx = dex.str_idx("com.android.systemui")
        if idx <= 0xFFFF:
            return ("equals", idx)
    except KeyError:
        pass
    d = dex.d
    str_off = dex.str_off
    for i in range(min(dex.str_sz, 0x10000)):
        off = struct.unpack_from("<I", d, str_off + i * 4)[0]
        _, p = read_uleb128(d, off)
        if d[p : p + 21] == b"com.android.systemui.":
            return ("prefix20", i)
    raise KeyError("Neither 'com.android.systemui' nor a 'com.android.systemui.*' <=16-bit string found in DEX")


def _emit_split_verify_blocks(
    b1_max: int,
    b3_max: int,
    b1_base_pc: int,
    b3_base_pc: int,
    s_settings: int,
    sysui_mode: str,
    s_sysui_ref: int,
    m_equals: int,
    m_length: int,
    m_starts: int,
    t_pme: int,
    m_pme_init: int,
    s_exist_err: int,
    s_shared_err: int,
):
    """Emit split verified exact-match allowlist blocks for PackageManagerServiceUtils.verifySignatures.
    Only exact 'com.android.settings' and 'com.android.systemui' bypass mismatch throws; all others
    throw PackageManagerException with original error (-7 in b1, -8 in b3)."""
    b1: list[int] = []
    b3: list[int] = []

    # --- Block B1 header: v3 = s_exist_err, v4 = -7 ---
    _emit_const_string(b1, 3, s_exist_err)
    b1.append(0x0012 | (4 << 8) | ((-7 & 0xF) << 12))  # const/4 v4, -7
    shared_entry_pc = b1_base_pc + len(b1)

    # Shared check entry: "com.android.settings".equals(v0) -> return false
    _emit_const_string(b1, 5, s_settings)
    b1.extend([0x206E, m_equals, (5 & 0xF) | (0 << 4)])
    b1.append(0x050A)                                  # move-result v5
    if_set_pc = len(b1)
    b1.extend([0x0539, 0])                             # if-nez v5, :b1_ret_false

    # Check v0.length() == 20 before prefix match so "com.android.systemui.*" cannot pass
    if sysui_mode != "equals":
        b1.extend([0x106E, m_length, 0x0000])          # invoke-virtual {v0}, String.length()
        b1.append(0x050A)                              # move-result v5
        b1.extend([0x0213, 20])                        # const/16 v2, 20
        if_len_ne_pc = len(b1)
        b1.extend([0x2533, 0])                         # if-ne v5, v2, :b1_do_throw
    else:
        if_len_ne_pc = None

    b1_goto_sysui_pc = len(b1)
    b1.extend([0x0029, 0])                             # goto/16 :b3_check_sysui

    b1_do_throw_idx = len(b1)
    if if_len_ne_pc is not None:
        b1[if_len_ne_pc + 1] = (b1_do_throw_idx - if_len_ne_pc) & 0xFFFF
    b1_goto_throw_pc = len(b1)
    b1.extend([0x0029, 0])                             # goto/16 :b3_do_throw

    b1_ret_idx = len(b1)
    b1[if_set_pc + 1] = (b1_ret_idx - if_set_pc) & 0xFFFF
    b1.extend([0x0112, 0x010F])                        # const/4 v1, 0 ; return v1

    # --- Block B3 header: v3 = s_shared_err, v4 = -8 -> goto shared_entry ---
    _emit_const_string(b3, 3, s_shared_err)
    b3.append(0x0012 | (4 << 8) | ((-8 & 0xF) << 12))  # const/4 v4, -8
    b3_goto_shared_pc = len(b3)
    b3.extend([0x0029, (shared_entry_pc - (b3_base_pc + b3_goto_shared_pc)) & 0xFFFF])

    b3_sysui_idx = len(b3)
    _emit_const_string(b3, 5, s_sysui_ref)
    if sysui_mode == "equals":
        b3.extend([0x206E, m_equals, (5 & 0xF) | (0 << 4)])
    else:
        b3.extend([0x206E, m_starts, (5 & 0xF) | (0 << 4)])
    b3.append(0x050A)                                  # move-result v5
    b3_if_sysui_pc = len(b3)
    b3.extend([0x0539, 0])                             # if-nez v5, :b3_ret_false

    b3_do_throw_idx = len(b3)
    b3.extend([0x0522, t_pme])                         # new-instance v5, PackageManagerException
    b3.extend([0x3070, m_pme_init, 0x0345])            # invoke-direct {v5, v4, v3}, <init>(I, String)
    b3.append(0x0527)                                  # throw v5

    b3_ret_idx = len(b3)
    b3[b3_if_sysui_pc + 1] = (b3_ret_idx - b3_if_sysui_pc) & 0xFFFF
    b3.extend([0x0112, 0x010F])                        # const/4 v1, 0 ; return v1

    # Patch cross-block goto/16 offsets
    b1[b1_goto_sysui_pc + 1] = ((b3_base_pc + b3_sysui_idx) - (b1_base_pc + b1_goto_sysui_pc)) & 0xFFFF
    b1[b1_goto_throw_pc + 1] = ((b3_base_pc + b3_do_throw_idx) - (b1_base_pc + b1_goto_throw_pc)) & 0xFFFF

    assert len(b1) <= b1_max, f"verifySignatures B1 overflow: {len(b1)} > {b1_max}"
    assert len(b3) <= b3_max, f"verifySignatures B3 overflow: {len(b3)} > {b3_max}"
    while len(b1) < b1_max:
        b1.append(0x0000)
    while len(b3) < b3_max:
        b3.append(0x0000)
    return struct.pack(f"<{len(b1)}H", *b1), struct.pack(f"<{len(b3)}H", *b3)


def _locate_verify_signatures(jar_path: str):
    TARGET_CLS = "Lcom/android/server/pm/PackageManagerServiceUtils;"
    with zipfile.ZipFile(jar_path, "r") as zin:
        for name in zin.namelist():
            if name.startswith("classes") and name.endswith(".dex"):
                blob = zin.read(name)
                if b"PackageManagerServiceUtils;" in blob and b"has no signatures that match" in blob:
                    return name, bytearray(blob)
    raise RuntimeError("Could not locate PackageManagerServiceUtils.verifySignatures in services.jar")


_DALVIK_W = [1] * 256
for _op in (
    0x02, 0x05, 0x08, 0x13, 0x15, 0x16, 0x19, 0x1A, 0x1C, 0x1F, 0x20, 0x22, 0x23, 0x29,
    0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A,
    0x3B, 0x3C, 0x3D,
):
    _DALVIK_W[_op] = 2
for _op in range(0x44, 0x6E):
    _DALVIK_W[_op] = 2
for _op in (
    0x03, 0x06, 0x09, 0x14, 0x17, 0x1B, 0x24, 0x25, 0x26, 0x2A, 0x2B, 0x2C,
    0x6E, 0x6F, 0x70, 0x71, 0x72, 0x74, 0x75, 0x76, 0x77, 0x78,
):
    _DALVIK_W[_op] = 3
_DALVIK_W[0x18] = 5
for _op in range(0xD0, 0xE3):
    _DALVIK_W[_op] = 2


def _walk_insns(words: tuple, sz: int):
    pc = 0
    while pc < sz:
        w0 = words[pc]
        if w0 in (0x0100, 0x0200, 0x0300):
            break
        op = w0 & 0xFF
        yield pc, op
        pc += _DALVIK_W[op]


def _locate_sig_perm_policy(jar_path: str):
    TARGET_CLS = "Lcom/android/server/permission/access/permission/AppIdPermissionPolicy;"
    with zipfile.ZipFile(jar_path, "r") as zin:
        for name in zin.namelist():
            if name.startswith("classes") and name.endswith(".dex"):
                blob = zin.read(name)
                if b"AppIdPermissionPolicy;" in blob and b"shouldGrantPermissionBySignature" in blob:
                    return name, bytearray(blob)
    return None, None


def _is_sig_perm_patched(dex_bytes: bytes) -> bool:
    dex = DexIndex(dex_bytes)
    cls = "Lcom/android/server/permission/access/permission/AppIdPermissionPolicy;"
    coff, _, _, _, _, sz = dex.find_method_code(cls, "shouldGrantPermissionBySignature")
    words = struct.unpack_from(f"<{sz}H", dex_bytes, coff + 16)
    s_sysui = dex.str_idx("com.android.systemui")
    for pc, op in _walk_insns(words, sz):
        if op == 0x1A and words[pc + 1] == s_sysui:
            return True
        if op == 0x1B and (words[pc + 1] | (words[pc + 2] << 16)) == s_sysui:
            return True
    return False


def _patch_sig_perm_dex(dex_bytes: bytearray) -> bool:
    """Patch AppIdPermissionPolicy.shouldGrantPermissionBySignature so re-signed
    com.android.systemui and com.android.settings still receive platform signature
    permissions on cold boot (prevents SystemUI SecurityException -> RescueParty)."""
    if _is_sig_perm_patched(bytes(dex_bytes)):
        return False
    dex = DexIndex(bytes(dex_bytes))
    cls = "Lcom/android/server/permission/access/permission/AppIdPermissionPolicy;"
    coff, regs, ins, outs, tries, sz = dex.find_method_code(cls, "shouldGrantPermissionBySignature")
    assert tries == 0 and regs >= 19 and ins == 4 and outs >= 2, (
        f"Unexpected shouldGrantPermissionBySignature layout: regs={regs} ins={ins} outs={outs} tries={tries}"
    )
    words = struct.unpack_from(f"<{sz}H", dex_bytes, coff + 16)
    insns = list(_walk_insns(words, sz))

    s_sysui = dex.str_idx("com.android.systemui")
    s_settings = dex.str_idx("com.android.settings")
    s_sig_log = dex.str_idx("Signature permission ")
    m_get_pkg = dex.method_idx("Lcom/android/server/pm/pkg/PackageState;", "getPackageName", "L")
    m_are_eq = dex.method_idx("Lcom/android/server/permission/jarjar/kotlin/jvm/internal/Intrinsics;", "areEqual", "ZLL")
    m_slog_w = dex.method_idx("Landroid/util/Slog;", "w", "ILL")
    m_is_dbg = dex.method_idx("Landroid/os/Build;", "isDebuggable", "Z")

    # Locate the early `return v7` (false) right after signature match check fails:
    # pattern: if-nez v6, +3 ; return v7
    fail_ret_pc = None
    for idx, (pc, op) in enumerate(insns[:-1]):
        if op == 0x39 and (words[pc] >> 8) == 6 and words[pc + 1] == 3:
            npc, nop = insns[idx + 1]
            if nop == 0x0F and (words[npc] >> 8) == 7:
                fail_ret_pc = npc
                break
    assert fail_ret_pc is not None, "Could not locate signature-mismatch return v7 in shouldGrantPermissionBySignature"

    # Locate the Slog.w("Signature permission ... not in signature permission allowlist") log block
    # which runs from `sget-object` (after `if-nez v5, :return_true`) through `Slog.w(...)` just before `Build.isDebuggable()`
    log_str_pc = None
    for pc, op in insns:
        if op == 0x1A and words[pc + 1] == s_sig_log:
            log_str_pc = pc
            break
    assert log_str_pc is not None, "Could not locate Slog.w allowlist warning string"

    is_dbg_pc = None
    for pc, op in insns:
        if pc > log_str_pc and op == 0x71 and words[pc + 1] == m_is_dbg:
            is_dbg_pc = pc
            break
    assert is_dbg_pc is not None, "Could not locate Build.isDebuggable() after Slog.w"

    # Find the `if-nez v5, :return_true` just before the Slog.w block
    log_start_pc = None
    ret_true_pc = None
    for idx, (pc, op) in enumerate(insns):
        if pc < log_str_pc and op == 0x39 and (words[pc] >> 8) == 5:
            off = struct.unpack("<h", struct.pack("<H", words[pc + 1]))[0]
            tgt = pc + off
            if tgt > is_dbg_pc and (words[tgt] & 0xFF) == 0x0F and (words[tgt] >> 8) == 8:
                log_start_pc = insns[idx + 1][0]
                ret_true_pc = tgt
    assert log_start_pc is not None and ret_true_pc is not None, "Could not locate Slog.w block bounds"

    tramp_pc = log_start_pc + 1
    jump_to_tramp = tramp_pc - fail_ret_pc
    jump_over_log = is_dbg_pc - log_start_pc
    assert -128 <= jump_to_tramp <= 127, f"Trampoline out of goto/8 range: {jump_to_tramp}"
    assert -128 <= jump_over_log <= 127, f"Log skip out of goto/8 range: {jump_over_log}"

    # Build trampoline at tramp_pc .. is_dbg_pc:
    #   if (p2.getPackageName().equals("com.android.systemui") ||
    #       p2.getPackageName().equals("com.android.settings")) goto ret_true_pc;
    #   return v7;
    out = [((jump_over_log & 0xFF) << 8) | 0x28]  # at log_start_pc: goto is_dbg_pc
    out.extend([0x0178, m_get_pkg, 0x0012])       # invoke-interface/range {v18}, PackageState.getPackageName()
    out.append(0x060C)                            # move-result-object v6
    _emit_const_string(out, 9, s_sysui)           # const-string v9, "com.android.systemui"
    out.extend([0x2071, m_are_eq, 0x0096])        # invoke-static {v6, v9}, Intrinsics.areEqual
    out.append(0x090A)                            # move-result v9
    if1_pc = log_start_pc + len(out)
    out.extend([0x0939, (ret_true_pc - if1_pc) & 0xFFFF])  # if-nez v9, :ret_true
    _emit_const_string(out, 9, s_settings)        # const-string v9, "com.android.settings"
    out.extend([0x2071, m_are_eq, 0x0096])        # invoke-static {v6, v9}, Intrinsics.areEqual
    out.append(0x090A)                            # move-result v9
    if2_pc = log_start_pc + len(out)
    out.extend([0x0939, (ret_true_pc - if2_pc) & 0xFFFF])  # if-nez v9, :ret_true
    out.append(0x070F)                            # return v7 (false)

    block_len = is_dbg_pc - log_start_pc
    assert len(out) <= block_len, f"Trampoline overflow: {len(out)} > {block_len}"
    while len(out) < block_len:
        out.append(0x0000)

    # Patch fail_ret_pc -> goto tramp_pc, and write trampoline block
    struct.pack_into("<H", dex_bytes, coff + 16 + fail_ret_pc * 2, ((jump_to_tramp & 0xFF) << 8) | 0x28)
    dex_bytes[coff + 16 + log_start_pc * 2 : coff + 16 + is_dbg_pc * 2] = struct.pack(f"<{len(out)}H", *out)
    fix_dex_checksum(dex_bytes)
    print(
        f"Patched AppIdPermissionPolicy.shouldGrantPermissionBySignature: "
        f"fail_ret@0x{fail_ret_pc:x} -> tramp@0x{tramp_pc:x} (ret_true@0x{ret_true_pc:x}) "
        f"for com.android.systemui & com.android.settings"
    )
    return True


def _is_apply_policy_patched(dex_bytes: bytes) -> bool:
    dex = DexIndex(dex_bytes)
    coff, _, _, _, _, sz = dex.find_method_code("Lcom/android/server/pm/ScanPackageUtils;", "applyPolicy")
    words = struct.unpack_from(f"<{sz}H", dex_bytes, coff + 16)
    m_set_sig = dex.method_idx(
        "Lcom/android/internal/pm/parsing/pkg/ParsedPackage;", "setSigningDetails", "LL"
    )
    insns = list(_walk_insns(words, sz))
    if not any(op == 0x72 and words[pc + 1] == m_set_sig for pc, op in insns):
        return False
    try:
        m_ends = dex.method_idx("Ljava/lang/String;", "endsWith", "ZL")
        if any(op == 0x6E and words[pc + 1] == m_ends for pc, op in insns):
            return False
    except KeyError:
        pass
    return True


def _patch_apply_policy_dex(dex_bytes: bytearray) -> bool:
    """Patch ScanPackageUtils.applyPolicy in-place so ONLY com.android.systemui
    and com.android.settings receive platformPackage.getSigningDetails() and
    setSignedWithPlatformKey(true) at boot scan time — zero SystemUI crashes and zero
    post-boot bind-mount / black blink."""
    if _is_apply_policy_patched(bytes(dex_bytes)):
        return False
    dex = DexIndex(bytes(dex_bytes))
    cls = "Lcom/android/server/pm/ScanPackageUtils;"
    coff, regs, ins, outs, tries, sz = dex.find_method_code(cls, "applyPolicy")
    assert tries == 0 and regs == 9 and ins == 4 and outs >= 2, (
        f"Unexpected applyPolicy layout: regs={regs} ins={ins} outs={outs} tries={tries}"
    )
    words = struct.unpack_from(f"<{sz}H", dex_bytes, coff + 16)
    insns = list(_walk_insns(words, sz))

    m_set_apex = dex.method_idx("Lcom/android/internal/pm/parsing/pkg/ParsedPackage;", "setApex", "LZ")
    m_set_priv = dex.method_idx("Lcom/android/internal/pm/parsing/pkg/ParsedPackage;", "setPrivileged", "LZ")
    m_set_oem = dex.method_idx("Lcom/android/internal/pm/parsing/pkg/ParsedPackage;", "setOem", "LZ")
    m_set_ven = dex.method_idx("Lcom/android/internal/pm/parsing/pkg/ParsedPackage;", "setVendor", "LZ")
    m_set_prod = dex.method_idx("Lcom/android/internal/pm/parsing/pkg/ParsedPackage;", "setProduct", "LZ")
    m_set_sext = dex.method_idx("Lcom/android/internal/pm/parsing/pkg/ParsedPackage;", "setSystemExt", "LZ")
    m_set_odm = dex.method_idx("Lcom/android/internal/pm/parsing/pkg/ParsedPackage;", "setOdm", "LZ")
    m_get_pkg = dex.method_idx("Lcom/android/internal/pm/parsing/pkg/ParsedPackage;", "getPackageName", "L")
    m_pkg_sig = dex.method_idx("Lcom/android/internal/pm/parsing/pkg/ParsedPackage;", "getSigningDetails", "L")
    m_set_sig = dex.method_idx("Lcom/android/internal/pm/parsing/pkg/ParsedPackage;", "setSigningDetails", "LL")
    m_plat_sig = dex.method_idx("Lcom/android/server/pm/pkg/AndroidPackage;", "getSigningDetails", "L")
    m_set_plat = dex.method_idx("Lcom/android/internal/pm/parsing/pkg/ParsedPackage;", "setSignedWithPlatformKey", "LZ")
    m_cmp_sig = dex.method_idx("Lcom/android/server/pm/PackageManagerServiceUtils;", "compareSignatures", "ILL")
    try:
        m_equals = dex.method_idx("Ljava/lang/String;", "equals", "ZL")
    except KeyError:
        m_equals = dex.method_idx("Ljava/lang/Object;", "equals", "ZL")
    m_length = dex.method_idx("Ljava/lang/String;", "length", "I")
    m_starts = dex.method_idx("Ljava/lang/String;", "startsWith", "ZL")
    s_android = dex.str_idx("android")
    s_settings = dex.str_idx("com.android.settings")
    sysui_mode, s_sysui_ref = _find_sysui_matcher(dex)

    # Locate block [start_pc .. set_plat_pc): from `const/high16 v4, 0x0400` before setApex
    # (or if previously compacted, setApex is at offset 0 of our patched block!)
    set_apex_pc = next(pc for pc, op in insns if op == 0x72 and words[pc + 1] == m_set_apex)
    set_plat_pc = next(pc for pc, op in insns if op == 0x72 and words[pc + 1] == m_set_plat)
    if set_apex_pc >= 8 and words[set_apex_pc - 8] == 0x0415 and words[set_apex_pc - 7] == 0x0400:
        start_pc = set_apex_pc - 8
    elif set_apex_pc >= 6 and words[set_apex_pc - 6] == 0x0415 and words[set_apex_pc - 5] == 0x0400:
        start_pc = set_apex_pc - 6
    else:
        raise AssertionError(
            f"Unexpected start before setApex @ 0x{set_apex_pc:x}"
        )

    out = []

    # Branchless bitshift setters for the 7 partition flags (49 words total vs 75 stock):
    # v6 holds parseFlags; bit 26=apex, bit 17=privileged (already masked in v1),
    # bits 18..22 = oem, vendor, product, system_ext, odm.
    out.extend([0x04E2, (26 << 8) | 6])          # ushr-int/lit8 v4, v6, 26
    out.extend([0x04DD, (1 << 8) | 4])           # and-int/lit8  v4, v4, 1
    out.extend([0x2072, m_set_apex, 0x0045])     # invoke-interface {v5, v4}, setApex

    out.append(0x61B5)                           # and-int/2addr v1, v6
    out.extend([0x0138, 0x0003])                 # if-eqz v1, +3
    out.append(0x2101)                           # move v1, v2 (1)
    out.extend([0x2072, m_set_priv, 0x0015])     # invoke-interface {v5, v1}, setPrivileged

    out.extend([0x03E2, (18 << 8) | 6])          # ushr-int/lit8 v3, v6, 18 -> bit 0 = oem
    for idx_m, m_flag in enumerate((m_set_oem, m_set_ven, m_set_prod, m_set_sext, m_set_odm)):
        out.extend([0x04DD, (1 << 8) | 3])       # and-int/lit8  v4, v3, 1
        out.extend([0x2072, m_flag, 0x0045])     # invoke-interface {v5, v4}, setX
        if idx_m < 4:
            out.extend([0x03E2, (1 << 8) | 3])   # ushr-int/lit8 v3, v3, 1

    # Now compute signedWithPlatformKey (in v2) and upgrade signingDetails for SystemUI & Settings:
    #   v1 = v5.getPackageName()
    #   if (v7 == null) { v2 = "android".equals(v1); goto set_plat; }
    #   v4 = v7.getSigningDetails()
    #   if (v0 != 0 && (v1.endsWith("ui") || "com.android.settings".equals(v1))) {
    #       v5.setSigningDetails(v4);
    #       v2 = 1;
    #       goto set_plat;
    #   }
    #   v1 = v5.getSigningDetails()
    #   v1 = compareSignatures(v4, v1)
    #   v2 = (v1 == 0) ? 1 : 0;
    out.extend([0x1072, m_get_pkg, 0x0005])   # invoke-interface {v5}, getPackageName
    out.append(0x010C)                        # move-result-object v1
    if_has_plat = len(out)
    out.extend([0x0739, 0])                   # if-nez v7, :has_plat
    _emit_const_string(out, 4, s_android)     # const-string v4, "android"
    out.extend([0x206E, m_equals, 0x0014])    # invoke-virtual {v4, v1}, equals
    out.append(0x020A)                        # move-result v2
    goto_set_1 = len(out)
    out.append(0x0028)                        # goto :set_plat (1 word)

    has_plat_idx = len(out)
    out[if_has_plat + 1] = (has_plat_idx - if_has_plat) & 0xFFFF
    out.extend([0x1072, m_plat_sig, 0x0007])  # invoke-interface {v7}, getSigningDetails
    out.append(0x040C)                        # move-result-object v4 (platform SigningDetails)
    if_not_sys = len(out)
    out.extend([0x0038, 0])                   # if-eqz v0, :do_cmp (non-system apps)

    _emit_const_string(out, 2, s_settings)    # const-string v2, "com.android.settings"
    out.extend([0x206E, m_equals, 0x0012])    # invoke-virtual {v2, v1}, equals
    out.append(0x020A)                        # move-result v2
    if_set_match = len(out)
    out.extend([0x0239, 0])                   # if-nez v2, :grant_plat

    if sysui_mode == "equals":
        _emit_const_string(out, 2, s_sysui_ref)
        out.extend([0x206E, m_equals, 0x0012])
        out.append(0x020A)
        if_len_miss = None
        if_sysui_miss = len(out)
        out.extend([0x0238, 0])               # if-eqz v2, :do_cmp
    else:
        out.extend([0x106E, m_length, 0x0001])  # invoke-virtual {v1}, String.length()
        out.append(0x020A)                      # move-result v2
        out.extend([0x0313, 20])                # const/16 v3, 20
        if_len_miss = len(out)
        out.extend([0x3233, 0])                 # if-ne v2, v3, :do_cmp
        _emit_const_string(out, 2, s_sysui_ref)
        out.extend([0x206E, m_starts, 0x0012])  # invoke-virtual {v2, v1}, startsWith
        out.append(0x020A)
        if_sysui_miss = len(out)
        out.extend([0x0238, 0])                 # if-eqz v2, :do_cmp

    grant_plat_idx = len(out)
    out[if_set_match + 1] = (grant_plat_idx - if_set_match) & 0xFFFF
    out.extend([0x2072, m_set_sig, 0x0045])   # invoke-interface {v5, v4}, ParsedPackage.setSigningDetails
    out.append(0x1212)                        # const/4 v2, 1
    goto_set_2 = len(out)
    out.append(0x0028)                        # goto :set_plat (1 word)

    do_cmp_idx = len(out)
    out[if_not_sys + 1] = (do_cmp_idx - if_not_sys) & 0xFFFF
    if if_len_miss is not None:
        out[if_len_miss + 1] = (do_cmp_idx - if_len_miss) & 0xFFFF
    out[if_sysui_miss + 1] = (do_cmp_idx - if_sysui_miss) & 0xFFFF
    out.extend([0x1072, m_pkg_sig, 0x0005])   # invoke-interface {v5}, getSigningDetails
    out.append(0x010C)                        # move-result-object v1
    out.extend([0x2071, m_cmp_sig, 0x0014])   # invoke-static {v4, v1}, compareSignatures
    out.append(0x010A)                        # move-result v1
    out.append(0x1212)                        # const/4 v2, 1
    if_cmp_ok = len(out)
    out.extend([0x0138, 0])                   # if-eqz v1, :set_plat
    out.append(0x0212)                        # const/4 v2, 0

    max_words = set_plat_pc - start_pc
    assert len(out) <= max_words, f"applyPolicy patch overflow: {len(out)} > {max_words}"
    d1 = max_words - goto_set_1
    d2 = max_words - goto_set_2
    assert -128 <= d1 <= 127 and -128 <= d2 <= 127
    out[goto_set_1] = ((d1 & 0xFF) << 8) | 0x28
    out[goto_set_2] = ((d2 & 0xFF) << 8) | 0x28
    out[if_cmp_ok + 1] = (max_words - if_cmp_ok) & 0xFFFF
    while len(out) < max_words:
        out.append(0x0000)

    dex_bytes[coff + 16 + start_pc * 2 : coff + 16 + set_plat_pc * 2] = struct.pack(f"<{len(out)}H", *out)
    fix_dex_checksum(dex_bytes)
    print(
        f"Patched ScanPackageUtils.applyPolicy [0x{start_pc:x}..0x{set_plat_pc:x}): "
        f"grants platform SigningDetails + signedWithPlatformKey=true to com.android.systemui & com.android.settings"
    )
    return True


def is_patched(jar_path: str) -> bool:
    _, dex_bytes = _locate_verify_signatures(jar_path)
    dex = DexIndex(bytes(dex_bytes))
    coff, _, _, _, _, sz = dex.find_method_code("Lcom/android/server/pm/PackageManagerServiceUtils;", "verifySignatures")
    words = struct.unpack_from(f"<{sz}H", dex_bytes, coff + 16)
    insns = list(_walk_insns(words, sz))
    s_settings = dex.str_idx("com.android.settings")
    _, s_sysui_ref = _find_sysui_matcher(dex)
    # Require com.android.settings + exact sysui ref AND NO endsWith("ui") anywhere in verifySignatures
    try:
        m_ends = dex.method_idx("Ljava/lang/String;", "endsWith", "ZL")
        if any(op == 0x6E and words[pc + 1] == m_ends for pc, op in insns):
            return False
    except KeyError:
        pass
    has_settings = any(
        (op == 0x1A and words[pc + 1] == s_settings)
        or (op == 0x1B and (words[pc + 1] | (words[pc + 2] << 16)) == s_settings)
        for pc, op in insns
    )
    has_sysui = any(
        (op == 0x1A and words[pc + 1] == s_sysui_ref)
        or (op == 0x1B and (words[pc + 1] | (words[pc + 2] << 16)) == s_sysui_ref)
        for pc, op in insns
    )
    if not (has_settings and has_sysui):
        return False
    if not _is_apply_policy_patched(bytes(dex_bytes)):
        return False
    _, perm_dex = _locate_sig_perm_policy(jar_path)
    if perm_dex is not None and not _is_sig_perm_patched(bytes(perm_dex)):
        return False
    return True


def patch_services_jar(in_jar: str, out_jar: str) -> None:
    TARGET_CLS = "Lcom/android/server/pm/PackageManagerServiceUtils;"
    dex_name, dex_bytes = _locate_verify_signatures(in_jar)
    dex = DexIndex(bytes(dex_bytes))
    coff, regs, ins, outs, tries, sz = dex.find_method_code(TARGET_CLS, "verifySignatures")
    assert tries == 0 and regs >= 8, f"Unexpected verifySignatures layout: regs={regs} tries={tries}"
    words = struct.unpack_from(f"<{sz}H", dex_bytes, coff + 16)

    s_settings = dex.str_idx("com.android.settings")
    sysui_mode, s_sysui_ref = _find_sysui_matcher(dex)
    try:
        m_equals = dex.method_idx("Ljava/lang/String;", "equals", "ZL")
    except KeyError:
        m_equals = dex.method_idx("Ljava/lang/Object;", "equals", "ZL")
    m_length = dex.method_idx("Ljava/lang/String;", "length", "I")
    m_starts = dex.method_idx("Ljava/lang/String;", "startsWith", "ZL")

    insns_pre = list(_walk_insns(words, sz))
    vs_has_settings = any(
        (op == 0x1A and words[pc + 1] == s_settings)
        or (op == 0x1B and (words[pc + 1] | (words[pc + 2] << 16)) == s_settings)
        for pc, op in insns_pre
    )
    vs_has_sysui = any(
        (op == 0x1A and words[pc + 1] == s_sysui_ref)
        or (op == 0x1B and (words[pc + 1] | (words[pc + 2] << 16)) == s_sysui_ref)
        for pc, op in insns_pre
    )
    try:
        m_ends = dex.method_idx("Ljava/lang/String;", "endsWith", "ZL")
        vs_has_legacy_ends = any(op == 0x6E and words[pc + 1] == m_ends for pc, op in insns_pre)
    except KeyError:
        vs_has_legacy_ends = False

    modified = {}
    if vs_has_legacy_ends or not (vs_has_settings and vs_has_sysui):
        t_pme = dex.type_idx("Lcom/android/server/pm/PackageManagerException;")
        m_pme_init = dex.method_idx("Lcom/android/server/pm/PackageManagerException;", "<init>", "VIL")
        s_exist_err = dex.str_idx(" signatures do not match newer version; ignoring!")
        s_shared_err = dex.str_idx(" has no signatures that match those in shared user ")

        if vs_has_legacy_ends:
            set_pcs = [
                pc for pc, op in insns_pre
                if (op == 0x1A and words[pc + 1] == s_settings)
                or (op == 0x1B and (words[pc + 1] | (words[pc + 2] << 16)) == s_settings)
            ]
            assert len(set_pcs) == 2, f"Expected 2 patched blocks in legacy verifySignatures, got {set_pcs}"
            b1_start, b3_start = set_pcs[0], set_pcs[1]
            ret_pcs = [
                pc + 1 for pc, op in insns_pre
                if op == 0x0F and words[pc] == 0x010F and pc < sz - 1
            ]
            t1_end = next(r for r in ret_pcs if r > b1_start)
            t3_end = next(r for r in ret_pcs if r > b3_start)
        else:
            t_sb = dex.type_idx("Ljava/lang/StringBuilder;")
            throw_pcs = [pc for pc, op in insns_pre if op == 0x27]
            assert len(throw_pcs) == 3, f"Expected 3 throw instructions in verifySignatures, found {len(throw_pcs)}: {throw_pcs}"
            t1_end = throw_pcs[0] + 1
            t3_end = throw_pcs[2] + 1

            def find_sb_block_start(throw_pc: int) -> int:
                prev_pcs = [pc for pc, _ in insns_pre if throw_pc - 48 <= pc < throw_pc]
                for j in reversed(prev_pcs):
                    if (words[j] & 0xFF) == 0x22 and words[j + 1] == t_sb:
                        idx = prev_pcs.index(j)
                        if idx > 0 and (words[prev_pcs[idx - 1]] & 0xFF) == 0x22 and words[prev_pcs[idx - 1] + 1] == t_pme:
                            return prev_pcs[idx - 1]
                        return j
                raise RuntimeError(f"Could not locate StringBuilder block before throw @ 0x{throw_pc:x}")

            b1_start = find_sb_block_start(throw_pcs[0])
            b3_start = find_sb_block_start(throw_pcs[2])

        assert (words[0] & 0xFF) == 0x6E and words[3] == 0x000C, "Expected pkgSetting.getPackageName() -> v0 at entry"

        b1_blob, b3_blob = _emit_split_verify_blocks(
            t1_end - b1_start,
            t3_end - b3_start,
            b1_start,
            b3_start,
            s_settings,
            sysui_mode,
            s_sysui_ref,
            m_equals,
            m_length,
            m_starts,
            t_pme,
            m_pme_init,
            s_exist_err,
            s_shared_err,
        )

        dex_bytes[coff + 16 + b1_start * 2 : coff + 16 + t1_end * 2] = b1_blob
        dex_bytes[coff + 16 + b3_start * 2 : coff + 16 + t3_end * 2] = b3_blob
        fix_dex_checksum(dex_bytes)
        modified[dex_name] = bytes(dex_bytes)
        print(
            f"Patched {dex_name} verifySignatures: existing@[0x{b1_start:x}..0x{t1_end:x}), "
            f"sharedUser@[0x{b3_start:x}..0x{t3_end:x}) exact match com.android.settings & com.android.systemui"
        )

    # Also patch ScanPackageUtils.applyPolicy in the same DEX (usually classes3.dex)
    if _patch_apply_policy_dex(dex_bytes):
        modified[dex_name] = bytes(dex_bytes)

    # Also patch AppIdPermissionPolicy.shouldGrantPermissionBySignature (usually classes2.dex)
    perm_name, perm_bytes = _locate_sig_perm_policy(in_jar)
    if perm_name is not None:
        if perm_name in modified:
            perm_bytes = bytearray(modified[perm_name])
        if _patch_sig_perm_dex(perm_bytes):
            modified[perm_name] = bytes(perm_bytes)

    with zipfile.ZipFile(in_jar, "r") as zin, zipfile.ZipFile(out_jar, "w") as zout:
        for info in zin.infolist():
            payload = modified.get(info.filename, zin.read(info.filename))
            zi = zipfile.ZipInfo(info.filename, date_time=info.date_time)
            zi.compress_type = info.compress_type
            zi.external_attr = info.external_attr
            zout.writestr(zi, payload)


# ---------------------------------------------------------------------------
# Pure-Python ASN.1 DER / APK v2+v3 / PKCS#7 X.509 certificate extractor
# ---------------------------------------------------------------------------
def _der_read_tlv(buf: bytes, off: int):
    tag = buf[off]
    lb = buf[off + 1]
    if lb < 0x80:
        ln = lb
        hdr = 2
    else:
        n = lb & 0x7F
        ln = int.from_bytes(buf[off + 2 : off + 2 + n], "big")
        hdr = 2 + n
    start = off
    val_off = off + hdr
    end = val_off + ln
    return tag, val_off, end, buf[start:end]


def _extract_certs_from_pkcs7(der: bytes) -> list:
    certs = []

    def walk(buf: bytes, off: int, end: int, depth: int = 0):
        pos = off
        while pos < end:
            tag, voff, vend, full = _der_read_tlv(buf, pos)
            if tag == 0x30 and depth >= 2:
                try:
                    t0, v0, e0, _ = _der_read_tlv(buf, voff)
                    if t0 == 0x30 and e0 < vend:
                        t1, _, e1, _ = _der_read_tlv(buf, e0)
                        if t1 == 0x30 and e1 < vend:
                            t2, _, e2, _ = _der_read_tlv(buf, e1)
                            if t2 == 0x03 and e2 == vend:
                                certs.append(full.hex().lower())
                                pos = vend
                                continue
                except Exception:
                    pass
            if (tag & 0x20) or tag == 0xA0:
                walk(buf, voff, vend, depth + 1)
            pos = vend

    walk(der, 0, len(der), 0)
    return certs


def _extract_certs_from_v2v3_block(apk_path: str) -> list:
    with open(apk_path, "rb") as f:
        data = f.read()
    eocd = data.rfind(b"PK\x05\x06", max(0, len(data) - 65557))
    if eocd < 0:
        return []
    cd_off = struct.unpack_from("<I", data, eocd + 16)[0]
    magic = b"APK Sig Block 42"
    if cd_off < 32 or data[cd_off - 16 : cd_off] != magic:
        return []
    block_sz = struct.unpack_from("<Q", data, cd_off - 24)[0]
    block_start = cd_off - 8 - block_sz
    if block_start < 0 or struct.unpack_from("<Q", data, block_start)[0] != block_sz:
        return []
    pos = block_start + 8
    limit = cd_off - 24
    certs = []
    while pos + 12 <= limit:
        pair_len = struct.unpack_from("<Q", data, pos)[0]
        pair_id = struct.unpack_from("<I", data, pos + 8)[0]
        val = data[pos + 12 : pos + 8 + pair_len]
        pos += 8 + pair_len
        if pair_id in (0x7109871A, 0xF05368C0, 0x1B93AD61):
            p = 0
            if len(val) < 8:
                continue
            _signers_len = struct.unpack_from("<I", val, p)[0]; p += 4
            while p + 4 <= len(val):
                s_len = struct.unpack_from("<I", val, p)[0]; p += 4
                signer = val[p : p + s_len]; p += s_len
                if len(signer) < 4:
                    continue
                sd_len = struct.unpack_from("<I", signer, 0)[0]
                sd = signer[4 : 4 + sd_len]
                sp = 0
                dig_len = struct.unpack_from("<I", sd, sp)[0]; sp += 4 + dig_len
                if sp + 4 > len(sd):
                    continue
                certs_len = struct.unpack_from("<I", sd, sp)[0]; sp += 4
                certs_end = sp + certs_len
                while sp + 4 <= certs_end:
                    c_len = struct.unpack_from("<I", sd, sp)[0]; sp += 4
                    certs.append(sd[sp : sp + c_len].hex().lower())
                    sp += c_len
    return certs


def extract_apk_cert_hex(apk_path: str) -> list:
    certs = _extract_certs_from_v2v3_block(apk_path)
    if not certs:
        with zipfile.ZipFile(apk_path, "r") as zf:
            for name in zf.namelist():
                if name.startswith("META-INF/") and name.upper().endswith((".RSA", ".EC", ".DSA")):
                    certs.extend(_extract_certs_from_pkcs7(zf.read(name)))
    seen = []
    for c in certs:
        if c not in seen:
            seen.append(c)
    if not seen:
        raise RuntimeError(f"No signing certificates found in {apk_path}")
    return seen


def ensure_mac_permissions(apk_path: str, mac_xml_path: str, pkg: str = "com.android.settings", seinfo: str = "platform") -> None:
    certs = extract_apk_cert_hex(apk_path)
    cert_hex = certs[0]
    with open(mac_xml_path, "r", encoding="utf-8", errors="replace") as f:
        xml = f.read()
    entry = f'<signer signature="{cert_hex}"><package name="{pkg}"><seinfo value="{seinfo}"/></package></signer>'
    if cert_hex in xml and f'name="{pkg}"' in xml:
        print(f"mac_permissions already contains scoped rule for {pkg} ({cert_hex[:16]}...)")
        return
    xml = re.sub(
        rf'<signer signature="[0-9a-fA-F]+"><package name="{re.escape(pkg)}"><seinfo value="{re.escape(seinfo)}"/></package></signer>',
        "",
        xml,
    )
    if "</policy>" not in xml:
        raise RuntimeError(f"Invalid mac_permissions XML (missing </policy>): {mac_xml_path}")
    xml = xml.replace("</policy>", entry + "</policy>", 1)
    with open(mac_xml_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(xml)
    print(f"Added scoped {seinfo} seinfo rule for {pkg} to {mac_xml_path} (cert={cert_hex[:16]}...)")


def main() -> int:
    ap = argparse.ArgumentParser(description="Scoped services.jar + mac_permissions helper for NothingSettings.apk")
    sub = ap.add_subparsers(dest="cmd", required=True)

    p_patch = sub.add_parser("patch", help="Patch services.jar verifySignatures for com.android.settings")
    p_patch.add_argument("in_jar")
    p_patch.add_argument("out_jar")

    p_chk = sub.add_parser("check-patched", help="Exit 0 if services.jar verifySignatures is already patched")
    p_chk.add_argument("jar")

    p_mac = sub.add_parser("patch-mac", help="Add scoped package signer rule to mac_permissions.xml")
    p_mac.add_argument("apk")
    p_mac.add_argument("mac_xml")
    p_mac.add_argument("--pkg", default="com.android.settings")
    p_mac.add_argument("--seinfo", default="platform")

    p_cert = sub.add_parser("cert-hex", help="Print APK X.509 signing certificate DER hex")
    p_cert.add_argument("apk")

    args = ap.parse_args()
    if args.cmd == "patch":
        patch_services_jar(args.in_jar, args.out_jar)
    elif args.cmd == "check-patched":
        return 0 if is_patched(args.jar) else 1
    elif args.cmd == "patch-mac":
        ensure_mac_permissions(args.apk, args.mac_xml, args.pkg, args.seinfo)
    elif args.cmd == "cert-hex":
        for h in extract_apk_cert_hex(args.apk):
            print(h[:64] + "..." if len(h) > 64 else h)
    return 0


if __name__ == "__main__":
    sys.exit(main())
