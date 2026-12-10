#!/system/bin/sh
# live_test_nos.sh — Safe live injector on Nothing OS 5.0 (NO adb reboot)
DIR=/data/local/tmp/itachi_nos
KSU=/data/adb/ksu/bin

echo "=== [1] Props via resetprop ==="
$KSU/resetprop -n ro.itachi.author "@yooitachiijod"
$KSU/resetprop -n ro.itachi.project "itachi-x6pro-nothingos"
$KSU/resetprop -n ro.itachi.version "1.0.0"
$KSU/resetprop -n ro.build.nothing.feature.diff.device.duchamp "0x10004800048008d001294000040802000L"
$KSU/resetprop -n vendor.fingerprint.aidl.support "1"
$KSU/resetprop -n persist.vendor.fingerprint.type "udfps_optical"
$KSU/resetprop -n persist.vendor.fingerprint.sensor_type "optical"
$KSU/resetprop -n persist.vendor.fingerprint.fod.enable "true"
$KSU/resetprop -n persist.vendor.sys.fp.fod.optimize "true"
$KSU/resetprop -n persist.vendor.sys.fp.fod.lhbmoffafterresult "1"
$KSU/resetprop -n persist.sys.fp.fod.screenoff "true"

echo "=== [2] Overlay /vendor/etc + /vendor/usr ==="
if grep -q overlay /proc/filesystems; then
    mkdir -p /data/local/tmp/ov_etc/upper /data/local/tmp/ov_etc/work
    if ! grep -q " /vendor/etc overlay " /proc/mounts; then
        mount -t overlay overlay -o lowerdir=/vendor/etc,upperdir=/data/local/tmp/ov_etc/upper,workdir=/data/local/tmp/ov_etc/work /vendor/etc
    fi
    cp "$DIR/itachi.lic" /vendor/etc/itachi.lic
    chmod 0644 /vendor/etc/itachi.lic
    mkdir -p /vendor/etc/vintf/manifest
    cp "$DIR/itachi_hal_manifest.xml" /vendor/etc/vintf/manifest/itachi_hal_manifest.xml
    chmod 0644 /vendor/etc/vintf/manifest/itachi_hal_manifest.xml
else
    echo "WARN: overlayfs not in /proc/filesystems"
fi

echo "=== [3] Haptic sysfs permissions ==="
for f in activate activate_mode duration gain; do
    chown system:system "/sys/bus/i2c/drivers/awinic_haptic/0-005a/$f" 2>/dev/null
    chmod 0664 "/sys/bus/i2c/drivers/awinic_haptic/0-005a/$f" 2>/dev/null
done

echo "=== [4] Restart mfp-daemon with libitachi_fp_shim.so ==="
stop mfp-daemon 2>/dev/null || true
pkill -9 -f mfp-daemon 2>/dev/null || true
sleep 1
chmod 0755 "$DIR/libitachi_fp_shim.so" "$DIR/itachi-vibrator" "$DIR/itachi-fod" "$DIR/itachi-aod" "$DIR/itachi-sensors"
chcon u:object_r:vendor_file:s0 "$DIR/libitachi_fp_shim.so" "$DIR/itachi-vibrator" "$DIR/itachi-fod" "$DIR/itachi-aod" 2>/dev/null || true
LD_PRELOAD="$DIR/libitachi_fp_shim.so" /vendor/bin/hw/mfp-daemon >/data/local/tmp/mfp.log 2>&1 </dev/null &
sleep 1

echo "=== [5] Start itachi daemons ==="
pkill -9 -f itachi-vibrator 2>/dev/null || true
pkill -9 -f itachi-fod 2>/dev/null || true
pkill -9 -f itachi-aod 2>/dev/null || true
pkill -9 -f itachi-sensors 2>/dev/null || true

"$DIR/itachi-vibrator" >/data/local/tmp/vib.log 2>&1 </dev/null &
"$DIR/itachi-fod"      >/data/local/tmp/fod.log 2>&1 </dev/null &
"$DIR/itachi-aod"      >/data/local/tmp/aod.log 2>&1 </dev/null &
"$DIR/itachi-sensors"  >/data/local/tmp/sen.log 2>&1 </dev/null &
sleep 2

echo "=== [6] Status check ==="
ps -ef | grep -E 'mfp-daemon|itachi-' | grep -v grep
service check android.hardware.vibrator.IVibrator/default
service check android.hardware.biometrics.fingerprint.IFingerprint/default
getprop sys.touch.fod_en.enable
getprop ro.itachi.project
logcat -d -s itachi-fp itachi-fod itachi-aod itachi-vibrator itachi-sensors AuthorGate | tail -n 35
