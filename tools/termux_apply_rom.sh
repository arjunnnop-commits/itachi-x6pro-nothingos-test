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
STAGE_SPEC="1,2,3,4,5,6,7"
CAM_APK=""
SETTINGS_APK=""
APK_KS=""
APK_KS_PASS="pass:itachi123"
APK_KS_ALIAS="itachi"
APK_KS_KEY_PASS="pass:itachi123"

usage() {
    cat <<'EOF'
Usage:
  ./tools/termux_apply_rom.sh --rom-dir <extracted_rom_root> [options]
  OR specify partitions manually:
  ./tools/termux_apply_rom.sh --vendor <dir> --system <dir> --system-ext <dir> [--product <dir>] [--odm <dir>] [options]

Modular Stage Selection:
  --stage <list>                 Comma-separated stages: 1..7 or all (default: 1,2,3,4,5,6,7)
  --cam-apk <MiuiCamera.apk>     Patch, 16KB-align, and sign HyperOS MiuiCamera.apk into system_ext/priv-app/MiuiCamera
  --settings-apk <apk>           Optional NothingSettings.apk override (auto-detected under system_ext/priv-app/NothingSettings)
  --ks <keystore.jks>            Optional APK keystore (auto-generates ~/.itachi/itachi_cam.jks if omitted)
  --ks-pass <pass:...>           Keystore password (default: pass:itachi123)
  --ks-alias <alias>             Keystore alias (default: itachi)
  --ks-key-pass <pass:...>       Key password (default: pass:itachi123)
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
        --cam-apk) CAM_APK="${2:-}"; shift 2 ;;
        --settings-apk) SETTINGS_APK="${2:-}"; shift 2 ;;
        --ks) APK_KS="${2:-}"; shift 2 ;;
        --ks-pass) APK_KS_PASS="${2:-}"; shift 2 ;;
        --ks-alias) APK_KS_ALIAS="${2:-}"; shift 2 ;;
        --ks-key-pass) APK_KS_KEY_PASS="${2:-}"; shift 2 ;;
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
HAS_AOD_STAGE=0
HAS_CAM_STAGE=0
HAS_RAM_STAGE=0
IFS=',' read -ra RAW_STAGES <<< "$STAGE_SPEC"
for tok in "${RAW_STAGES[@]}"; do
    case "$tok" in
        1) STAGES+=(stage1_props_rro) ;;
        2) STAGES+=(stage2_selinux) ;;
        3) STAGES+=(stage3_fod_hal) ;;
        4) STAGES+=(stage4_sofod_aod); HAS_AOD_STAGE=1 ;;
        5) STAGES+=(stage5_wake_gestures); HAS_AOD_STAGE=1 ;;
        6) STAGES+=(stage6_camera); HAS_CAM_STAGE=1 ;;
        7) STAGES+=(stage7_ram_booster); HAS_RAM_STAGE=1 ;;
        all) STAGES+=(stage1_props_rro stage2_selinux stage3_fod_hal stage4_sofod_aod stage5_wake_gestures stage6_camera stage7_ram_booster); HAS_AOD_STAGE=1; HAS_CAM_STAGE=1; HAS_RAM_STAGE=1 ;;
        "") ;;
        *) echo "ERROR: Unknown stage '$tok' (valid: 1..7, all)"; exit 1 ;;
    esac
done

ensure_keystore() {
    if [[ -z "$APK_KS" ]]; then
        mkdir -p "$HOME/.itachi"
        APK_KS="$HOME/.itachi/itachi_cam.jks"
        if [[ ! -f "$APK_KS" ]]; then
            keytool -genkeypair -v -keystore "$APK_KS" -storepass "${APK_KS_PASS#pass:}" \
                -alias "$APK_KS_ALIAS" -keypass "${APK_KS_KEY_PASS#pass:}" \
                -keyalg RSA -keysize 2048 -validity 10000 \
                -dname "CN=Itachi, O=Itachi, C=IN" >/dev/null 2>&1
        fi
    fi
}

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

