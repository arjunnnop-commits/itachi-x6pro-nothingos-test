#!/usr/bin/env bash
# build_single_script.sh — Build single-file Termux/Linux installer itachi_nos_apply.sh
# Author: @yooitachiijod
# License: Apache-2.0
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${1:-$ROOT/itachi_nos_apply.sh}"
VERSION="${ITACHI_VERSION:-1.0.0}"

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

STAGE_LIST=(
    stages
    tools/termux_apply_rom.sh
    tools/patch_nothingsettings.py
    tools/patch_nothingsystemui.py
    tools/patch_services_sig.py
    tools/zipalign_py.py
)

for req in "${STAGE_LIST[@]}"; do
    [[ -e "$ROOT/$req" ]] || { echo "ERROR: Missing payload item: $ROOT/$req" >&2; exit 1; }
done

TAR_FILE="$TMP/payload.tar.gz"
mkdir -p "$TMP/pkg"
(
    cd "$ROOT"
    tar --exclude='*_rro_src' \
        --exclude='rro_src' \
        --exclude='*/__pycache__' \
        --exclude='*.pyc' \
        -cf - "${STAGE_LIST[@]}" | tar -C "$TMP/pkg" -xf -
)
find "$TMP/pkg" -type d -exec chmod 0755 {} +
find "$TMP/pkg" -type f -exec chmod 0644 {} +
find "$TMP/pkg" -type f \( -name '*.sh' -o -path '*/bin/*' \) -exec chmod 0755 {} +
(
    cd "$TMP/pkg"
    tar --sort=name --mtime='@0' --owner=0 --group=0 --numeric-owner \
        -cf - "${STAGE_LIST[@]}" | gzip -n > "$TAR_FILE"
)

PAYLOAD_SHA="$(sha256sum "$TAR_FILE" | awk '{print $1}')"
HEADER_FILE="$TMP/header.sh"

cat > "$HEADER_FILE" <<'ITACHI_HEADER_EOF'
#!/usr/bin/env bash
# itachi_nos_apply.sh — Single-file Nothing OS 5.0 ROM Baker for POCO X6 Pro 5G (duchamp)
# Author: @yooitachiijod
# License: Apache-2.0
set -euo pipefail

ITACHI_INSTALLER_VERSION="__ITACHI_VERSION__"
EXPECTED_PAYLOAD_SHA256="__EXPECTED_PAYLOAD_SHA256__"

# Exit codes:
#   0 = success
#   1 = invalid arguments or ROM directory missing
#   2 = missing host/Termux dependency or preflight check failed
#   3 = payload integrity (SHA-256) or extraction error
#   4 = ROM apply / restore error

ROM_DIR=""
DO_CHECK=0
DO_BACKUP=0
DO_RESTORE=0
SKIP_SEPOLICY=0
PATCH_SYSUI=0
ASSUME_YES=0
PASS_ARGS=()

# Step 1: Normalize Termux environment if running on Termux
if [[ -d /data/data/com.termux/files/usr/bin ]]; then
    export PREFIX="/data/data/com.termux/files/usr"
    export HOME="/data/data/com.termux/files/home"
    export TMPDIR="${PREFIX}/tmp"
    export PATH="${PREFIX}/bin:${PATH}"
    mkdir -p "$TMPDIR" 2>/dev/null || true
fi

# Resolve script absolute path before su/cd
SELF_PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/$(basename "${BASH_SOURCE[0]}")"

# Setup log file (/sdcard/itachi_apply.log on Android, fallback /tmp/itachi_apply.log on Linux)
LOG_FILE="${ITACHI_LOG_FILE:-}"
if [[ -z "$LOG_FILE" ]]; then
    if [[ -d /sdcard && -w /sdcard ]]; then
        LOG_FILE="/sdcard/itachi_apply.log"
    else
        LOG_FILE="/tmp/itachi_apply.log"
    fi
fi

