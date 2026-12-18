#!/usr/bin/env bash
# termux_apply_rom.sh — One-shot Termux/Linux Nothing OS 5.0 ROM baker for duchamp
# Applies Nothing OS props, RRO, SELinux policy/contexts, FOD/Vibrator HALs, AOD, and wake gestures.
# Author: @yooitachiijod
# License: Apache-2.0
set -euo pipefail
umask 0022

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

ROM_DIR=""
VENDOR=""
SYSTEM=""
SYSTEM_EXT=""
PRODUCT=""
ODM=""
SKIP_SEPOLICY=0
CHECK_ONLY=0
DO_BACKUP=0
DO_RESTORE=0
BACKUP_DIR=""
STAGE_SPEC="1,2,3,4,5,7"
CAM_APK=""
WITH_MIUICAMERA=0
PATCH_SYSUI=1
SIGN_SYSUI=0
SETTINGS_APK=""
APK_KS=""
APK_KS_PASS="${ITACHI_KS_PASS:-pass:itachi123}"
APK_KS_ALIAS="${ITACHI_KS_ALIAS:-itachi}"
APK_KS_KEY_PASS="${ITACHI_KS_KEY_PASS:-$APK_KS_PASS}"

APPLIED_COUNT=0
SKIPPED_COUNT=0
WARN_COUNT=0

usage() {
    cat <<'EOF'
Usage:
  ./tools/termux_apply_rom.sh --rom-dir <extracted_rom_root> [options]
  OR specify partitions manually:
  ./tools/termux_apply_rom.sh --vendor <dir> --system <dir> --system-ext <dir> [--product <dir>] [--odm <dir>] [options]

Modular Stage Selection:
  --stage <list>                 Comma-separated core stages: 1,2,3,4,5,7 or all (default: 1,2,3,4,5,7; MiuiCamera excluded)
  --with-miuicamera              Opt-in: also run optional/miuicamera/apply_miuicamera.sh (not included by default; for GCam keep omitted)
  --patch-sysui                  Patch NothingSystemUI.apk in-place WITHOUT re-signing (enabled by default for Stage 4/5)
  --skip-sysui                   Skip patching NothingSystemUI.apk completely
  --sign-sysui                   Opt-in: re-sign NothingSystemUI.apk with apksigner instead of preserving original signature
  --cam-apk <MiuiCamera.apk>     Optional MiuiCamera.apk path (used only with --with-miuicamera)
  --settings-apk <apk>           Optional NothingSettings.apk override (auto-detected under system_ext/priv-app/NothingSettings)
  --ks <keystore.jks>            Optional APK keystore (auto-generates ~/.itachi/itachi_cam.jks if omitted)
  --ks-pass <pass:...>           Keystore password (env: ITACHI_KS_PASS, default: pass:itachi123)
  --ks-alias <alias>             Keystore alias (env: ITACHI_KS_ALIAS, default: itachi)
  --ks-key-pass <pass:...>       Key password (env: ITACHI_KS_KEY_PASS, defaults to --ks-pass)
  --backup                       Save original copies of modified files before editing
  --backup-dir <dir>             Custom backup directory (default: ~/.itachi/backups/<rom_id>)
  --restore                      Restore modified files from backup (undo apply)
  --skip-sepolicy                Skip recompiling vendor/etc/selinux/precompiled_sepolicy
  --check                        Verify required tools & partition paths without modifying files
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
        --stage) STAGE_SPEC="${2:-}"; shift 2 ;;
        --with-miuicamera) WITH_MIUICAMERA=1; shift 1 ;;
        --patch-sysui) PATCH_SYSUI=1; shift 1 ;;
        --skip-sysui) PATCH_SYSUI=0; shift 1 ;;
        --sign-sysui) PATCH_SYSUI=1; SIGN_SYSUI=1; shift 1 ;;
        --cam-apk) CAM_APK="${2:-}"; shift 2 ;;
        --settings-apk) SETTINGS_APK="${2:-}"; shift 2 ;;
        --ks) APK_KS="${2:-}"; shift 2 ;;
        --ks-pass) APK_KS_PASS="${2:-}"; shift 2 ;;
        --ks-alias) APK_KS_ALIAS="${2:-}"; shift 2 ;;
        --ks-key-pass) APK_KS_KEY_PASS="${2:-}"; shift 2 ;;
        --backup) DO_BACKUP=1; shift 1 ;;
        --backup-dir) BACKUP_DIR="${2:-}"; shift 2 ;;
        --restore) DO_RESTORE=1; shift 1 ;;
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
    if [[ -z "$SYSTEM" && -d "$ROM_DIR/system" ]]; then
        SYSTEM="$ROM_DIR/system"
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

