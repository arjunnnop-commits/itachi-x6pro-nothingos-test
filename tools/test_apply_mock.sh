#!/usr/bin/env bash
# Mock ROM apply, idempotency, fixed-string prop upsert, and --backup/--restore test
set -euo pipefail

ROOT="${1:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
APPLY_SCRIPT="${2:-$ROOT/tools/termux_apply_rom.sh}"

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

MOCK="$TMP/rom"
export HOME="$TMP/home"
export ITACHI_BACKUP_ROOT="$TMP/backups"
mkdir -p "$HOME" "$ITACHI_BACKUP_ROOT"

mkdir -p "$MOCK/system/bin" "$MOCK/system/etc/sysconfig" "$MOCK/system/framework" \
         "$MOCK/system_ext/etc/selinux" "$MOCK/system_ext/priv-app/NothingGlyph" \
         "$MOCK/vendor/etc/init/hw" "$MOCK/vendor/etc/selinux" \
         "$MOCK/product/etc" "$MOCK/product/overlay" "$MOCK/odm/etc"

cat > "$MOCK/system/build.prop" <<'EOF'
ro.product.model=2311DRK48I
roXitachiXauthor=must_stay_untouched
EOF
cat > "$MOCK/vendor/build.prop" <<'EOF'
ro.product.vendor.device=duchamp
ro.hwui.use_vulkan=
debug.renderengine.backend=skiagl
ro.arm64.memtag.bootctl_supported=1
EOF
cat > "$MOCK/system_ext/etc/build.prop" <<'EOF'
ro.system_ext.build.id=test
EOF
cat > "$MOCK/product/etc/build.prop" <<'EOF'
ro.product.build.id=test
EOF
chmod 0600 "$MOCK/system/build.prop" "$MOCK/system_ext/etc/build.prop" "$MOCK/product/etc/build.prop"

printf '    swapon_all /vendor/etc/fstab.enableswap\n' > "$MOCK/vendor/etc/init/hw/init.mt6897.rc"
touch "$MOCK/system/bin/mmd_setup"
printf '34.0\n' > "$MOCK/vendor/etc/selinux/plat_sepolicy_vers.txt"
: > "$MOCK/vendor/etc/selinux/precompiled_sepolicy"
: > "$MOCK/vendor/etc/selinux/vendor_file_contexts"
: > "$MOCK/vendor/etc/selinux/vendor_service_contexts"
: > "$MOCK/vendor/etc/selinux/vendor_property_contexts"
: > "$MOCK/system_ext/etc/selinux/system_ext_file_contexts"
printf '<?xml version="1.0" encoding="utf-8"?><policy></policy>\n' > "$MOCK/system_ext/etc/selinux/system_ext_mac_permissions.xml"
touch "$MOCK/system/etc/sysconfig/com.nothing.glyph.xml" \
      "$MOCK/product/overlay/ExtraDark_NothingGlyphOverlay.apk" \
      "$MOCK/system_ext/priv-app/NothingGlyph/NothingGlyph.apk"

# Save hashes before apply for --restore verification
SYS_BP_ORIG="$(sha256sum "$MOCK/system/build.prop" | awk '{print $1}')"
VEN_BP_ORIG="$(sha256sum "$MOCK/vendor/build.prop" | awk '{print $1}')"
MT_RC_ORIG="$(sha256sum "$MOCK/vendor/etc/init/hw/init.mt6897.rc" | awk '{print $1}')"

echo "=== [Test 1] --check --skip-sepolicy ==="
bash "$APPLY_SCRIPT" --rom-dir "$MOCK" --check --skip-sepolicy

echo "=== [Test 2] First apply with --backup ==="
OUT1="$TMP/run1.log"
bash "$APPLY_SCRIPT" --rom-dir "$MOCK" --backup --skip-sepolicy | tee "$OUT1"

# Verify props, fixed-string matching, conflict stripping, perms, glyph cleanup
grep -qxF "ro.product.brand_device_name=POCO X6 Pro 5G" "$MOCK/system/build.prop"
grep -qxF "pm.dexopt.first-boot=speed" "$MOCK/system/build.prop"
grep -qxF "pm.dexopt.boot-after-ota=speed" "$MOCK/system/build.prop"
grep -qxF "pm.dexopt.install=speed-profile" "$MOCK/system/build.prop"
grep -qxF "ro.vendor.brand_device_name=POCO X6 Pro 5G" "$MOCK/vendor/build.prop"
grep -qxF "roXitachiXauthor=must_stay_untouched" "$MOCK/system/build.prop"
! grep -qE '^(ro\.hwui\.use_vulkan|debug\.renderengine\.backend|ro\.arm64\.memtag\.bootctl_supported)=' "$MOCK/vendor/build.prop"
grep -q '^    #swapon_all ' "$MOCK/vendor/etc/init/hw/init.mt6897.rc"
[[ ! -e "$MOCK/product/overlay/ExtraDark_NothingGlyphOverlay.apk" ]]
[[ ! -d "$MOCK/system_ext/priv-app/NothingGlyph" ]]
[[ -f "$MOCK/vendor/bin/hw/itachi-fod" && ! -f "$MOCK/vendor/etc/itachi.lic" ]]
[[ "$(stat -c '%a' "$MOCK/product/etc/build.prop")" == "644" ]]

echo "=== [Test 3] Second apply (idempotency) ==="
OUT2="$TMP/run2.log"
bash "$APPLY_SCRIPT" --rom-dir "$MOCK" --skip-sepolicy | tee "$OUT2"
grep -q "already applied" "$OUT2"
[[ "$(grep -c '^ro\.product\.brand_device_name=' "$MOCK/system/build.prop")" -eq 1 ]]
[[ "$(grep -c '^ro\.vendor\.brand_device_name=' "$MOCK/vendor/build.prop")" -eq 1 ]]
[[ "$(grep -c '^/vendor/bin/hw/itachi-fod' "$MOCK/vendor/etc/selinux/vendor_file_contexts")" -eq 1 ]]

echo "=== [Test 4] --restore ==="
bash "$APPLY_SCRIPT" --rom-dir "$MOCK" --restore
[[ "$(sha256sum "$MOCK/system/build.prop" | awk '{print $1}')" == "$SYS_BP_ORIG" ]]
[[ "$(sha256sum "$MOCK/vendor/build.prop" | awk '{print $1}')" == "$VEN_BP_ORIG" ]]
[[ "$(sha256sum "$MOCK/vendor/etc/init/hw/init.mt6897.rc" | awk '{print $1}')" == "$MT_RC_ORIG" ]]
[[ ! -e "$MOCK/vendor/bin/hw/itachi-fod" ]]
[[ ! -e "$MOCK/system_ext/bin/itachi-sensors" ]]

echo "=== MOCK ROM TESTS PASSED ==="
