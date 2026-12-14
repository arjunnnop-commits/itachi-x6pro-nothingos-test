#!/usr/bin/env bash
# build.sh — Build itachi-x6pro-nothingos native HALs/shims, host tests, license, and verify ELF
# Author: @yooitachiijod
# License: Apache-2.0

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
NDK="${NDK:-/opt/android-ndk}"
CC="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android34-clang"
CXX="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android34-clang++"
STRIP="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"
READELF="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-readelf"
NATIVE_LIBS="${NATIVE_LIBS:-/mnt/c/Users/PC/itachi_fresh/evidence/phone/native}"
SIGNING_KEY="${SIGNING_KEY:-/mnt/c/Users/PC/itachi_fresh/itachi_signing_key.bin}"

COMMON_FLAGS="-std=c++20 -O2 -flto -Wall -Wextra -fPIE"
LD_COMMON="-Wl,-z,max-page-size=16384 -Wl,-z,separate-loadable-segments -static-libstdc++"

echo "=== [1/6] Preparing tweetnacl & output directories ==="
mkdir -p "$ROOT/build/itachi-hal" "$ROOT/build/tests" \
         "$ROOT/stages/stage3_fod_hal/vendor/bin/hw" \
         "$ROOT/stages/stage3_fod_hal/vendor/lib64" \
         "$ROOT/stages/stage4_sofod_aod/vendor/bin/hw" \
         "$ROOT/stages/stage5_wake_gestures/system_ext/bin"
$CC -O2 -c "$ROOT/src/itachi-hal/tweetnacl/tweetnacl.c" -o "$ROOT/build/itachi-hal/tweetnacl.o"

echo "=== [2/6] Building itachi-fod ==="
$CXX $COMMON_FLAGS -pie \
    -I"$ROOT/src/itachi-fod/include" -I"$ROOT/src/itachi-hal/include" -I"$ROOT/src/itachi-hal" \
    "$ROOT/src/itachi-hal/src/AuthorGate.cpp" \
    "$ROOT/src/itachi-fod/src/CpuBooster.cpp" \
    "$ROOT/src/itachi-fod/src/FodWatcher.cpp" \
    "$ROOT/src/itachi-fod/src/HapticPulse.cpp" \
    "$ROOT/src/itachi-fod/src/main.cpp" \
    "$ROOT/build/itachi-hal/tweetnacl.o" \
    $LD_COMMON -L"$NATIVE_LIBS" -lbinder_ndk -llog \
    -o "$ROOT/stages/stage3_fod_hal/vendor/bin/hw/itachi-fod"

echo "=== [3/6] Building itachi-aod ==="
$CXX $COMMON_FLAGS -pie \
    -I"$ROOT/src/itachi-aod/include" -I"$ROOT/src/itachi-hal/include" -I"$ROOT/src/itachi-hal" \
    "$ROOT/src/itachi-hal/src/AuthorGate.cpp" \
    "$ROOT/src/itachi-aod/src/AodController.cpp" \
    "$ROOT/src/itachi-aod/src/main.cpp" \
    "$ROOT/build/itachi-hal/tweetnacl.o" \
    $LD_COMMON -L"$NATIVE_LIBS" -lbinder_ndk -llog \
    -o "$ROOT/stages/stage4_sofod_aod/vendor/bin/hw/itachi-aod"

echo "=== [4/6] Building itachi-vibrator ==="
$CXX $COMMON_FLAGS -pie \
    -I"$ROOT/src/itachi-vibrator/include" -I"$ROOT/src/itachi-hal/include" -I"$ROOT/src/itachi-hal" \
    "$ROOT/src/itachi-hal/src/AuthorGate.cpp" \
    "$ROOT/src/itachi-vibrator/src/AwinicDevice.cpp" \
    "$ROOT/src/itachi-vibrator/src/BnVibratorImpl.cpp" \
    "$ROOT/src/itachi-vibrator/src/main.cpp" \
    "$ROOT/build/itachi-hal/tweetnacl.o" \
    $LD_COMMON -L"$NATIVE_LIBS" -lbinder_ndk -llog \
    -o "$ROOT/stages/stage3_fod_hal/vendor/bin/hw/itachi-vibrator"

