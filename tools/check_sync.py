#!/usr/bin/env python3
"""Verify stages/ -> rom/ sync (no drift) and SHA256SUMS.txt integrity."""
import argparse
import hashlib
import os
import sys

CORE_STAGES = [
    "stage1_props_rro",
    "stage2_selinux",
    "stage3_fod_hal",
    "stage4_sofod_aod",
    "stage5_wake_gestures",
    "stage7_ram_booster",
]
PARTITIONS = ["system", "system_ext", "vendor", "odm"]
NATIVE_ELFS = [
    "stages/stage3_fod_hal/vendor/bin/hw/itachi-fod",
    "stages/stage4_sofod_aod/vendor/bin/hw/itachi-aod",
    "stages/stage3_fod_hal/vendor/bin/hw/itachi-vibrator",
    "stages/stage3_fod_hal/vendor/lib64/libitachi_face_shim.so",
    "stages/stage3_fod_hal/vendor/lib64/libitachi_fp_shim.so",
    "stages/stage5_wake_gestures/system_ext/bin/itachi-sensors",
]


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def expected_rom_tree(root: str) -> dict[str, bytes]:
    merged: dict[str, bytes] = {}
    for stage in CORE_STAGES:
        for part in PARTITIONS:
            base = os.path.join(root, "stages", stage, part)
            if not os.path.isdir(base):
                continue
            for dirpath, _, filenames in os.walk(base):
                for fname in filenames:
                    abs_f = os.path.join(dirpath, fname)
                    rel = os.path.relpath(abs_f, os.path.join(root, "stages", stage)).replace("\\", "/")
                    with open(abs_f, "rb") as f:
                        content = f.read()
                    if rel.endswith("/build.prop.append") and rel in merged:
                        merged[rel] = merged[rel] + b"\n" + content
                    elif rel.endswith("/itachi_system_ext_file_contexts") and rel in merged:
                        merged[rel] = merged[rel] + content
                    else:
                        merged[rel] = content
    return merged


def actual_rom_tree(root: str) -> dict[str, bytes]:
    rom_dir = os.path.join(root, "rom")
    out: dict[str, bytes] = {}
    for dirpath, _, filenames in os.walk(rom_dir):
        for fname in filenames:
            abs_f = os.path.join(dirpath, fname)
            rel = os.path.relpath(abs_f, rom_dir).replace("\\", "/")
            with open(abs_f, "rb") as f:
                out[rel] = f.read()
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description="Check stages/ vs rom/ drift and SHA256SUMS.txt")
    ap.add_argument("--root", default=os.path.abspath(os.path.join(os.path.dirname(__file__), "..")))
    ap.add_argument("--show-elf-hashes", action="store_true")
    args = ap.parse_args()

    exp = expected_rom_tree(args.root)
    act = actual_rom_tree(args.root)
    errors = []

    for k in sorted(set(exp) | set(act)):
        if k not in act:
            errors.append(f"MISSING in rom/: {k}")
        elif k not in exp:
            errors.append(f"EXTRA in rom/ (not in stages/): {k}")
        elif exp[k] != act[k]:
            errors.append(f"DRIFT between stages/ and rom/: {k}")

    manifest = os.path.join(args.root, "SHA256SUMS.txt")
    if not os.path.isfile(manifest):
        errors.append("MISSING SHA256SUMS.txt")
    else:
        seen = set()
        with open(manifest, "r", encoding="utf-8") as f:
            for line in f:
                line = line.strip()
                if not line:
                    continue
                digest, rel = line.split(None, 1)
                rel = rel.lstrip("./")
                seen.add(rel)
                if rel not in act:
                    errors.append(f"SHA256SUMS.txt refers to missing rom/ file: {rel}")
                elif sha256_bytes(act[rel]) != digest:
                    errors.append(f"SHA256 mismatch for rom/{rel}")
        for rel in sorted(set(act) - seen):
            errors.append(f"rom/{rel} missing from SHA256SUMS.txt")

    if args.show_elf_hashes:
        print("=== Native Prebuilt ELF SHA-256 ===")
        for rel in NATIVE_ELFS:
            p = os.path.join(args.root, rel)
            if os.path.isfile(p):
                with open(p, "rb") as f:
                    print(f"  {sha256_bytes(f.read())}  {rel}")

    if errors:
        for e in errors:
            print(f"ERROR: {e}", file=sys.stderr)
        return 1

    print(f"SYNC OK: {len(act)} files in rom/ match stages/ and SHA256SUMS.txt (0 drift)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
