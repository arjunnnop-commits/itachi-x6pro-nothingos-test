#!/usr/bin/env bash
# termux_apply_rom.sh — One-shot Termux/Linux Nothing OS 5.0 ROM baker for duchamp
# Applies Nothing OS props, RRO, SELinux policy/contexts, FOD/Vibrator HALs, AOD, and wake gestures.
# Author: @yooitachiijod
# License: Apache-2.0
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

ROM_DIR=""
VENDOR=""
SYSTEM=""
SYSTEM_EXT=""
PRODUCT=""
ODM=""
LIC_KEY=""
SKIP_SEPOLICY=0
CHECK_ONLY=0
STAGE_SPEC="1,2,3,4,5"

usage() {
    cat <<'EOF'
Usage:
  ./tools/termux_apply_rom.sh --rom-dir <extracted_rom_root> [options]
  OR specify partitions manually:
  ./tools/termux_apply_rom.sh --vendor <dir> --system <dir> --system-ext <dir> [--product <dir>] [--odm <dir>] [options]

Modular Stage Selection:
  --stage <list>                 Comma-separated stages: 1,2,3,4,5 or all (default: 1,2,3,4,5)
  --lic-key <itachi_signing_key.bin>  Optional 64-byte Ed25519 key for itachi.lic v2
  --skip-sepolicy                Skip recompiling vendor/etc/selinux/precompiled_sepolicy
  --check                        Verify tools & partition paths without modifying files
  -h, --help                     Show this help
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --rom-dir) ROM_DIR="${2:-}"; shift 2 ;;
        --vendor) VENDOR="${2:-}"; shift 2 ;;
        --system) SYSTEM="${2:-}"; shift 2 ;;
        --system-ext) SYSTEM_EXT="${2:-}"; shift 2 ;;
        --product) PRODUCT="${2:-}"; shift 2 ;;
        --odm) ODM="${2:-}"; shift 2 ;;
        --lic-key) LIC_KEY="${2:-}"; shift 2 ;;
        --stage) STAGE_SPEC="${2:-}"; shift 2 ;;
        --skip-sepolicy) SKIP_SEPOLICY=1; shift 1 ;;
        --check) CHECK_ONLY=1; shift 1 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Unknown option: $1"; usage; exit 1 ;;
    esac
done

if [[ -n "$ROM_DIR" ]]; then
    [[ -d "$ROM_DIR" ]] || { echo "ERROR: --rom-dir not found: $ROM_DIR"; exit 1; }
    [[ -z "$VENDOR" && -d "$ROM_DIR/vendor" ]] && VENDOR="$ROM_DIR/vendor"
    [[ -z "$ODM" && -d "$ROM_DIR/odm" ]] && ODM="$ROM_DIR/odm"
    [[ -z "$PRODUCT" && -d "$ROM_DIR/product" ]] && PRODUCT="$ROM_DIR/product"
    if [[ -z "$SYSTEM" ]]; then
        if [[ -d "$ROM_DIR/system" ]]; then
            SYSTEM="$ROM_DIR/system"
        fi
    fi
    if [[ -z "$SYSTEM_EXT" ]]; then
        for cand in "$ROM_DIR/system_ext" "$ROM_DIR/system/system_ext" "$ROM_DIR/system/system/system_ext"; do
            if [[ -d "$cand" ]]; then
                SYSTEM_EXT="$cand"
                break
            fi
        done
    fi
fi

if [[ -z "$LIC_KEY" ]]; then
    for cand in "$ROOT/itachi_signing_key.bin" "$ROOT/../itachi_signing_key.bin" "$HOME/itachi_signing_key.bin" "/sdcard/itachi_signing_key.bin"; do
        if [[ -f "$cand" ]]; then
            LIC_KEY="$cand"
            break
        fi
    done
fi

echo "=== [1/4] Checking Host/Termux Requirements ==="
SECILC_BIN=""
SECILC_ENV_PREFIX=()
if command -v secilc >/dev/null 2>&1; then
    SECILC_BIN="$(command -v secilc)"
elif [[ -x /system/bin/secilc ]]; then
    SECILC_BIN="/system/bin/secilc"
    SECILC_ENV_PREFIX=(env -u LD_PRELOAD -u LD_LIBRARY_PATH)
fi
echo "  VENDOR     : ${VENDOR:-<unset>}"
echo "  SYSTEM     : ${SYSTEM:-<unset>}"
echo "  SYSTEM_EXT : ${SYSTEM_EXT:-<unset>}"
echo "  PRODUCT    : ${PRODUCT:-<unset>}"
echo "  ODM        : ${ODM:-<unset>}"
echo "  secilc     : ${SECILC_BIN:-NOT FOUND}"