if [[ "$HAS_CAM_STAGE" -eq 1 ]]; then
    if [[ -z "$CAM_APK" ]]; then
        for cand in "$SYSTEM_EXT/priv-app/MiuiCamera/MiuiCamera.apk" "$SYSTEM_EXT/priv-app/NTCamera/MiuiCamera.apk"; do
            if [[ -f "$cand" ]]; then
                CAM_APK="$cand"
                break
            fi
        done
    fi
    if [[ -n "$CAM_APK" && -f "$CAM_APK" ]]; then
        NEED_CAM_PATCH=1
        if command -v python3 >/dev/null 2>&1; then
            if python3 -c "import sys,zipfile; d=zipfile.ZipFile(sys.argv[1]).read('classes2.dex'); sys.exit(0 if bytes.fromhex('390c07003482050001dc281b') in d[0x603228+0x120*2:0x603228+0x145*2] else 1)" "$CAM_APK" 2>/dev/null; then
                NEED_CAM_PATCH=0
            fi
        fi
        if [[ "$NEED_CAM_PATCH" -eq 0 ]]; then
            echo "  -> MiuiCamera.apk already patched; skipping re-patch"
            if [[ "$CAM_APK" != "$SYSTEM_EXT/priv-app/MiuiCamera/MiuiCamera.apk" ]]; then
                mkdir -p "$SYSTEM_EXT/priv-app/MiuiCamera"
                rm -rf "$SYSTEM_EXT/priv-app/MiuiCamera/oat" "$SYSTEM_EXT/priv-app/NTCamera"
                cp -f "$CAM_APK" "$SYSTEM_EXT/priv-app/MiuiCamera/MiuiCamera.apk"
            fi
        else
            echo "  -> Patching, 16KB-aligning & signing MiuiCamera.apk"
            if ! command -v python3 >/dev/null 2>&1 || ! command -v apksigner >/dev/null 2>&1; then
                echo "ERROR: python3 and apksigner are required to patch/sign MiuiCamera.apk."
                exit 1
            fi
            python3 "$ROOT/tools/patch_miuicamera.py" "$CAM_APK" "$WORKDIR/MiuiCamera_unsigned.apk"
            python3 "$ROOT/tools/zipalign_py.py" "$WORKDIR/MiuiCamera_unsigned.apk" "$WORKDIR/MiuiCamera_aligned.apk" 16384
            ensure_keystore
            apksigner sign --ks "$APK_KS" --ks-pass "$APK_KS_PASS" \
                --ks-key-alias "$APK_KS_ALIAS" --key-pass "$APK_KS_KEY_PASS" \
                --v1-signing-enabled true --v2-signing-enabled true --v3-signing-enabled true \
                --out "$WORKDIR/MiuiCamera_signed.apk" "$WORKDIR/MiuiCamera_aligned.apk"
            apksigner verify "$WORKDIR/MiuiCamera_signed.apk" >/dev/null
            mkdir -p "$SYSTEM_EXT/priv-app/MiuiCamera"
            rm -rf "$SYSTEM_EXT/priv-app/MiuiCamera/oat" "$SYSTEM_EXT/priv-app/NTCamera"
            cp -f "$WORKDIR/MiuiCamera_signed.apk" "$SYSTEM_EXT/priv-app/MiuiCamera/MiuiCamera.apk"
            echo "  -> Installed signed MiuiCamera.apk to $SYSTEM_EXT/priv-app/MiuiCamera/MiuiCamera.apk"
        fi
    elif [[ -f "$SYSTEM_EXT/priv-app/NTCamera/MiuiCamera.apk" ]]; then
        echo "  -> Moving $SYSTEM_EXT/priv-app/NTCamera -> MiuiCamera"
        mkdir -p "$SYSTEM_EXT/priv-app/MiuiCamera"
        mv -f "$SYSTEM_EXT/priv-app/NTCamera/MiuiCamera.apk" "$SYSTEM_EXT/priv-app/MiuiCamera/MiuiCamera.apk"
        rm -rf "$SYSTEM_EXT/priv-app/NTCamera" "$SYSTEM_EXT/priv-app/MiuiCamera/oat"
    fi
fi

SYS_ROOT="$SYSTEM"
[[ -d "$SYSTEM/system/etc" || -d "$SYSTEM/system/framework" ]] && SYS_ROOT="$SYSTEM/system"

