#!/system/bin/sh
DIR=/data/local/tmp/itachi_nos
echo "=== Stop init-managed mfp-daemon & vendor.miface ==="
stop mfp-daemon 2>/dev/null || true
stop vendor.miface 2>/dev/null || true
stop odm.miface 2>/dev/null || true
pkill -9 -x mfp-daemon 2>/dev/null || true
LD_PRELOAD=/vendor/lib64/libitachi_fp_shim.so /vendor/bin/hw/mfp-daemon >/data/local/tmp/mfp.log 2>&1 </dev/null &
pkill -9 -x mifaced 2>/dev/null || true
LD_PRELOAD=/vendor/lib64/libitachi_face_shim.so /vendor/bin/hw/mifaced >/data/local/tmp/miface.log 2>&1 </dev/null &
pkill -9 -x itachi-vibrator 2>/dev/null || true
pkill -9 -x itachi-fod 2>/dev/null || true
pkill -9 -x itachi-aod 2>/dev/null || true
pkill -9 -x itachi-sensors 2>/dev/null || true

echo "=== Start itachi daemons ==="
chmod 0755 "$DIR/itachi-vibrator" "$DIR/itachi-fod" "$DIR/itachi-aod" "$DIR/itachi-sensors"
"$DIR/itachi-vibrator" >/data/local/tmp/vib.log 2>&1 </dev/null &
"$DIR/itachi-fod" >/data/local/tmp/fod.log 2>&1 </dev/null &
"$DIR/itachi-aod" >/data/local/tmp/aod.log 2>&1 </dev/null &
"$DIR/itachi-sensors" >/data/local/tmp/sen.log 2>&1 </dev/null &
sleep 3

ps -ef | grep -E 'mfp-daemon|mifaced|itachi-' | grep -v grep
service check android.hardware.biometrics.fingerprint.IFingerprint/default
service check android.hardware.biometrics.face.IFace/default
service check android.hardware.vibrator.IVibrator/default
logcat -d -s itachi-fp itachi-face itachi-vibrator itachi-fod itachi-aod itachi-sensors | tail -n 25
