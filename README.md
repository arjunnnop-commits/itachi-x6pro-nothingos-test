# itachi-x6pro-nothingos

Native HAL, framework & camera bring-up suite adapting the `itachi-x6pro` fixes for **Nothing OS 5.0 (Android 17, SDK 37)** GSI / Port on **POCO X6 Pro (`duchamp`)**.

## Key Fixes Adapted for Nothing OS 5.0

1. **System Vibrator (`itachi-vibrator`, `vendor/bin/hw/itachi-vibrator`)**:
   - Registers standard AOSP `android.hardware.vibrator.IVibrator/default` (AIDL V2/V3 compat, including `25..30` stubs) over `/sys/bus/i2c/drivers/awinic_haptic/0-005a`.
   - Declares `IVibrator/default` in `vendor/etc/vintf/manifest/itachi_hal_manifest.xml` (`VibratorManagerService` `VintfHalVibratorManager` on Nothing OS requires `IVibrator/default` because Xiaomi vendor only provides `IVibrator/vibratorfeature`).
2. **Optical FOD + LHBM (`libitachi_fp_shim.so` via `vendor.itachi.fp.rc`)**:
   - Hooks `mfp-daemon` `ISession`, `ICancellationSignal`, and `ISessionCallback` (`framework.jar` SDK 37 tx codes: `onError=4`, `onAcquired=3`, `onEnrollmentProgress=5`, `onAuthenticationSucceeded=6`, `onAuthenticationFailed=7`).
   - Sends `IXiaomiFingerprint::extCmd` (`(3,1)`, `(6,0)`, `(4, 1/3)`, `(1,1)`) AND `ITouchFeature::setModeValue(0, 10, 1)` on enroll/authenticate, and re-applies `lcd-backlight` after LHBM release.
3. **Nothing Features (`ro.build.nothing.feature.diff.device.duchamp`) & Static RROs**:
   - Sets `ro.build.nothing.feature.diff.device.duchamp=0x10004800048028d101294000050802000L` enabling `NTF_MTK`, `NTF_DISPLAY_VRR`, `NTF_DISPLAY_IDLE_FPS`, `NTF_TAP_AOD`, `NTF_FP_ARCH`, `NTF_SUPPORT_LOCAL_HBM`, `NTF_VIBRATOR_THREE_INTENSITY`, `NTF_VIBRATE_DURING_CALL`, `NTF_GMS_ADAPTIVE_BRIGHTNESS`, `NTF_COVER_AOD_CLOCK`, `NTF_AOD_WAKE_UP_ALPHA_ANIMATION`, `NTF_PALM_TOUCH_SLEEP`, `NTF_BATTERY_HEALTH`, `NTF_BATTERY_HEALTH_2`, and `NTF_CHARGING_ASSISTANT`.
   - Ships SDK-34 static RROs (`ItachiX6ProFrameworkOverlay.apk`, `ItachiX6ProSystemUIOverlay.apk`, `ItachiX6ProSettingsOverlay.apk`) + `system_ext/overlay/config/config.xml` (preserving stock Nothing Launcher/Gallery/Wallpaper config overlays).
4. **AOD, Off-Screen FOD (10s) & Brightness Fix (`itachi-aod`, `libitachi_fp_shim.so`, `NothingSystemUI`)**:
   - Patches `NothingSystemUI.apk` so single-tap with AOD off draws the FOD icon for **10 seconds** without waking the lockscreen.
   - Fixes post-LHBM / lock-unlock dim brightness via `LHBM_OFF -> REAPPLY_BACKLIGHT` ordering, DDIC `target-16 -> target` backlight kick, and `vendor/etc/displayconfig/display_id_4627039422300187648.xml` (`16ms` ramp cap).
5. **Screen-Off FOD, DT2W, Raise-to-Wake & Pocket Gate (`itachi-fod`, `itachi-sensors`, `goodix_ts.kl`, `itachi-fod-wake.kl`)**:
   - Arms `ITouchFeature` (`mode 10`=FOD, `mode 11`=AOD, `mode 14`=DT2W), adds `/vendor/usr/keylayout/goodix_ts.kl` and `itachi-fod-wake.kl`, plus CPU boost, haptic pulse, and `xiaomi.sensor.pocket` + `xiaomi.sensor.pickup` gating.
6. **Custom Charging (70/80/90%) & Smart Charging (`itachi-charging`)**:
   - `system_ext/bin/itachi-charging` + `system_ext.itachi.charging.rc` bridges Nothing OS `nt_battery_health` (`0=Off`, `1=Smart`, `2=70%`, `3=80%`, `4=90%`) to Xiaomi `/sys/class/power_supply/battery/{input_suspend,night_charging,smart_chg}`.