show_help() {
    cat <<'USAGE_EOF'
itachi_nos_apply.sh — Single-file Nothing OS 5.0 ROM Baker (duchamp / POCO X6 Pro 5G)

Usage:
  bash itachi_nos_apply.sh [options]

Options:
  --rom-dir <path>    Extracted ROM folder (default: /data/DNA/DNA_nos; else scans /data/DNA)
  --check             Preflight dry-run check only (tools + ROM dirs)
  --backup            Save originals of modified files before editing
  --restore           Restore ROM files from --backup
  --skip-sepolicy     Skip recompiling vendor/etc/selinux/precompiled_sepolicy
  --patch-sysui       Patch NothingSystemUI.apk in-place WITHOUT re-signing (default on)
  --skip-sysui        Skip patching NothingSystemUI.apk
  --sign-sysui        Opt-in: re-sign NothingSystemUI.apk instead of preserving stock signature
  --yes               Non-interactive mode (no prompts)
  --version           Show installer version & embedded payload SHA-256
  -h, --help          Show this help

Extra options (e.g. --ks, --ks-pass, --stage, --backup-dir) are forwarded to termux_apply_rom.sh.
USAGE_EOF
}

ORIG_ARGS=("$@")
while [[ $# -gt 0 ]]; do
    case "$1" in
        --rom-dir)
            [[ $# -ge 2 ]] || { echo "ERROR: --rom-dir ko path chahiye / Missing path after --rom-dir"; exit 1; }
            ROM_DIR="$2"; PASS_ARGS+=(--rom-dir "$2"); shift 2 ;;
        --check) DO_CHECK=1; shift 1 ;;
        --backup) DO_BACKUP=1; PASS_ARGS+=(--backup); shift 1 ;;
        --restore) DO_RESTORE=1; PASS_ARGS+=(--restore); shift 1 ;;
        --skip-sepolicy) SKIP_SEPOLICY=1; PASS_ARGS+=(--skip-sepolicy); shift 1 ;;
        --patch-sysui) PATCH_SYSUI=1; PASS_ARGS+=(--patch-sysui); shift 1 ;;
        --yes|-y) ASSUME_YES=1; shift 1 ;;
        --version)
            echo "itachi_nos_apply.sh v${ITACHI_INSTALLER_VERSION} (payload sha256: ${EXPECTED_PAYLOAD_SHA256})"
            exit 0 ;;
        -h|--help) show_help; exit 0 ;;
        *) PASS_ARGS+=("$1"); shift 1 ;;
    esac
done

fail_msg() {
    local code="$1" what="$2" why="$3" fix="$4"
    echo "" >&2
    echo "========================================" >&2
    echo "[ERROR] Failed : $what" >&2
    echo "        Reason : $why" >&2
    echo "        Fix    : $fix" >&2
    echo "========================================" >&2
    exit "$code"
}

TOTAL_STEPS=5
[[ "$DO_CHECK" -eq 1 || "$DO_RESTORE" -eq 1 ]] && TOTAL_STEPS=4

echo "=================================================="
echo " itachi-x6pro-nothingos Single-File ROM Baker"
echo " Version : ${ITACHI_INSTALLER_VERSION}"
echo " Log     : ${LOG_FILE}"
echo "=================================================="
echo "[1/${TOTAL_STEPS}] Checking Termux/Host environment & packages..."

# Step 2: While non-root on Termux, auto-install missing dependencies
if [[ "$(id -u)" -ne 0 && -d /data/data/com.termux/files/usr/bin ]] && command -v pkg >/dev/null 2>&1; then
    MISSING_PKGS=()
    command -v python3 >/dev/null 2>&1 || MISSING_PKGS+=(python)
    command -v keytool >/dev/null 2>&1 || MISSING_PKGS+=(openjdk-17)
    command -v apksigner >/dev/null 2>&1 || MISSING_PKGS+=(apksigner)
    if [[ "${#MISSING_PKGS[@]}" -gt 0 ]]; then
        echo "  -> Installing missing Termux packages: ${MISSING_PKGS[*]}"
        pkg update -y || true
        if ! pkg install -y "${MISSING_PKGS[@]}"; then
            fail_msg 2 \
                "Termux packages install nahi ho paye (${MISSING_PKGS[*]})" \
                "pkg install fail hua (network ya Termux repo check karo)." \
                "Run: termux-change-repo && pkg update -y && pkg install -y ${MISSING_PKGS[*]}"
        fi
    else
        echo "  -> Termux tools ready (python3, keytool, apksigner)"
    fi
