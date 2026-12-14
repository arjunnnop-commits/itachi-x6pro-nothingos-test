#!/usr/bin/env bash
# apply_miuicamera.sh — Optional standalone HyperOS MiuiCamera patcher/installer for duchamp Nothing OS 5.0
# Kept completely separate from the core ROM bake (termux_apply_rom.sh) so GCam users stay on clean stock camera stack.
# Author: @yooitachiijod
# License: Apache-2.0
set -euo pipefail

CAM_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$CAM_DIR/../.." && pwd)"

ROM_DIR=""
VENDOR=""
SYSTEM=""
SYSTEM_EXT=""
ODM=""
CAM_APK=""
APK_KS=""
APK_KS_PASS="pass:itachi123"
APK_KS_ALIAS="itachi"
APK_KS_KEY_PASS="pass:itachi123"

usage() {
    cat <<'EOF'
Usage:
  ./optional/miuicamera/apply_miuicamera.sh --rom-dir <extracted_rom_root> [--cam-apk <MiuiCamera.apk>]
  OR:
  ./optional/miuicamera/apply_miuicamera.sh --vendor <dir> --system <dir> --system-ext <dir> [--odm <dir>] [--cam-apk <MiuiCamera.apk>]

Applies ONLY the optional HyperOS MiuiCamera overlay & binary/APK patches:
  - overlay/ (cameraserver 64MP fix, privapp-permissions, file_contexts, vendor camera props)
  - patch_miuicamera.py (DEX fixes: orientation, NV12/NV21 color, flash QuickView, Front Portrait preview, switchToOffline, Leica/60fps, 16MP selfie)
  - patch_awb_core.py (vendor/lib64/mt6897/lib3a.awb.core.so Selfie Torch SIGSEGV fix)
  - patch_frontbokeh_json.py (odm/etc/camera/xiaomi/frontbokehsnapshot.json 1-sink bokeh fix)
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --rom-dir) ROM_DIR="${2:-}"; shift 2 ;;
        --vendor) VENDOR="${2:-}"; shift 2 ;;
        --system) SYSTEM="${2:-}"; shift 2 ;;
        --system-ext) SYSTEM_EXT="${2:-}"; shift 2 ;;
        --odm) ODM="${2:-}"; shift 2 ;;
        --cam-apk) CAM_APK="${2:-}"; shift 2 ;;
        --ks) APK_KS="${2:-}"; shift 2 ;;
        --ks-pass) APK_KS_PASS="${2:-}"; shift 2 ;;
        --ks-alias) APK_KS_ALIAS="${2:-}"; shift 2 ;;
        --ks-key-pass) APK_KS_KEY_PASS="${2:-}"; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Unknown option: $1"; usage; exit 1 ;;
    esac
done

if [[ -n "$ROM_DIR" ]]; then
    [[ -d "$ROM_DIR" ]] || { echo "ERROR: --rom-dir not found: $ROM_DIR"; exit 1; }
    [[ -z "$VENDOR" && -d "$ROM_DIR/vendor" ]] && VENDOR="$ROM_DIR/vendor"
    [[ -z "$ODM" && -d "$ROM_DIR/odm" ]] && ODM="$ROM_DIR/odm"
    [[ -z "$SYSTEM" && -d "$ROM_DIR/system" ]] && SYSTEM="$ROM_DIR/system"
    if [[ -z "$SYSTEM_EXT" ]]; then
        for cand in "$ROM_DIR/system_ext" "$ROM_DIR/system/system_ext" "$ROM_DIR/system/system/system_ext"; do
            [[ -d "$cand" ]] && { SYSTEM_EXT="$cand"; break; }
        done
    fi
fi

if [[ -z "$VENDOR" || -z "$SYSTEM" || -z "$SYSTEM_EXT" ]]; then
    echo "ERROR: --vendor, --system, and --system-ext (or --rom-dir) are required."
    exit 1
fi

WORKDIR="${HOME}/.cache/itachi_miuicamera_work"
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

echo "=== Applying Optional MiuiCamera Overlay ==="
OVL="$CAM_DIR/overlay"
SYS_ROOT="$SYSTEM"
[[ -d "$SYSTEM/system/bin" ]] && SYS_ROOT="$SYSTEM/system"