# Compute default backup path bound to target ROM path
if [[ -z "$BACKUP_DIR" ]]; then
    BACKUP_TAG_SRC="${ROM_DIR:-${VENDOR}_${SYSTEM}}"
    if command -v sha256sum >/dev/null 2>&1; then
        BACKUP_ID="$(printf '%s' "$BACKUP_TAG_SRC" | sha256sum | cut -c1-12)"
    elif command -v cksum >/dev/null 2>&1; then
        BACKUP_ID="$(printf '%s' "$BACKUP_TAG_SRC" | cksum | awk '{print $1}')"
    else
        BACKUP_ID="default"
    fi
    BACKUP_DIR="${ITACHI_BACKUP_ROOT:-$HOME/.itachi/backups}/rom_${BACKUP_ID}"
fi

if [[ "$DO_RESTORE" -eq 1 ]]; then
    echo "=== Restoring ROM from Backup ($BACKUP_DIR) ==="
    if [[ ! -f "$BACKUP_DIR/manifest.txt" ]]; then
        echo "ERROR: No backup manifest found at $BACKUP_DIR/manifest.txt"
        echo "Hint : Run with --backup first, or pass --backup-dir <path>."
        exit 3
    fi
    restored=0
    removed=0
    while IFS=$'\t' read -r action part rel; do
        [[ -z "$action" ]] && continue
        case "$part" in
            vendor) base="$VENDOR" ;;
            system) base="$SYSTEM" ;;
            system_ext) base="$SYSTEM_EXT" ;;
            product) base="$PRODUCT" ;;
            odm) base="$ODM" ;;
            *) continue ;;
        esac
        [[ -n "$base" ]] || continue
        target="$base/$rel"
        bfile="$BACKUP_DIR/files/$part/$rel"
        if [[ "$action" == "M" && -f "$bfile" ]]; then
            mkdir -p "$(dirname "$target")"
            cp -pf "$bfile" "$target"
            restored=$((restored + 1))
        elif [[ "$action" == "A" ]]; then
            if [[ -e "$target" ]]; then
                rm -f "$target"
                removed=$((removed + 1))
            fi
        fi
    done < "$BACKUP_DIR/manifest.txt"
    echo "=== Restore Complete: $restored file(s) restored, $removed added file(s) removed ==="
    exit 0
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

PYTHON_BIN="$(command -v python3 || true)"
APKSIGNER_BIN="$(command -v apksigner || true)"
KEYTOOL_BIN="$(command -v keytool || true)"

echo "  VENDOR     : ${VENDOR:-<unset>}"
echo "  SYSTEM     : ${SYSTEM:-<unset>}"
echo "  SYSTEM_EXT : ${SYSTEM_EXT:-<unset>}"
echo "  PRODUCT    : ${PRODUCT:-<unset>}"
echo "  ODM        : ${ODM:-<unset>}"
echo "  python3    : ${PYTHON_BIN:-NOT FOUND}"
echo "  keytool    : ${KEYTOOL_BIN:-NOT FOUND}"
echo "  apksigner  : ${APKSIGNER_BIN:-NOT FOUND}"
echo "  secilc     : ${SECILC_BIN:-NOT FOUND}"

if [[ -z "$VENDOR" || -z "$SYSTEM" || -z "$SYSTEM_EXT" ]]; then
    echo "ERROR: --vendor, --system, and --system-ext (or --rom-dir) are required."
    exit 1
fi
[[ -d "$VENDOR" && -d "$SYSTEM" && -d "$SYSTEM_EXT" ]] || { echo "ERROR: Partition dirs missing."; exit 1; }