fi

# Step 3: Re-exec under su when non-root on Termux / rooted Android (unless ITACHI_NO_SU=1 or writable non-Termux ROM_DIR)
if [[ "$(id -u)" -ne 0 && "${ITACHI_NO_SU:-0}" -ne 1 ]]; then
    NEED_SU=0
    if [[ -d /data/data/com.termux/files/usr/bin ]]; then
        NEED_SU=1
    elif [[ -n "$ROM_DIR" && ! -w "$ROM_DIR" ]]; then
        NEED_SU=1
    fi
    if [[ "$NEED_SU" -eq 1 ]]; then
        SU_BIN="$(command -v su || ls /system/bin/su /system/xbin/su /sbin/su 2>/dev/null | head -n 1 || true)"
        [[ -n "$SU_BIN" ]] || fail_msg 2 \
            "Root (su) nahi mila / Root access unavailable" \
            "/data/DNA/ root-owned hai, bina su ke ROM read/write nahi ho sakta." \
            "KernelSU/Magisk me Termux ko root permission do aur dubara run karo."
        QUOTED_ARGS=""
        for a in "${ORIG_ARGS[@]+"${ORIG_ARGS[@]}"}"; do
            QUOTED_ARGS+=" $(printf '%q' "$a")"
        done
        ENV_CMD="HOME=$(printf '%q' "$HOME") PREFIX=$(printf '%q' "${PREFIX:-}") TMPDIR=$(printf '%q' "${TMPDIR:-/tmp}") PATH=$(printf '%q' "$PATH") ITACHI_LOG_FILE=$(printf '%q' "$LOG_FILE")"
        BASH_BIN="$(command -v bash)"
        echo "  -> Elevating to root via $SU_BIN..."
        exec "$SU_BIN" -c "$ENV_CMD $(printf '%q' "$BASH_BIN") $(printf '%q' "$SELF_PATH")$QUOTED_ARGS"
    fi
fi

# Initialize log tee cleanly after su transition (only once)
if [[ "${ITACHI_LOGGING_ACTIVE:-0}" -ne 1 ]]; then
    export ITACHI_LOGGING_ACTIVE=1
    if mkdir -p "$(dirname "$LOG_FILE")" 2>/dev/null && : >> "$LOG_FILE" 2>/dev/null; then
        exec > >(tee -a "$LOG_FILE") 2>&1
    fi
fi

# Step 4: Verify embedded payload integrity and extract
echo "[2/${TOTAL_STEPS}] Verifying embedded payload SHA-256 & extracting..."
MARKER_LINE="$(grep -an '^__ITACHI_PAYLOAD__$' "$SELF_PATH" | head -n 1 | cut -d: -f1 || true)"
[[ -n "$MARKER_LINE" ]] || fail_msg 3 \
    "Payload marker nahi mila" \
    "Script incomplete ya corrupted hai (__ITACHI_PAYLOAD__ missing)." \
    "Releases se fresh itachi_nos_apply.sh dubara download karo."

WORKDIR="$(mktemp -d)"
trap 'rm -rf "$WORKDIR"' EXIT
PAYLOAD_TGZ="$WORKDIR/payload.tar.gz"
EXTRACTED="$WORKDIR/repo"
mkdir -p "$EXTRACTED"

if ! tail -n +"$((MARKER_LINE + 1))" "$SELF_PATH" | tr -d '\r' | base64 -d > "$PAYLOAD_TGZ" 2>/dev/null; then
    fail_msg 3 \
        "Payload base64 decode fail" \
        "Download truncated ya file edited hai." \
        "sha256sum itachi_nos_apply.sh verify karke dubara download karo."
fi

ACTUAL_SHA="$(sha256sum "$PAYLOAD_TGZ" | awk '{print $1}')"
if [[ "$ACTUAL_SHA" != "$EXPECTED_PAYLOAD_SHA256" ]]; then
    fail_msg 3 \
        "Payload SHA-256 mismatch" \
        "Expected ${EXPECTED_PAYLOAD_SHA256}, got ${ACTUAL_SHA}." \
        "File corrupted/tampered hai — GitHub Releases se dubara download karo."
