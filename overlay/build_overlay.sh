#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
FW="${1:-/mnt/c/Users/PC/.gemini/antigravity/brain/3215c2d4-b255-4f0f-a5ba-dcd1aedc9946/scratch/nos_pull/framework-res.apk}"
FALLBACK_FW="/usr/lib/android-sdk/platforms/android-23/android.jar"

aapt2 compile --dir "$ROOT/overlay/res" -o "$ROOT/build/res.zip"
if ! aapt2 link --manifest "$ROOT/overlay/AndroidManifest.xml" -I "$FW" -o "$ROOT/build/ov_unaligned.apk" "$ROOT/build/res.zip" 2>/dev/null; then
    echo "Fallback to $FALLBACK_FW for -I"
    aapt2 link --manifest "$ROOT/overlay/AndroidManifest.xml" -I "$FALLBACK_FW" -o "$ROOT/build/ov_unaligned.apk" "$ROOT/build/res.zip"
fi
zipalign -f -p 4 "$ROOT/build/ov_unaligned.apk" "$ROOT/build/ov_aligned.apk"
mkdir -p "$ROOT/stages/stage1_props_rro/system_ext/overlay"
OUT="$ROOT/stages/stage1_props_rro/system_ext/overlay/ItachiX6ProFrameworkOverlay.apk"
apksigner sign --ks "$ROOT/overlay/itachi_rro.keystore" --ks-pass pass:itachi123 --ks-key-alias itachi --key-pass pass:itachi123 --out "$OUT" "$ROOT/build/ov_aligned.apk" 2>/dev/null \
 || apksigner sign --ks "$ROOT/overlay/itachi_rro.keystore" --out "$OUT" "$ROOT/build/ov_aligned.apk"
ls -la "$OUT" "$OUT.idsig"