MISSING_TOOLS=()
[[ -n "$PYTHON_BIN" ]] || MISSING_TOOLS+=("python3 (Termux: pkg install -y python)")
[[ -n "$KEYTOOL_BIN" ]] || MISSING_TOOLS+=("keytool (Termux: pkg install -y openjdk-17)")
[[ -n "$APKSIGNER_BIN" ]] || MISSING_TOOLS+=("apksigner (Termux: pkg install -y apksigner)")
if [[ "$SKIP_SEPOLICY" -eq 0 && -f "$VENDOR/etc/selinux/precompiled_sepolicy" && -z "$SECILC_BIN" ]]; then
    MISSING_TOOLS+=("secilc (use Android /system/bin/secilc, apt install secilc, or pass --skip-sepolicy)")
fi
if [[ "${#MISSING_TOOLS[@]}" -gt 0 ]]; then
    echo "ERROR: Missing required tool(s):"
    for mt in "${MISSING_TOOLS[@]}"; do
        echo "  - $mt"
    done
    exit 2
fi

if [[ "$CHECK_ONLY" -eq 1 ]]; then
    echo "=== Preflight check OK ==="
    exit 0
fi

WORKDIR="${HOME}/.cache/itachi_nos_work"
rm -rf "$WORKDIR"
mkdir -p "$WORKDIR"
trap 'rm -rf "$WORKDIR"' EXIT

BACKUP_MANIFEST="$BACKUP_DIR/manifest.txt"
declare -A BACKED_SEEN=()
if [[ "$DO_BACKUP" -eq 1 ]]; then
    mkdir -p "$BACKUP_DIR/files"
    if [[ -f "$BACKUP_MANIFEST" ]]; then
        while IFS=$'\t' read -r _a p r; do
            [[ -n "$p" && -n "$r" ]] && BACKED_SEEN["$p/$r"]=1
        done < "$BACKUP_MANIFEST"
    else
        : > "$BACKUP_MANIFEST"
    fi
    echo "  -> Backup enabled: $BACKUP_DIR"
fi

backup_record() {
    [[ "$DO_BACKUP" -eq 1 ]] || return 0
    local part="$1" base="$2" abs="$3"
    local rel="${abs#"$base"/}"
    [[ "$rel" != "$abs" ]] || return 0
    local key="$part/$rel"
    [[ -z "${BACKED_SEEN[$key]:-}" ]] || return 0
    BACKED_SEEN["$key"]=1
    if [[ -f "$abs" ]]; then
        mkdir -p "$BACKUP_DIR/files/$part/$(dirname "$rel")"
        cp -pf "$abs" "$BACKUP_DIR/files/$part/$rel"
        printf 'M\t%s\t%s\n' "$part" "$rel" >> "$BACKUP_MANIFEST"
    else
        printf 'A\t%s\t%s\n' "$part" "$rel" >> "$BACKUP_MANIFEST"
    fi
}

backup_for_abs() {
    [[ "$DO_BACKUP" -eq 1 ]] || return 0
    local abs="$1"
    if [[ -n "$VENDOR" && "$abs" == "$VENDOR/"* ]]; then backup_record vendor "$VENDOR" "$abs"
    elif [[ -n "$SYSTEM_EXT" && "$abs" == "$SYSTEM_EXT/"* ]]; then backup_record system_ext "$SYSTEM_EXT" "$abs"
    elif [[ -n "$PRODUCT" && "$abs" == "$PRODUCT/"* ]]; then backup_record product "$PRODUCT" "$abs"
    elif [[ -n "$ODM" && "$abs" == "$ODM/"* ]]; then backup_record odm "$ODM" "$abs"
    elif [[ -n "$SYSTEM" && "$abs" == "$SYSTEM/"* ]]; then backup_record system "$SYSTEM" "$abs"
    fi
}