fi

if ! tar xzf "$PAYLOAD_TGZ" -C "$EXTRACTED" 2>/dev/null; then
    fail_msg 3 \
        "Payload tar extract fail" \
        "Archive corrupt ya TMPDIR space kam hai." \
        "Free space check karo (df -h) aur dubara run karo."
fi
rm -f "$PAYLOAD_TGZ"
echo "  -> Payload verified OK (${ACTUAL_SHA:0:16}...)"

# Step 5: Locate extracted ROM directory
echo "[3/${TOTAL_STEPS}] Locating extracted ROM directory & running preflight..."
if [[ -z "$ROM_DIR" ]]; then
    if [[ -d /data/DNA/DNA_nos ]]; then
        ROM_DIR="/data/DNA/DNA_nos"
    elif [[ -d /data/DNA ]]; then
        CANDS=()
        while IFS= read -r d; do
            CANDS+=("$d")
        done < <(find /data/DNA -mindepth 1 -maxdepth 1 -type d | sort)
        if [[ "${#CANDS[@]}" -eq 0 ]]; then
            fail_msg 1 \
                "Koi ROM folder /data/DNA me nahi mila" \
                "/data/DNA/DNA_nos aur koi extracted directory present nahi hai." \
                "DNA me ROM unpack karo ya --rom-dir /path/to/rom pass karo."
        elif [[ "${#CANDS[@]}" -eq 1 && "$ASSUME_YES" -eq 1 ]]; then
            ROM_DIR="${CANDS[0]}"
        elif [[ "$ASSUME_YES" -eq 1 ]]; then
            fail_msg 1 \
                "/data/DNA/DNA_nos missing (--yes active)" \
                "Multiple folders mile: ${CANDS[*]}" \
                "--rom-dir <path> explicitly pass karo."
        else
            echo "  Default /data/DNA/DNA_nos nahi mila. /data/DNA ke folders:"
            idx=1
            for c in "${CANDS[@]}"; do
                echo "    [$idx] $c"
                idx=$((idx + 1))
            done
            printf "  Select ROM folder number (1-%d): " "${#CANDS[@]}"
            read -r PICK
            if [[ ! "$PICK" =~ ^[0-9]+$ ]] || [[ "$PICK" -lt 1 || "$PICK" -gt "${#CANDS[@]}" ]]; then
                fail_msg 1 "Invalid selection: '$PICK'" "Valid number nahi diya." "Dubara run karke 1..${#CANDS[@]} chuno ya --rom-dir use karo."
            fi
            ROM_DIR="${CANDS[$((PICK - 1))]}"
        fi
    else
        fail_msg 1 \
            "ROM directory nahi mila (/data/DNA/DNA_nos missing)" \
            "/data/DNA folder exist nahi karta aur --rom-dir bhi nahi diya." \
            "bash itachi_nos_apply.sh --rom-dir /path/to/extracted_rom"
    fi
    PASS_ARGS+=(--rom-dir "$ROM_DIR")
fi

[[ -d "$ROM_DIR" ]] || fail_msg 1 \
    "ROM directory not found: $ROM_DIR" \
    "Given --rom-dir exist nahi karta." \
    "ls /data/DNA check karo aur sahi path --rom-dir me do."

echo "  -> ROM Dir : $ROM_DIR"

APPLY_INNER="$EXTRACTED/tools/termux_apply_rom.sh"
if [[ "$DO_RESTORE" -eq 1 ]]; then
    echo "[4/${TOTAL_STEPS}] Restoring backup..."
    if ! bash "$APPLY_INNER" "${PASS_ARGS[@]}"; then
        fail_msg 4 "Restore fail hua" "Backup manifest missing ya restore error." "Pehle --backup ke sath apply hua tha ki nahi check karo."
    fi
    echo "Log saved: $LOG_FILE"
    exit 0
fi

