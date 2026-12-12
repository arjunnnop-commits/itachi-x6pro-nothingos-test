#!/system/bin/sh
# log_brightness.sh — Sample lcd-backlight, brightness_clone, and doze_brightness every 20ms
# Usage (on device as root):
#   sh log_brightness.sh [duration_sec] [out_file]
# Default: 15s -> /data/local/tmp/brightness_20ms.log
# Author: @yooitachiijod
# License: Apache-2.0

DUR_SEC="${1:-15}"
OUT="${2:-/data/local/tmp/brightness_20ms.log}"
SAMPLES=$((DUR_SEC * 50))

LCD="/sys/class/leds/lcd-backlight/brightness"
CLONE="/sys/class/mi_display/disp-DSI-0/brightness_clone"
DOZE="/sys/class/mi_display/disp-DSI-0/doze_brightness"

echo "# sample_idx,uptime_ms,lcd_backlight,brightness_clone,doze_brightness" > "$OUT"
echo "Logging brightness every 20ms for ${DUR_SEC}s (${SAMPLES} samples) -> $OUT"
echo "Now: lock screen, wait 2s, then unlock (FOD / power / DT2W / tap-to-show)..."

i=0
while [ "$i" -lt "$SAMPLES" ]; do
    t_ms=$(cut -d' ' -f1 /proc/uptime)
    lcd=$(cat "$LCD" 2>/dev/null || echo -1)
    cln=$(cat "$CLONE" 2>/dev/null || echo -1)
    doz=$(cat "$DOZE" 2>/dev/null || echo -1)
    echo "$i,$t_ms,$lcd,$cln,$doz" >> "$OUT"
    i=$((i + 1))
    sleep 0.02
done

echo "=== Done: $OUT ==="
echo "=== Summary (min/max lcd while clone > 0 and doze == 0) ==="
awk -F, 'NR>1 && $5==0 && $4>0 { if (min=="" || $3<min) min=$3; if ($3>max) max=$3; n++ } END { printf("samples=%d min_lcd=%s max_lcd=%s\n", n+0, min, max) }' "$OUT"