append_unique() {
    local src="$1" dst="$2"
    [[ -f "$src" ]] || return 0
    backup_for_abs "$dst"
    mkdir -p "$(dirname "$dst")"
    [[ -f "$dst" ]] || touch "$dst"
    local added=0
    while IFS= read -r line || [[ -n "$line" ]]; do
        line="${line%$'\r'}"
        [[ -z "$line" || "$line" =~ ^# ]] && continue
        if ! grep -qxF "$line" "$dst"; then
            echo "$line" >> "$dst"
            added=$((added + 1))
        fi
    done < "$src"
    if [[ "$added" -gt 0 ]]; then
        APPLIED_COUNT=$((APPLIED_COUNT + 1))
    else
        SKIPPED_COUNT=$((SKIPPED_COUNT + 1))
    fi
}

upsert_props() {
    local src="$1" dst="$2"
    [[ -f "$src" ]] || return 0
    backup_for_abs "$dst"
    mkdir -p "$(dirname "$dst")"
    [[ -f "$dst" ]] || touch "$dst"
    local changed=0 skipped=0
    while IFS= read -r line || [[ -n "$line" ]]; do
        line="${line%$'\r'}"
        [[ -z "$line" || "$line" =~ ^# ]] && continue
        if [[ "$line" == *=* ]]; then
            local key="${line%%=*}"
            local hits
            hits=$(awk -v pfx="${key}=" 'index($0, pfx) == 1 { c++ } END { print c+0 }' "$dst")
            if [[ "$hits" -eq 1 ]] && grep -qxF "$line" "$dst"; then
                skipped=$((skipped + 1))
            else
                awk -v pfx="${key}=" 'index($0, pfx) != 1 { print }' "$dst" > "$dst.tmp"
                mv -f "$dst.tmp" "$dst"
                echo "$line" >> "$dst"
                changed=$((changed + 1))
            fi
        else
            if grep -qxF "$line" "$dst"; then
                skipped=$((skipped + 1))
            else
                echo "$line" >> "$dst"
                changed=$((changed + 1))
            fi
        fi
    done < "$src"
    if [[ "$changed" -gt 0 ]]; then
        echo "    props $(basename "$dst"): updated $changed, already applied $skipped"
        APPLIED_COUNT=$((APPLIED_COUNT + 1))
    else
        echo "    props $(basename "$dst"): already applied ($skipped entries); skipping"
        SKIPPED_COUNT=$((SKIPPED_COUNT + 1))
    fi
}

copy_tree_safe() {
    local src="$1" dst="$2"
    [[ -d "$src" ]] || return 0
    if [[ "$DO_BACKUP" -eq 1 ]]; then
        while IFS= read -r f; do
            local rel="${f#"$src"/}"
            backup_for_abs "$dst/$rel"
        done < <(find "$src" -type f)
    fi
    mkdir -p "$dst"
    cp -rf "$src/." "$dst/"
    chmod -R a+rX "$dst"
    APPLIED_COUNT=$((APPLIED_COUNT + 1))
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
        6) WITH_MIUICAMERA=1; HAS_CAM_STAGE=1 ;;
        7) STAGES+=(stage7_ram_booster); HAS_RAM_STAGE=1 ;;
        all) STAGES+=(stage1_props_rro stage2_selinux stage3_fod_hal stage4_sofod_aod stage5_wake_gestures stage7_ram_booster); HAS_AOD_STAGE=1; HAS_RAM_STAGE=1 ;;
        "") ;;
        *) echo "ERROR: Unknown stage '$tok' (valid: 1,2,3,4,5,7, all; use --with-miuicamera for optional MiuiCamera)"; exit 1 ;;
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
            [[ -f "$bp" ]] && upsert_props "$sdir/system/build.prop.append" "$bp"
        done
        # Strip conflicting vendor/build.prop overrides (blank ro.hwui.use_vulkan=, skiagl, memtag=1)
        for vbp in "$VENDOR/build.prop" "$VENDOR/etc/build.prop"; do
            if [[ -f "$vbp" ]] && grep -qE '^(ro\.hwui\.use_vulkan|debug\.renderengine\.backend|ro\.arm64\.memtag\.bootctl_supported)=' "$vbp"; then
                backup_for_abs "$vbp"
                grep -vE '^(ro\.hwui\.use_vulkan|debug\.renderengine\.backend|ro\.arm64\.memtag\.bootctl_supported)=' "$vbp" > "$vbp.tmp" || true
                mv -f "$vbp.tmp" "$vbp"
            fi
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
                [[ -f "$vbp" ]] && upsert_props "$sdir/vendor/build.prop.append" "$vbp"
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