7. **Audio, Bluetooth, VoLTE/VoWiFi, Nothing Gallery & MTE Off**:
   - Fixes Bluetooth media routing (`audio_policy_configuration_a2dp_offload_disabled.xml`) and call earpiece/speaker routing (`r_submix_audio_policy_configuration_xm.xml`).
   - Enables VoLTE/VoWiFi IMS props, disables MTE (`arm64.memtag.process.system_server=off`), sets `ro.product.{brand,manufacturer}=Nothing` for Nothing Gallery, and removes unused Glyph Light bloat.
8. **Smoothness & Gaming Tuning (`system_ext.itachi.perf.rc` + `build.prop.append`)**:
   - Enables Skia Vulkan (`skiavk` / `skiavkthreaded`), 120Hz SurfaceFlinger phase tuning, `top-app` uclamp latency sensitivity, VM & UFS read-ahead tuning for Dimensity 8300-Ultra.
9. **Face Unlock Compat (`libitachi_face_shim.so` via `vendor.itachi.face.rc`)**:
   - Bridges `mifaced` `IFace/default` V3 `ISession` (`authenticate`/`enroll`/`detectInteraction` -> `*WithContext`).
10. **Enforcing SELinux (`stages/stage2_selinux/`)**:
    - `itachi.cil` verified against Nothing OS 5.0 (`plat_sepolicy.cil` + `34.0` + `vendor_sepolicy.cil`) via `/system/bin/secilc`.
11. **RAM Booster 8 GB (`stages/stage7_ram_booster/`, `tools/patch_nothingsettings.py`, `tools/patch_services_sig.py`)**:
    - Enables Android 17 `mmd` ZRAM + 8 GB writeback, disables conflicting `init.mt6897.rc` `swapon_all`, patches `NothingSettings.apk` (`2/4/8 GB` gates), and applies scoped `services.jar` `verifySignatures` + `system_ext_mac_permissions.xml`.
12. **Optional HyperOS MiuiCamera Pack (separate in `optional/miuicamera/`)**:
    - Excluded by default from `rom/` and `tools/termux_apply_rom.sh` so the core ROM stays clean for **GCam**.

## How to Apply (Termux / Linux)

### 1. Requirements

**On Termux (Android):**
```bash
pkg update -y
pkg install -y git python openjdk-17 apksigner
termux-setup-storage
```
*(Note: `secilc` is automatically detected from `/system/bin/secilc` on Android — no extra install needed.)*

**On Linux / WSL (Ubuntu/Debian):**
```bash
sudo apt update
sudo apt install -y git python3 openjdk-17-jre-headless apksigner secilc
```

### 2. Clone or Update Repo
```bash
git clone https://github.com/arjunnnop-commits/itachi-x6pro-nothingos.git
cd itachi-x6pro-nothingos
chmod +x tools/termux_apply_rom.sh
```

### 3. Prepare Extracted ROM Directory
Your extracted ROM folder (e.g. `~/rom`) should contain:
- `vendor/` *(required)*
- `system/` *(required)*
- `system_ext/` *(required)*
- `product/` *(optional, recommended for Glyph cleanup & SELinux)*
- `odm/` *(optional)*

### 4. Verify & Apply (One-Shot)
```bash
# Dry-run check (verifies tools & partition paths without modifying files)
./tools/termux_apply_rom.sh --rom-dir ~/rom --check

# Apply all core Nothing OS 5.0 fixes (stages 1,2,3,4,5,7; MiuiCamera excluded)
./tools/termux_apply_rom.sh --rom-dir ~/rom
```

If partitions are in separate directories:
```bash
./tools/termux_apply_rom.sh \
  --vendor /path/to/vendor \
  --system /path/to/system \
  --system-ext /path/to/system_ext \
  --product /path/to/product \
  --odm /path/to/odm
```

*(The script automatically creates `~/.itachi/itachi_cam.jks` if no `--ks` is passed, patches & signs `NothingSettings.apk`, `NothingSystemUI.apk`, and `services.jar`, removes Glyph bloat, and recompiles `vendor/etc/selinux/precompiled_sepolicy`.)*

### 5. Repack & Flash
Once `=== NOTHING OS 5.0 ROM BAKE COMPLETE ===` prints, repack your modified partitions (`system`, `system_ext`, `vendor`, `product`) into images/`super.img`/flashable zip and flash.

### Optional: Rebuild Native Binaries or Add MiuiCamera
```bash
# Rebuild all ARM64 binaries, sync stages -> rom/, verify ELFs, run unit tests (Linux/WSL with NDK)
./build.sh

# (Optional) Apply HyperOS MiuiCamera pack separately (not needed for GCam)
./optional/miuicamera/apply_miuicamera.sh --rom-dir ~/rom [--cam-apk /path/to/MiuiCamera.apk]
```