# Always run preflight check first (without --backup/--restore flags interfering)
CHECK_ARGS=(--rom-dir "$ROM_DIR" --check)
[[ "$SKIP_SEPOLICY" -eq 1 ]] && CHECK_ARGS+=(--skip-sepolicy)
if ! bash "$APPLY_INNER" "${CHECK_ARGS[@]}"; then
    fail_msg 2 \
        "Preflight check fail hua" \
        "Required tools ya vendor/system/system_ext dirs missing hain." \
        "Upar wale missing item install/fix karo (ya --skip-sepolicy use karo)."
fi

if [[ "$DO_CHECK" -eq 1 ]]; then
    echo "[4/${TOTAL_STEPS}] Dry-run (--check) completed with 0 modifications."
    echo "Log saved: $LOG_FILE"
    exit 0
fi

echo "[4/${TOTAL_STEPS}] Applying Nothing OS 5.0 ROM fixes..."
if ! bash "$APPLY_INNER" "${PASS_ARGS[@]}"; then
    fail_msg 4 \
        "ROM bake step fail hua" \
        "Patching ya file copy error aaya." \
        "Log dekho: $LOG_FILE"
fi

echo "[5/${TOTAL_STEPS}] Post-apply verification..."
SYS_BP="$ROM_DIR/system/build.prop"
[[ -f "$ROM_DIR/system/system/build.prop" ]] && SYS_BP="$ROM_DIR/system/system/build.prop"
VEN_BP="$ROM_DIR/vendor/build.prop"
[[ -f "$ROM_DIR/vendor/etc/build.prop" && ! -f "$VEN_BP" ]] && VEN_BP="$ROM_DIR/vendor/etc/build.prop"

echo "  -> Checking ro.itachi / ro.product.brand_device_name / pm.dexopt in build.prop:"
if [[ -f "$SYS_BP" ]]; then
    grep -E '^(ro\.itachi\.|ro\.product\.brand_device_name=|pm\.dexopt\.)' "$SYS_BP" || true
fi
if [[ -f "$VEN_BP" ]]; then
    grep -E '^ro\.vendor\.brand_device_name=' "$VEN_BP" || true
fi

VERIFY_FAIL=0
for req_file in \
    "$ROM_DIR/vendor/bin/hw/itachi-fod" \
    "$ROM_DIR/vendor/bin/hw/itachi-aod" \
    "$ROM_DIR/vendor/bin/hw/itachi-vibrator" \
    "$ROM_DIR/vendor/etc/init/vendor.itachi.fod.rc" \
    "$ROM_DIR/vendor/etc/selinux/itachi.cil"; do
    if [[ ! -f "$req_file" ]]; then
        echo "  [WARN] Missing expected file: $req_file"
        VERIFY_FAIL=$((VERIFY_FAIL + 1))
    fi
done

if [[ ! -f "$ROM_DIR/system_ext/bin/itachi-sensors" && ! -f "$ROM_DIR/system/system_ext/bin/itachi-sensors" ]]; then
    echo "  [WARN] Missing itachi-sensors under system_ext/bin/"
    VERIFY_FAIL=$((VERIFY_FAIL + 1))
fi

echo "=================================================="
echo " Post-Apply Verify: warnings=$VERIFY_FAIL"
echo " Log Saved        : $LOG_FILE"
echo " Ab ROM repack karke flash / DSU load kar sakte ho."
echo " First boot slow hoga (dexopt optimizing apps) —"
echo " force reboot mat karna!"
echo "=================================================="
exit 0

__ITACHI_PAYLOAD__
ITACHI_HEADER_EOF

python3 - <<PY
with open("$HEADER_FILE", "r", encoding="utf-8") as f:
    text = f.read()
text = text.replace("__ITACHI_VERSION__", "$VERSION").replace("__EXPECTED_PAYLOAD_SHA256__", "$PAYLOAD_SHA")
with open("$OUT", "w", encoding="utf-8", newline="\n") as out:
    out.write(text)
PY

base64 "$TAR_FILE" >> "$OUT"
chmod 0755 "$OUT"
(cd "$(dirname "$OUT")" && sha256sum "$(basename "$OUT")" > "$(basename "$OUT").sha256")

echo "Built $OUT ($(wc -c < "$OUT") bytes, payload sha256=$PAYLOAD_SHA)"
echo "SHA256 file: ${OUT}.sha256"