if [[ "$WITH_MIUICAMERA" -eq 1 || "$HAS_CAM_STAGE" -eq 1 ]]; then
    echo "=== [Opt-in] Applying Separate MiuiCamera Pack (optional/miuicamera) ==="
    CAM_ARGS=(--vendor "$VENDOR" --system "$SYSTEM" --system-ext "$SYSTEM_EXT")
    [[ -n "$ODM" ]] && CAM_ARGS+=(--odm "$ODM")
    [[ -n "$CAM_APK" ]] && CAM_ARGS+=(--cam-apk "$CAM_APK")
    [[ -n "$APK_KS" ]] && CAM_ARGS+=(--ks "$APK_KS" --ks-pass "$APK_KS_PASS" --ks-alias "$APK_KS_ALIAS" --ks-key-pass "$APK_KS_KEY_PASS")
    bash "$ROOT/optional/miuicamera/apply_miuicamera.sh" "${CAM_ARGS[@]}"
fi

SYS_ROOT="$SYSTEM"
[[ -d "$SYSTEM/system/etc" || -d "$SYSTEM/system/framework" ]] && SYS_ROOT="$SYSTEM/system"

if [[ "$HAS_RAM_STAGE" -eq 1 ]]; then
    if [[ -f "$VENDOR/etc/init/hw/init.mt6897.rc" && -e "$SYS_ROOT/bin/mmd_setup" ]]; then
        if grep -qE '^[[:space:]]+swapon_all[[:space:]]+/vendor/etc/fstab\.enableswap' "$VENDOR/etc/init/hw/init.mt6897.rc"; then
            backup_for_abs "$VENDOR/etc/init/hw/init.mt6897.rc"
            sed -i -E 's|^([[:space:]]+)(swapon_all[[:space:]]+/vendor/etc/fstab\.enableswap)|\1# itachi Stage 7: let Android 17 mmd_setup own zram0 + writeback\n\1#\2|' "$VENDOR/etc/init/hw/init.mt6897.rc"
            echo "  -> Disabled legacy vendor swapon_all race in init.mt6897.rc"
            APPLIED_COUNT=$((APPLIED_COUNT + 1))
        else
            echo "  -> init.mt6897.rc swapon_all already disabled; skipping"
            SKIPPED_COUNT=$((SKIPPED_COUNT + 1))
        fi
    fi

    if [[ -z "$SETTINGS_APK" && -f "$SYSTEM_EXT/priv-app/NothingSettings/NothingSettings.apk" ]]; then
        SETTINGS_APK="$SYSTEM_EXT/priv-app/NothingSettings/NothingSettings.apk"
    fi
    if [[ -n "$SETTINGS_APK" && -f "$SETTINGS_APK" ]]; then
        if python3 "$ROOT/tools/patch_nothingsettings.py" --check "$SETTINGS_APK" 2>/dev/null; then
            echo "  -> NothingSettings.apk RAM thresholds already patched (already applied); skipping"
            SKIPPED_COUNT=$((SKIPPED_COUNT + 1))
            if [[ "$SETTINGS_APK" != "$SYSTEM_EXT/priv-app/NothingSettings/NothingSettings.apk" ]]; then
                backup_for_abs "$SYSTEM_EXT/priv-app/NothingSettings/NothingSettings.apk"
                mkdir -p "$SYSTEM_EXT/priv-app/NothingSettings"
                rm -rf "$SYSTEM_EXT/priv-app/NothingSettings/oat"
                cp -f "$SETTINGS_APK" "$SYSTEM_EXT/priv-app/NothingSettings/NothingSettings.apk"
            fi
        else
            backup_for_abs "$SYSTEM_EXT/priv-app/NothingSettings/NothingSettings.apk"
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
            APPLIED_COUNT=$((APPLIED_COUNT + 1))
        fi

        if [[ -f "$SYSTEM_EXT/etc/selinux/system_ext_mac_permissions.xml" ]]; then
            backup_for_abs "$SYSTEM_EXT/etc/selinux/system_ext_mac_permissions.xml"
            python3 "$ROOT/tools/patch_services_sig.py" patch-mac "$SETTINGS_APK" "$SYSTEM_EXT/etc/selinux/system_ext_mac_permissions.xml"
        fi
    fi
fi

