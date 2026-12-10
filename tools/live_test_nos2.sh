#!/system/bin/sh
DIR=/data/local/tmp/itachi_nos
KSU=/data/adb/ksu/bin

echo "=== [1] Overlay /vendor/etc, /vendor/lib64, /system/usr/keylayout via /dev tmpfs ==="
for spec in \
    "etc:/vendor/etc" \
    "lib64:/vendor/lib64" \
    "kl:/system/usr/keylayout"; do
    name="${spec%%:*}"
    mnt="${spec#*:}"
    if ! grep -q " $mnt overlay " /proc/mounts; then
        mkdir -p "/dev/ov_$name/upper" "/dev/ov_$name/work"
        mount -t overlay overlay -o "lowerdir=$mnt,upperdir=/dev/ov_$name/upper,workdir=/dev/ov_$name/work" "$mnt"
    fi
done

cp "$DIR/itachi.lic" /vendor/etc/itachi.lic && chmod 0644 /vendor/etc/itachi.lic
mkdir -p /vendor/etc/vintf/manifest
cp "$DIR/itachi_hal_manifest.xml" /vendor/etc/vintf/manifest/itachi_hal_manifest.xml && chmod 0644 /vendor/etc/vintf/manifest/itachi_hal_manifest.xml
cp "$DIR/libitachi_fp_shim.so" /vendor/lib64/libitachi_fp_shim.so && chmod 0644 /vendor/lib64/libitachi_fp_shim.so
cp "$DIR/libitachi_face_shim.so" /vendor/lib64/libitachi_face_shim.so && chmod 0644 /vendor/lib64/libitachi_face_shim.so
cp "$DIR/goodix_ts.kl" /system/usr/keylayout/goodix_ts.kl && chmod 0644 /system/usr/keylayout/goodix_ts.kl

chcon u:object_r:vendor_configs_file:s0 /vendor/etc/itachi.lic /vendor/etc/vintf/manifest/itachi_hal_manifest.xml 2>/dev/null || true
chcon u:object_r:vendor_file:s0 /vendor/lib64/libitachi_fp_shim.so /vendor/lib64/libitachi_face_shim.so 2>/dev/null || true
chcon u:object_r:system_file:s0 /system/usr/keylayout/goodix_ts.kl 2>/dev/null || true

echo "=== [2] Restart mfp-daemon with /vendor/lib64/libitachi_fp_shim.so ==="
stop mfp-daemon 2>/dev/null || true
pkill -9 -f mfp-daemon 2>/dev/null || true
sleep 1
logcat -c
LD_PRELOAD=/vendor/lib64/libitachi_fp_shim.so /vendor/bin/hw/mfp-daemon >/data/local/tmp/mfp.log 2>&1 </dev/null &
sleep 2

echo "=== [3] Verify services & logs ==="
service check android.hardware.biometrics.fingerprint.IFingerprint/default
service check vendor.xiaomi.hardware.fingerprintextension.IXiaomiFingerprint/default
service check android.hardware.vibrator.IVibrator/default
cat /data/local/tmp/mfp.log
logcat -d -s itachi-fp itachi-fod itachi-vibrator itachi-aod mfp-daemon | tail -n 30