echo "=== [5/6] Building shims & itachi-sensors ==="
$CXX -std=c++20 -O2 -flto -Wall -Wextra -shared -fPIC \
    "$ROOT/src/itachi-face/src/face_shim.cpp" \
    $LD_COMMON -L"$NATIVE_LIBS" -lbinder_ndk -llog -ldl \
    -o "$ROOT/stages/stage3_fod_hal/vendor/lib64/libitachi_face_shim.so"

$CXX -std=c++20 -O2 -flto -Wall -Wextra -shared -fPIC \
    -I"$ROOT/src/itachi-hal/include" \
    "$ROOT/src/itachi-fp/src/fp_shim.cpp" \
    $LD_COMMON -L"$NATIVE_LIBS" -lbinder_ndk -llog -ldl \
    -o "$ROOT/stages/stage3_fod_hal/vendor/lib64/libitachi_fp_shim.so"

$CXX $COMMON_FLAGS -pie \
    -I"$ROOT/src/itachi-hal/include" -I"$ROOT/src/itachi-hal" \
    "$ROOT/src/itachi-hal/src/AuthorGate.cpp" \
    "$ROOT/src/itachi-sensors/src/main.cpp" \
    "$ROOT/build/itachi-hal/tweetnacl.o" \
    $LD_COMMON -L"$NATIVE_LIBS" -llog -landroid \
    -o "$ROOT/stages/stage5_wake_gestures/system_ext/bin/itachi-sensors"

echo "=== Stripping all native binaries & shared libs ==="
for b in \
    "$ROOT/stages/stage3_fod_hal/vendor/bin/hw/itachi-fod" \
    "$ROOT/stages/stage4_sofod_aod/vendor/bin/hw/itachi-aod" \
    "$ROOT/stages/stage3_fod_hal/vendor/bin/hw/itachi-vibrator" \
    "$ROOT/stages/stage3_fod_hal/vendor/lib64/libitachi_face_shim.so" \
    "$ROOT/stages/stage3_fod_hal/vendor/lib64/libitachi_fp_shim.so" \
    "$ROOT/stages/stage5_wake_gestures/system_ext/bin/itachi-sensors"; do
    "$STRIP" --strip-all "$b"
done

echo "=== [6/6] Building host itachi-sign + unit tests ==="
gcc -O2 -c "$ROOT/src/itachi-hal/tweetnacl/tweetnacl.c" -o "$ROOT/build/tests/tweetnacl_host.o"
g++ -std=c++20 -O2 -Wall \
    -I"$ROOT/src/itachi-hal/tests/pc_stubs" \
    -I"$ROOT/src/itachi-hal/include" \
    -I"$ROOT/src/itachi-hal" \
    "$ROOT/tools/sign_license.cpp" \
    "$ROOT/build/tests/tweetnacl_host.o" \
    -o "$ROOT/build/itachi-sign"

if [ -f "$SIGNING_KEY" ]; then
    "$ROOT/build/itachi-sign" "$SIGNING_KEY" \
        "$ROOT/stages/stage3_fod_hal/vendor/etc/itachi.lic" \
        "NONE" \
        "$ROOT/stages/stage3_fod_hal/vendor/bin/hw/itachi-fod" \
        "$ROOT/stages/stage4_sofod_aod/vendor/bin/hw/itachi-aod" \
        "$ROOT/stages/stage3_fod_hal/vendor/bin/hw/itachi-vibrator" \
        "$ROOT/stages/stage5_wake_gestures/system_ext/bin/itachi-sensors" \
        "NONE" \
        "NONE"
else
    echo "WARN: Signing key not found at $SIGNING_KEY"
fi