# Stage 4/5: Patch NothingSystemUI.apk in-place (AOD-off 10s FOD) WITHOUT re-signing by default
# (preserves META-INF + APK Signing Block 42; pass --sign-sysui to opt into apksigner re-signing).
SYSUI_APK="$SYSTEM_EXT/priv-app/NothingSystemUI/NothingSystemUI.apk"
if [[ "$PATCH_SYSUI" -eq 1 && "$HAS_AOD_STAGE" -eq 1 && -f "$SYSUI_APK" ]]; then
    if python3 "$ROOT/tools/patch_nothingsystemui.py" --check "$SYSUI_APK" 2>/dev/null; then
        echo "  -> NothingSystemUI.apk already patched (already applied); skipping"
        SKIPPED_COUNT=$((SKIPPED_COUNT + 1))
    else
        backup_for_abs "$SYSUI_APK"
        if [[ "$SIGN_SYSUI" -eq 1 ]]; then
            echo "  -> Patching, 16KB-aligning & re-signing NothingSystemUI.apk (AOD-off 10s FOD, --sign-sysui)"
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
            chmod 0644 "$SYSUI_APK"
            echo "  -> Installed re-signed NothingSystemUI.apk to $SYSUI_APK"
            if [[ -f "$SYSTEM_EXT/etc/selinux/system_ext_mac_permissions.xml" ]]; then
                backup_for_abs "$SYSTEM_EXT/etc/selinux/system_ext_mac_permissions.xml"
                python3 "$ROOT/tools/patch_services_sig.py" patch-mac "$SYSUI_APK" "$SYSTEM_EXT/etc/selinux/system_ext_mac_permissions.xml" --pkg com.android.systemui --seinfo platform
            fi
        else
            echo "  -> Patching & 16KB-aligning NothingSystemUI.apk (AOD-off 10s FOD; preserving original signature, no re-sign)"
            python3 "$ROOT/tools/patch_nothingsystemui.py" --preserve-sig "$SYSUI_APK" "$WORKDIR/NothingSystemUI_patched.apk"
            python3 "$ROOT/tools/zipalign_py.py" "$WORKDIR/NothingSystemUI_patched.apk" "$WORKDIR/NothingSystemUI_aligned.apk" 16384 --preserve-sig-from "$SYSUI_APK"
            rm -rf "$SYSTEM_EXT/priv-app/NothingSystemUI/oat"
            cp -f "$WORKDIR/NothingSystemUI_aligned.apk" "$SYSUI_APK"
            chmod 0644 "$SYSUI_APK"
            echo "  -> Installed patched NothingSystemUI.apk (original signature preserved) to $SYSUI_APK"
        fi
        APPLIED_COUNT=$((APPLIED_COUNT + 1))
    fi
fi

SERVICES_JAR="$SYS_ROOT/framework/services.jar"
if [[ -f "$SERVICES_JAR" ]] && { [[ -n "${SETTINGS_APK:-}" && -f "${SETTINGS_APK:-}" ]] || [[ "$SIGN_SYSUI" -eq 1 && -f "$SYSUI_APK" ]]; }; then
    if python3 "$ROOT/tools/patch_services_sig.py" check-patched "$SERVICES_JAR" 2>/dev/null; then
        echo "  -> services.jar verifySignatures/applyPolicy/AppIdPermissionPolicy already patched (already applied); skipping"
        SKIPPED_COUNT=$((SKIPPED_COUNT + 1))
    else
        backup_for_abs "$SERVICES_JAR"
        echo "  -> Patching services.jar (verifySignatures, applyPolicy, AppIdPermissionPolicy; exact com.android.settings & com.android.systemui)"
        python3 "$ROOT/tools/patch_services_sig.py" patch "$SERVICES_JAR" "$WORKDIR/services_patched.jar"
        cp -f "$WORKDIR/services_patched.jar" "$SERVICES_JAR"
        rm -f "$SYS_ROOT/framework/oat/arm64/services.art"* \
              "$SYS_ROOT/framework/oat/arm64/services.odex"* \
              "$SYS_ROOT/framework/oat/arm64/services.vdex"*
        APPLIED_COUNT=$((APPLIED_COUNT + 1))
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
rm -f "$SYSTEM_EXT/overlay"/ItachiX6Pro*.apk.idsig
for f in \
    "$VENDOR/lib64/libitachi_face_shim.so" \
    "$VENDOR/lib64/libitachi_fp_shim.so" \
    "$VENDOR/usr/keylayout/goodix_ts.kl" \
    "$VENDOR/usr/keylayout/itachi-fod-wake.kl" \
    "$SYSTEM_EXT/etc/init/system_ext.itachi.sensors.rc" \
    "$SYSTEM_EXT/etc/init/system_ext.itachi.zram.rc" \
    "$SYSTEM_EXT/etc/init/system_ext.itachi.charging.rc" \
    "$SYSTEM_EXT/etc/init/system_ext.itachi.perf.rc" \
    "$SYSTEM_EXT/etc/selinux/system_ext_mac_permissions.xml" \
    "$SYSTEM_EXT/priv-app/NothingSettings/NothingSettings.apk" \
    "$SYS_ROOT/framework/services.jar" \
    "$SYSTEM_EXT/overlay/ItachiX6ProFrameworkOverlay.apk" \
    "$SYSTEM_EXT/overlay/ItachiX6ProSystemUIOverlay.apk" \
    "$SYSTEM_EXT/overlay/ItachiX6ProSettingsOverlay.apk" \
    "$SYSTEM_EXT/overlay/config/config.xml" \
    "$VENDOR/etc/displayconfig/display_id_4627039422300187648.xml" \
    "$SYS_ROOT/build.prop" \
    "$SYSTEM_EXT/etc/build.prop" \
    "${PRODUCT:+$PRODUCT/etc/build.prop}" \
    "$VENDOR/build.prop"; do
    [[ -n "$f" && -f "$f" ]] && chmod 0644 "$f"
