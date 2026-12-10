#!/system/bin/sh
# live_test_nos3.sh — Mount RRO + restart mifaced with shim + soft restart zygote (NO adb reboot!)
DIR=/data/local/tmp/itachi_nos
KSU=/data/adb/ksu/bin

echo "=== [1] Overlay /system_ext/overlay & install RRO ==="
if ! grep -q " /system_ext/overlay overlay " /proc/mounts; then
    mkdir -p /dev/ov_sysover/upper /dev/ov_sysover/work
    mount -t overlay overlay -o lowerdir=/system_ext/overlay,upperdir=/dev/ov_sysover/upper,workdir=/dev/ov_sysover/work /system_ext/overlay
fi
cp "$DIR/ItachiX6ProFrameworkOverlay.apk" /system_ext/overlay/ItachiX6ProFrameworkOverlay.apk
chmod 0644 /system_ext/overlay/ItachiX6ProFrameworkOverlay.apk
chcon u:object_r:system_file:s0 /system_ext/overlay/ItachiX6ProFrameworkOverlay.apk 2>/dev/null || true

echo "=== [2] Restart mifaced with /vendor/lib64/libitachi_face_shim.so ==="
pkill -9 -x mifaced 2>/dev/null || true
sleep 1
LD_PRELOAD=/vendor/lib64/libitachi_face_shim.so /vendor/bin/hw/mifaced >/data/local/tmp/miface.log 2>&1 </dev/null &
sleep 1
service check android.hardware.biometrics.face.IFace/default

echo "=== [3] Verify all 4 daemons alive before zygote restart ==="
ps -ef | grep -E 'mfp-daemon|mifaced|itachi-' | grep -v grep

echo "=== [4] Soft-restart zygote (NO bootloader reboot) ==="
setprop ctl.restart zygote