if [[ -z "$VENDOR" || -z "$SYSTEM" || -z "$SYSTEM_EXT" ]]; then
    echo "ERROR: --vendor, --system, and --system-ext (or --rom-dir) are required."
    exit 1
fi
[[ -d "$VENDOR" && -d "$SYSTEM" && -d "$SYSTEM_EXT" ]] || { echo "ERROR: Partition dirs missing."; exit 1; }

if [[ "$CHECK_ONLY" -eq 1 ]]; then
    echo "=== Preflight check OK ==="
    exit 0
fi

WORKDIR="${HOME}/.cache/itachi_nos_work"
rm -rf "$WORKDIR"
mkdir -p "$WORKDIR"
trap 'rm -rf "$WORKDIR"' EXIT

append_unique() {
    local src="$1" dst="$2"
    [[ -f "$src" ]] || return 0
    mkdir -p "$(dirname "$dst")"
    [[ -f "$dst" ]] || touch "$dst"
    while IFS= read -r line || [[ -n "$line" ]]; do
        line="${line%$'\r'}"
        [[ -z "$line" || "$line" =~ ^# ]] && continue
        grep -qxF "$line" "$dst" || echo "$line" >> "$dst"
    done < "$src"
}

copy_tree_safe() {
    local src="$1" dst="$2"
    [[ -d "$src" ]] || return 0
    mkdir -p "$dst"
    cp -rf "$src/." "$dst/"
}

echo "=== [2/4] Baking Selected Nothing OS 5.0 Stages ==="
STAGES=()
IFS=',' read -ra RAW_STAGES <<< "$STAGE_SPEC"
for tok in "${RAW_STAGES[@]}"; do
    case "$tok" in
        1) STAGES+=(stage1_props_rro) ;;
        2) STAGES+=(stage2_selinux) ;;
        3) STAGES+=(stage3_fod_hal) ;;
        4) STAGES+=(stage4_sofod_aod) ;;
        5) STAGES+=(stage5_wake_gestures) ;;
        all) STAGES+=(stage1_props_rro stage2_selinux stage3_fod_hal stage4_sofod_aod stage5_wake_gestures) ;;
        "") ;;
        *) echo "ERROR: Unknown stage '$tok' (valid: 1..5, all)"; exit 1 ;;
    esac
done

for s in "${STAGES[@]}"; do
    sdir="$ROOT/stages/$s"
    echo "  -> Applying $s"
    if [[ -d "$sdir/system" && -f "$sdir/system/build.prop.append" ]]; then
        for bp in "$SYSTEM/build.prop" "$SYSTEM/system/build.prop"; do
            [[ -f "$bp" ]] && append_unique "$sdir/system/build.prop.append" "$bp"
        done
    fi

    if [[ -d "$sdir/system_ext" ]]; then
        for sub in bin etc lib64 overlay; do
            copy_tree_safe "$sdir/system_ext/$sub" "$SYSTEM_EXT/$sub"
        done
        if [[ -f "$sdir/system_ext/etc/selinux/itachi_system_ext_file_contexts" ]]; then
            append_unique "$sdir/system_ext/etc/selinux/itachi_system_ext_file_contexts" \
                "$SYSTEM_EXT/etc/selinux/system_ext_file_contexts"
        fi
    fi

    if [[ -d "$sdir/vendor" ]]; then
        if [[ -f "$sdir/vendor/build.prop.append" ]]; then
            for vbp in "$VENDOR/build.prop" "$VENDOR/etc/build.prop"; do
                [[ -f "$vbp" ]] && append_unique "$sdir/vendor/build.prop.append" "$vbp"
            done
        fi
        for sub in bin lib64 etc usr; do
            copy_tree_safe "$sdir/vendor/$sub" "$VENDOR/$sub"
        done
        append_unique "$sdir/vendor/etc/selinux/itachi_file_contexts" "$VENDOR/etc/selinux/vendor_file_contexts"
        append_unique "$sdir/vendor/etc/selinux/itachi_service_contexts" "$VENDOR/etc/selinux/vendor_service_contexts"
        append_unique "$sdir/vendor/etc/selinux/itachi_property_contexts" "$VENDOR/etc/selinux/vendor_property_contexts"
    fi

    if [[ -d "$sdir/odm" && -n "$ODM" && -d "$ODM" ]]; then
        copy_tree_safe "$sdir/odm" "$ODM"
    fi
done