if [[ "$HAS_RAM_STAGE" -eq 1 ]]; then
    if [[ -f "$VENDOR/etc/init/hw/init.mt6897.rc" && -e "$SYS_ROOT/bin/mmd_setup" ]]; then
        if grep -qE '^[[:space:]]+swapon_all[[:space:]]+/vendor/etc/fstab\.enableswap' "$VENDOR/etc/init/hw/init.mt6897.rc"; then
            sed -i -E 's|^([[:space:]]+)(swapon_all[[:space:]]+/vendor/etc/fstab\.enableswap)|\1# itachi Stage 7: let Android 17 mmd_setup own zram0 + writeback\n\1#\2|' "$VENDOR/etc/init/hw/init.mt6897.rc"
            echo "  -> Disabled legacy vendor swapon_all race in init.mt6897.rc"
        fi
    fi

    if [[ -z "$SETTINGS_APK" && -f "$SYSTEM_EXT/priv-app/NothingSettings/NothingSettings.apk" ]]; then
        SETTINGS_APK="$SYSTEM_EXT/priv-app/NothingSettings/NothingSettings.apk"
    fi
    if [[ -n "$SETTINGS_APK" && -f "$SETTINGS_APK" ]]; then
        if ! command -v python3 >/dev/null 2>&1; then
            echo "ERROR: python3 is required for Stage 7 RAM Booster patching."
            exit 1
        fi
        if python3 "$ROOT/tools/patch_nothingsettings.py" --check "$SETTINGS_APK" 2>/dev/null; then
            echo "  -> NothingSettings.apk RAM thresholds already patched; skipping"
            if [[ "$SETTINGS_APK" != "$SYSTEM_EXT/priv-app/NothingSettings/NothingSettings.apk" ]]; then
                mkdir -p "$SYSTEM_EXT/priv-app/NothingSettings"
                rm -rf "$SYSTEM_EXT/priv-app/NothingSettings/oat"
                cp -f "$SETTINGS_APK" "$SYSTEM_EXT/priv-app/NothingSettings/NothingSettings.apk"
            fi
        else
            if ! command -v apksigner >/dev/null 2>&1; then
                echo "ERROR: apksigner is required to re-sign NothingSettings.apk."
                exit 1
            fi
            echo "  -> Patching, 16KB-aligning & signing NothingSettings.apk (2/4/8 GB RAM Booster gates)"
            python3 "$ROOT/tools/patch_nothingsettings.py" "$SETTINGS_APK" "$WORKDIR/NothingSettings_unsigned.apk"
            python3 "$ROOT/tools/zipalign_py.py" "$WORKDIR/NothingSettings_unsigned.apk" "$WORKDIR/NothingSettings_aligned.apk" 16384
            ensure_keystore
            apksigner sign --ks "$APK_KS" --ks-pass "$APK_KS_PASS" \
                --ks-key-alias "$APK_KS_ALIAS" --key-pass "$APK_KS_KEY_PASS" \
                --v1-signing-enabled true --v2-signing-enabled true --v3-signing-enabled true \
                --out "$WORKDIR/NothingSettings_signed.apk" "$WORKDIR/NothingSettings_aligned.apk"
            apksigner verify "$WORKDIR/NothingSettings_signed.apk" >/dev/null
            mkdir -p "$SYSTEM_EXT/priv-app/NothingSettings"
            rm -rf "$SYSTEM_EXT/priv-app/NothingSettings/oat"
            cp -f "$WORKDIR/NothingSettings_signed.apk" "$SYSTEM_EXT/priv-app/NothingSettings/NothingSettings.apk"
            SETTINGS_APK="$SYSTEM_EXT/priv-app/NothingSettings/NothingSettings.apk"
        fi

        if [[ -f "$SYSTEM_EXT/etc/selinux/system_ext_mac_permissions.xml" ]]; then
            python3 "$ROOT/tools/patch_services_sig.py" patch-mac "$SETTINGS_APK" "$SYSTEM_EXT/etc/selinux/system_ext_mac_permissions.xml"
        fi
    fi
fi

# Stage 4/5: Patch NothingSystemUI.apk so AOD-off single-tap shows FOD icon without waking lockscreen
SYSUI_APK="$SYSTEM_EXT/priv-app/NothingSystemUI/NothingSystemUI.apk"
if [[ "$HAS_AOD_STAGE" -eq 1 && -f "$SYSUI_APK" ]]; then
    if python3 "$ROOT/tools/patch_nothingsystemui.py" --check "$SYSUI_APK" 2>/dev/null; then
        echo "  -> NothingSystemUI.apk already patched; skipping"
    else
        if ! command -v apksigner >/dev/null 2>&1; then
            echo "ERROR: apksigner is required to re-sign NothingSystemUI.apk."
            exit 1
        fi
        echo "  -> Patching, 16KB-aligning & signing NothingSystemUI.apk (AOD-off single-tap FOD)"
        python3 "$ROOT/tools/patch_nothingsystemui.py" "$SYSUI_APK" "$WORKDIR/NothingSystemUI_unsigned.apk"
        python3 "$ROOT/tools/zipalign_py.py" "$WORKDIR/NothingSystemUI_unsigned.apk" "$WORKDIR/NothingSystemUI_aligned.apk" 16384
        ensure_keystore
        apksigner sign --ks "$APK_KS" --ks-pass "$APK_KS_PASS" \
            --ks-key-alias "$APK_KS_ALIAS" --key-pass "$APK_KS_KEY_PASS" \
            --v1-signing-enabled true --v2-signing-enabled true --v3-signing-enabled true \
            --out "$WORKDIR/NothingSystemUI_signed.apk" "$WORKDIR/NothingSystemUI_aligned.apk"
        apksigner verify "$WORKDIR/NothingSystemUI_signed.apk" >/dev/null
        rm -rf "$SYSTEM_EXT/priv-app/NothingSystemUI/oat"
        cp -f "$WORKDIR/NothingSystemUI_signed.apk" "$SYSUI_APK"
        echo "  -> Installed signed NothingSystemUI.apk to $SYSUI_APK"
    fi
    if [[ -f "$SYSTEM_EXT/etc/selinux/system_ext_mac_permissions.xml" ]]; then
        python3 "$ROOT/tools/patch_services_sig.py" patch-mac "$SYSUI_APK" "$SYSTEM_EXT/etc/selinux/system_ext_mac_permissions.xml" --pkg com.android.systemui --seinfo platform
    fi