done
for d in \
    "$SYSTEM_EXT/overlay/config" \
    "$VENDOR/etc/displayconfig" \
    "$VENDOR/etc/richtapresources" \
    "$VENDOR/usr/keylayout"; do
    [[ -d "$d" ]] && chmod 0755 "$d"
done
[[ -f "$SYSTEM_EXT/bin/itachi-charging" ]] && chmod 0755 "$SYSTEM_EXT/bin/itachi-charging"

echo "=== [3.5/4] Removing unused Glyph Light components (POCO X6 Pro has no Glyph LEDs) ==="
rm -rf \
    "$SYS_ROOT/etc/sysconfig/com.nothing.glyph.xml" \
    "$SYSTEM_EXT/etc/permissions/com.nothing.feature.glyph.xml" \
    "$SYSTEM_EXT/etc/permissions/com.nothing.glyph.xml" \
    "$SYSTEM_EXT/etc/permissions/com.nothing.glyphnotification.xml" \
    "$SYSTEM_EXT/etc/sysconfig/com.nothing.glyphnotification.xml" \
    "$SYSTEM_EXT/priv-app/NothingGlyph" \
    "$SYSTEM_EXT/priv-app/GlyphNotification"
if [[ -n "$PRODUCT" ]]; then
    rm -f "$PRODUCT/overlay/ExtraDark_NothingGlyphOverlay.apk"
fi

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
            backup_for_abs "$VENDOR/etc/selinux/precompiled_sepolicy"
            cp -f "$WORKDIR/precompiled_sepolicy.new" "$VENDOR/etc/selinux/precompiled_sepolicy"
            chmod 0644 "$VENDOR/etc/selinux/precompiled_sepolicy"
            echo "  -> precompiled_sepolicy updated OK ($PLAT_VER)"
            APPLIED_COUNT=$((APPLIED_COUNT + 1))
        else
            echo "  WARN: secilc failed; kept original precompiled_sepolicy"
            WARN_COUNT=$((WARN_COUNT + 1))
        fi
    else
        echo "  WARN: secilc or plat_sepolicy.cil not found; skipped precompiled_sepolicy"
        WARN_COUNT=$((WARN_COUNT + 1))
    fi
elif [[ "$SKIP_SEPOLICY" -eq 1 ]]; then
    echo "  -> Skipped precompiled_sepolicy (--skip-sepolicy)"
    SKIPPED_COUNT=$((SKIPPED_COUNT + 1))
fi

echo "=== SUMMARY: applied=$APPLIED_COUNT skipped=$SKIPPED_COUNT warnings=$WARN_COUNT ==="
echo "=== NOTHING OS 5.0 ROM BAKE COMPLETE ==="