echo "=== [3/4] Fixing Permissions ==="
for b in \
    "$VENDOR/bin/hw/itachi-fod" \
    "$VENDOR/bin/hw/itachi-aod" \
    "$VENDOR/bin/hw/itachi-vibrator" \
    "$SYSTEM_EXT/bin/itachi-sensors"; do
    [[ -f "$b" ]] && chmod 0755 "$b"
done
for f in \
    "$VENDOR/lib64/libitachi_face_shim.so" \
    "$VENDOR/lib64/libitachi_fp_shim.so" \
    "$VENDOR/etc/itachi.lic" \
    "$VENDOR/usr/keylayout/goodix_ts.kl" \
    "$VENDOR/usr/keylayout/itachi-fod-wake.kl" \
    "$SYSTEM_EXT/overlay/ItachiX6ProFrameworkOverlay.apk"; do
    [[ -f "$f" ]] && chmod 0644 "$f"
done

echo "=== [4/4] Compiling Nothing OS SELinux precompiled_sepolicy ==="
if [[ "$SKIP_SEPOLICY" -eq 0 && -f "$VENDOR/etc/selinux/precompiled_sepolicy" ]]; then
    SYS_ROOT="$SYSTEM"
    [[ -d "$SYSTEM/system/etc/selinux" ]] && SYS_ROOT="$SYSTEM/system"
    PLAT_VER="$(cat "$VENDOR/etc/selinux/plat_sepolicy_vers.txt" 2>/dev/null || echo 34.0)"
    if [[ -n "$SECILC_BIN" && -f "$SYS_ROOT/etc/selinux/plat_sepolicy.cil" ]]; then
        CIL_FILES=(
            "$SYS_ROOT/etc/selinux/plat_sepolicy.cil"
            "$SYS_ROOT/etc/selinux/mapping/$PLAT_VER.cil"
        )
        [[ -f "$SYS_ROOT/etc/selinux/mapping/$PLAT_VER.compat.cil" ]] && CIL_FILES+=("$SYS_ROOT/etc/selinux/mapping/$PLAT_VER.compat.cil")
        [[ -f "$SYSTEM_EXT/etc/selinux/system_ext_sepolicy.cil" ]] && CIL_FILES+=("$SYSTEM_EXT/etc/selinux/system_ext_sepolicy.cil")
        [[ -f "$SYSTEM_EXT/etc/selinux/mapping/$PLAT_VER.cil" ]] && CIL_FILES+=("$SYSTEM_EXT/etc/selinux/mapping/$PLAT_VER.cil")
        [[ -f "$SYSTEM_EXT/etc/selinux/mapping/$PLAT_VER.compat.cil" ]] && CIL_FILES+=("$SYSTEM_EXT/etc/selinux/mapping/$PLAT_VER.compat.cil")
        if [[ -n "$PRODUCT" ]]; then
            [[ -f "$PRODUCT/etc/selinux/product_sepolicy.cil" ]] && CIL_FILES+=("$PRODUCT/etc/selinux/product_sepolicy.cil")
            [[ -f "$PRODUCT/etc/selinux/mapping/$PLAT_VER.cil" ]] && CIL_FILES+=("$PRODUCT/etc/selinux/mapping/$PLAT_VER.cil")
        fi
        for f in "$VENDOR/etc/selinux/plat_pub_versioned.cil" "$VENDOR/etc/selinux/vendor_sepolicy.cil" "$VENDOR/etc/selinux/itachi.cil"; do
            [[ -f "$f" ]] && CIL_FILES+=("$f")
        done
        [[ -n "$ODM" && -f "$ODM/etc/selinux/odm_sepolicy.cil" ]] && CIL_FILES+=("$ODM/etc/selinux/odm_sepolicy.cil")

        if "${SECILC_ENV_PREFIX[@]}" "$SECILC_BIN" -M true -G -m -N -c 30 "${CIL_FILES[@]}" -o "$WORKDIR/precompiled_sepolicy.new"; then
            cp -f "$WORKDIR/precompiled_sepolicy.new" "$VENDOR/etc/selinux/precompiled_sepolicy"
            chmod 0644 "$VENDOR/etc/selinux/precompiled_sepolicy"
            echo "  -> precompiled_sepolicy updated OK ($PLAT_VER)"
        else
            echo "  WARN: secilc failed; kept original precompiled_sepolicy"
        fi
    else
        echo "  WARN: secilc or plat_sepolicy.cil not found; skipped precompiled_sepolicy"
    fi
fi

echo "=== NOTHING OS 5.0 ROM BAKE COMPLETE ==="