if [[ -f "$OVL/system/bin/cameraserver" ]]; then
    mkdir -p "$SYS_ROOT/bin"
    cp -f "$OVL/system/bin/cameraserver" "$SYS_ROOT/bin/cameraserver"
    chmod 0755 "$SYS_ROOT/bin/cameraserver"
    echo "  -> Installed patched cameraserver"
fi

if [[ -d "$OVL/system_ext/etc/permissions" ]]; then
    mkdir -p "$SYSTEM_EXT/etc/permissions"
    cp -rf "$OVL/system_ext/etc/permissions/." "$SYSTEM_EXT/etc/permissions/"
    chmod 0644 "$SYSTEM_EXT/etc/permissions/privapp-permissions-itachi-miuicamera.xml"
fi

if [[ -f "$OVL/system_ext/etc/selinux/itachi_system_ext_file_contexts" ]]; then
    append_unique "$OVL/system_ext/etc/selinux/itachi_system_ext_file_contexts" \
        "$SYSTEM_EXT/etc/selinux/system_ext_file_contexts"
fi

if [[ -f "$OVL/vendor/build.prop.append" ]]; then
    for vbp in "$VENDOR/build.prop" "$VENDOR/etc/build.prop"; do
        [[ -f "$vbp" ]] && append_unique "$OVL/vendor/build.prop.append" "$vbp"
    done
fi

if [[ -z "$CAM_APK" ]]; then
    for cand in "$SYSTEM_EXT/priv-app/MiuiCamera/MiuiCamera.apk" "$SYSTEM_EXT/priv-app/NTCamera/MiuiCamera.apk"; do
        [[ -f "$cand" ]] && { CAM_APK="$cand"; break; }
    done
fi

if [[ -n "$CAM_APK" && -f "$CAM_APK" ]]; then
    NEED_CAM_PATCH=1
    if command -v python3 >/dev/null 2>&1; then
        if python3 -c "import sys,zipfile; d=zipfile.ZipFile(sys.argv[1]).read('classes2.dex'); ok=(bytes.fromhex('35820400120c281d380c0300281a080d260054ddaba3') in d[0x603228+0x124*2:0x603228+0x145*2] and bytes.fromhex('52dc360f280d') in d[0x603228+0x134*2:0x603228+0x145*2] and d[0x606778+16+0x15*2:0x606778+16+0x17*2]==bytes.fromhex('5c0b52a3') and d[0x29f61c+16+0x14*2:0x29f61c+16+0x16*2]==bytes.fromhex('2900c700') and d[0x3a9f0c+16:0x3a9f0c+16+10]==bytes.fromhex('5250c635140103900000')); sys.exit(0 if ok else 1)" "$CAM_APK" 2>/dev/null; then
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
        python3 "$CAM_DIR/patch_miuicamera.py" "$CAM_APK" "$WORKDIR/MiuiCamera_unsigned.apk"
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
        chmod 0644 "$SYSTEM_EXT/priv-app/MiuiCamera/MiuiCamera.apk"
        echo "  -> Installed signed MiuiCamera.apk"
    fi
fi

if [[ -f "$VENDOR/lib64/mt6897/lib3a.awb.core.so" ]] && command -v python3 >/dev/null 2>&1; then
    if python3 "$CAM_DIR/patch_awb_core.py" --check "$VENDOR/lib64/mt6897/lib3a.awb.core.so" 2>/dev/null; then
        echo "  -> lib3a.awb.core.so already patched; skipping"
    else
        python3 "$CAM_DIR/patch_awb_core.py" "$VENDOR/lib64/mt6897/lib3a.awb.core.so"
        chmod 0644 "$VENDOR/lib64/mt6897/lib3a.awb.core.so"
    fi
fi

if [[ -n "$ODM" && -f "$ODM/etc/camera/xiaomi/frontbokehsnapshot.json" ]] && command -v python3 >/dev/null 2>&1; then
    if python3 "$CAM_DIR/patch_frontbokeh_json.py" --check "$ODM/etc/camera/xiaomi/frontbokehsnapshot.json" 2>/dev/null; then
        echo "  -> frontbokehsnapshot.json already patched; skipping"
    else
        python3 "$CAM_DIR/patch_frontbokeh_json.py" "$ODM/etc/camera/xiaomi/frontbokehsnapshot.json"
        chmod 0644 "$ODM/etc/camera/xiaomi/frontbokehsnapshot.json"
    fi
fi

echo "=== OPTIONAL MIUICAMERA PATCHES COMPLETE ==="