g++ -std=c++20 -O2 -Wall -Wextra -I"$ROOT/src/itachi-hal/include" "$ROOT/src/tests/test_logic.cpp" -o "$ROOT/build/tests/test_logic"
"$ROOT/build/tests/test_logic"

g++ -std=c++20 -O2 -Wall -DITACHI_DEV \
    -I"$ROOT/src/itachi-hal/tests/pc_stubs" \
    -I"$ROOT/src/itachi-hal/include" \
    -I"$ROOT/src/itachi-hal" \
    "$ROOT/build/tests/tweetnacl_host.o" \
    "$ROOT/src/itachi-hal/tests/test_author_gate.cpp" \
    -o "$ROOT/build/tests/test_author_gate"
"$ROOT/build/tests/test_author_gate"

echo "=== Static ELF NEEDED verification ==="
for b in \
    "$ROOT/stages/stage3_fod_hal/vendor/bin/hw/itachi-fod" \
    "$ROOT/stages/stage4_sofod_aod/vendor/bin/hw/itachi-aod" \
    "$ROOT/stages/stage3_fod_hal/vendor/bin/hw/itachi-vibrator" \
    "$ROOT/stages/stage3_fod_hal/vendor/lib64/libitachi_face_shim.so" \
    "$ROOT/stages/stage3_fod_hal/vendor/lib64/libitachi_fp_shim.so" \
    "$ROOT/stages/stage5_wake_gestures/system_ext/bin/itachi-sensors"; do
    echo "--- $(basename "$b") ---"
    "$READELF" -d "$b" | grep -E "NEEDED|SONAME" || true
done

echo "=== Syncing core stages -> rom/ (optional/miuicamera kept separate) ==="
rm -rf "$ROOT/rom"
for s in stage1_props_rro stage2_selinux stage3_fod_hal stage4_sofod_aod stage5_wake_gestures stage7_ram_booster; do
    for part in system system_ext vendor odm; do
        if [ -d "$ROOT/stages/$s/$part" ]; then
            mkdir -p "$ROOT/rom/$part"
            if [ -f "$ROOT/stages/$s/$part/build.prop.append" ] && [ -f "$ROOT/rom/$part/build.prop.append" ]; then
                mv "$ROOT/rom/$part/build.prop.append" "$ROOT/rom/$part/build.prop.append.prev"
                cp -a "$ROOT/stages/$s/$part/." "$ROOT/rom/$part/"
                { cat "$ROOT/rom/$part/build.prop.append.prev"; echo ""; cat "$ROOT/stages/$s/$part/build.prop.append"; } > "$ROOT/rom/$part/build.prop.append"
                rm -f "$ROOT/rom/$part/build.prop.append.prev"
            elif [ -f "$ROOT/stages/$s/$part/etc/selinux/itachi_system_ext_file_contexts" ] && [ -f "$ROOT/rom/$part/etc/selinux/itachi_system_ext_file_contexts" ]; then
                mv "$ROOT/rom/$part/etc/selinux/itachi_system_ext_file_contexts" "$ROOT/rom/$part/etc/selinux/itachi_system_ext_file_contexts.prev"
                cp -a "$ROOT/stages/$s/$part/." "$ROOT/rom/$part/"
                { cat "$ROOT/rom/$part/etc/selinux/itachi_system_ext_file_contexts.prev"; cat "$ROOT/stages/$s/$part/etc/selinux/itachi_system_ext_file_contexts"; } > "$ROOT/rom/$part/etc/selinux/itachi_system_ext_file_contexts"
                rm -f "$ROOT/rom/$part/etc/selinux/itachi_system_ext_file_contexts.prev"
            else
                cp -a "$ROOT/stages/$s/$part/." "$ROOT/rom/$part/"
            fi
        fi
    done
done

echo "=== Generating SHA-256 manifest ==="
(cd "$ROOT/rom" && find . -type f | sort | xargs sha256sum > "$ROOT/SHA256SUMS.txt")
echo "=== BUILD COMPLETE ==="