fi

SERVICES_JAR="$SYS_ROOT/framework/services.jar"
if [[ -f "$SERVICES_JAR" ]] && { [[ -n "${SETTINGS_APK:-}" && -f "${SETTINGS_APK:-}" ]] || [[ -f "$SYSUI_APK" ]]; }; then
    if python3 "$ROOT/tools/patch_services_sig.py" check-patched "$SERVICES_JAR" 2>/dev/null; then
        echo "  -> services.jar verifySignatures already patched; skipping"
    else
        echo "  -> Patching services.jar verifySignatures (scoped to com.android.settings & com.android.systemui)"
        python3 "$ROOT/tools/patch_services_sig.py" patch "$SERVICES_JAR" "$WORKDIR/services_patched.jar"
        cp -f "$WORKDIR/services_patched.jar" "$SERVICES_JAR"
        rm -f "$SYS_ROOT/framework/oat/arm64/services.art"* \
              "$SYS_ROOT/framework/oat/arm64/services.odex"* \
              "$SYS_ROOT/framework/oat/arm64/services.vdex"*
    fi
fi

echo "=== [3/4] Removing Glyph Bloat & Fixing Permissions ==="
for glyph_dir in \
    "$SYSTEM_EXT/priv-app/NothingGlyph" \
    "$SYSTEM_EXT/app/NothingGlyph" \
    "$SYSTEM_EXT/priv-app/GlyphNotification" \
    "$SYSTEM_EXT/app/GlyphNotification"; do
    [[ -d "$glyph_dir" ]] && rm -rf "$glyph_dir" && echo "  -> Removed $glyph_dir"
done
for glyph_ovl in \
    "$PRODUCT/overlay/ExtraDark_NothingGlyphOverlay.apk" \
    "$SYSTEM_EXT/overlay/ExtraDark_NothingGlyphOverlay.apk"; do
    [[ -f "$glyph_ovl" ]] && rm -f "$glyph_ovl" && echo "  -> Removed $glyph_ovl"
done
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
    "$SYSTEM_EXT/etc/init/system_ext.itachi.sensors.rc" \
    "$SYSTEM_EXT/etc/init/system_ext.itachi.zram.rc" \
    "$SYSTEM_EXT/etc/permissions/privapp-permissions-itachi-miuicamera.xml" \
    "$SYSTEM_EXT/etc/selinux/system_ext_mac_permissions.xml" \
    "$SYSTEM_EXT/priv-app/MiuiCamera/MiuiCamera.apk" \
    "$SYSTEM_EXT/priv-app/NothingSettings/NothingSettings.apk" \
    "$SYS_ROOT/framework/services.jar" \
    "$SYSTEM_EXT/overlay/ItachiX6ProFrameworkOverlay.apk" \
    "$SYSTEM_EXT/overlay/ItachiX6ProSystemUIOverlay.apk" \
    "$SYSTEM_EXT/overlay/ItachiX6ProSettingsOverlay.apk"; do
    [[ -f "$f" ]] && chmod 0644 "$f"
done

echo "=== [4/4] Compiling Nothing OS SELinux precompiled_sepolicy ==="
if [[ "$SKIP_SEPOLICY" -eq 0 && -f "$VENDOR/etc/selinux/precompiled_sepolicy" ]]; then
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

        if "${SECILC_ENV_PREFIX[@]}" "$SECILC_BIN" -M true -G -m -N -c 30 -f /dev/null "${CIL_FILES[@]}" -o "$WORKDIR/precompiled_sepolicy.new"; then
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
