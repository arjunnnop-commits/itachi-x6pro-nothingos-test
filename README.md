# itachi-x6pro-nothingos

Native HAL, framework & camera bring-up suite adapting the `itachi-x6pro` fixes for **Nothing OS 5.0 (Android 17, SDK 37)** GSI / Port on **POCO X6 Pro (`duchamp`)**.

## Key Fixes Adapted for Nothing OS 5.0

1. **System Vibrator (`itachi-vibrator`, `vendor/bin/hw/itachi-vibrator`)**:
   - Registers standard AOSP `android.hardware.vibrator.IVibrator/default` (AIDL V2/V3 compat, including `25..30` stubs) over `/sys/bus/i2c/drivers/awinic_haptic/0-005a`.
   - Declares `IVibrator/default` in `vendor/etc/vintf/manifest/itachi_hal_manifest.xml` (`VibratorManagerService` `VintfHalVibratorManager` on Nothing OS requires `IVibrator/default` because Xiaomi vendor only provides `IVibrator/vibratorfeature`).
2. **Optical FOD + LHBM (`libitachi_fp_shim.so` via `vendor.itachi.fp.rc`)**:
   - Hooks `mfp-daemon` `ISession`, `ICancellationSignal`, and `ISessionCallback` (`framework.jar` SDK 37 tx codes: `onError=4`, `onAcquired=3`, `onEnrollmentProgress=5`, `onAuthenticationSucceeded=6`, `onAuthenticationFailed=7`).
   - Sends `IXiaomiFingerprint::extCmd` (`(3,1)`, `(6,0)`, `(4, 1/3)`, `(1,1)`) AND `ITouchFeature::setModeValue(0, 10, 1)` on enroll/authenticate, and re-applies `lcd-backlight` after LHBM release.
3. **Nothing Features (`ro.build.nothing.feature.diff.device.duchamp`) & Framework RRO**:
   - Adds `ro.build.nothing.feature.diff.device.duchamp=0x10004800048008d001294000040802000L` enabling `NTF_MTK`, `NTF_DISPLAY_VRR`, `NTF_DISPLAY_IDLE_FPS`, `NTF_TAP_AOD`, `NTF_FP_ARCH`, `NTF_SUPPORT_LOCAL_HBM`, `NTF_VIBRATOR_THREE_INTENSITY`, `NTF_VIBRATE_DURING_CALL`, `NTF_GMS_ADAPTIVE_BRIGHTNESS`, `NTF_COVER_AOD_CLOCK`, `NTF_AOD_WAKE_UP_ALPHA_ANIMATION`, and `NTF_PALM_TOUCH_SLEEP` while keeping `NTF_PACMAN=0` and `NTF_ARCSOFT_FACE_RECOGNITION=0`.
   - Ships static RRO `/system_ext/overlay/ItachiX6ProFrameworkOverlay.apk` (`config_dozeAlwaysOnDisplayAvailable`, `config_automatic_brightness_available`, `config_dozeComponent`).
4. **3-sec AOD & Wake Backlight (`itachi-aod`)**:
   - Polls `IPowerManager::isInteractive()` (verified tx `21` on Nothing OS Android 17 `framework.jar`), drives `/sys/class/mi_display/disp-DSI-0/doze_brightness` cleanly during DOZE, and re-applies `lcd-backlight` on wake.
5. **Screen-Off FOD, DT2W, Raise-to-Wake & Pocket Gate (`itachi-fod`, `itachi-sensors`, `goodix_ts.kl`, `itachi-fod-wake.kl`)**:
   - Arms `ITouchFeature` (`mode 10`=FOD, `mode 11`=AOD, `mode 14`=DT2W), adds `/vendor/usr/keylayout/goodix_ts.kl` (`key 143 WAKEUP`, `key 338 WAKEUP`) and `itachi-fod-wake.kl` (`key 142 SLEEP`, `key 143 WAKEUP`, `key 144 WAKEUP`, `key 249 F13`).
   - Dispatches single-tap (`354` and AOD `BTN_TOUCH`) via `scanCode 143` (`PhoneWindowManager` -> `onSystemKeyPressed(1002)` -> `DozeTriggersEx.handleSingleTapEvent()`) and DT2W/FOD wake via `scanCode 144` / `249`, plus CPU boost, haptic pulse, and `xiaomi.sensor.pocket` + `xiaomi.sensor.pickup` gating.
6. **Face Unlock Compat (`libitachi_face_shim.so` via `vendor.itachi.face.rc`)**:
   - Bridges `mifaced` `IFace/default` V3 `ISession` (`authenticate`/`enroll`/`detectInteraction` -> `*WithContext`).
7. **Enforcing SELinux (`stages/stage2_selinux/`)**:
   - `itachi.cil` verified against Nothing OS 5.0 (`plat_sepolicy.cil` + `34.0` + `vendor_sepolicy.cil`) via on-device `/system/bin/secilc` (including `mmd_setup` `sysfs_loop` access for 8 GB ZRAM writeback).
8. **MiuiCamera (`stages/stage6_camera/`, `tools/patch_miuicamera.py`)**:
   - Ships Nothing OS 5.0 `privapp-permissions-itachi-miuicamera.xml` including `android.permission.DUMP` and `android.permission.TURN_SCREEN_ON` (required by `AppIdPermissionPolicy` to prevent `system_server` bootloop when installing `com.android.camera` in `/system_ext/priv-app/MiuiCamera`).
   - Sets camera props (`ro.product.mod_device=duchamp`, `vendor.camera.aux.packagelist`, `persist.vendor.camera.privapp.list=com.android.camera`).
   - Patches `MiuiCamera.apk` (`6.4.000540.0`) gate-free, fixes `SoftwareCodecReprocessor` redirect & image closing, fixes Portrait DepthReader format, and fixes `Ln4/o;.run()` (`ParallelSaveRequest`) so 0-EXIF reprocessed JPEGs inherit `mOrientation` (`EXIF 0x112` + MediaStore `orientation`) with upright display angles.
9. **RAM Booster 8 GB (`stages/stage7_ram_booster/`, `tools/patch_nothingsettings.py`, `tools/patch_services_sig.py`)**:
   - Enables Android 17 `mmd` ZRAM + writeback (`mmd.zram.enabled=true`, `mmd.zram.size=100%`, `mmd.zram.writeback.enabled=true`, `persist.sys.zramwriteback_enable=true`, `persist.sys.zramwriteback_disk_init=1`, `persist.sys.zramwriteback_size=8589934592`).
   - Syncs `mmd.status.zram.writeback.device_size` -> `persist.sys.zramwriteback_last_successful_size` via `system_ext/etc/init/system_ext.itachi.zram.rc` (for Nothing OS RAM Booster UI & About phone `+ 8 GB` display) and disables the conflicting early `swapon_all` in `vendor/etc/init/hw/init.mt6897.rc`.
   - Patches `NothingSettings.apk` (`RamExpandForMemorySizePreferenceController.refreshUi`) free-space thresholds from `10/15/20 GiB` to `2/4/8 GiB` so `2 GB`, `4 GB`, and `8 GB` remain selectable on both DSU (~14 GB free) and full flash, preserving `META-INF/services/*` (`kotlinx.coroutines`), and applies scoped `PackageManagerServiceUtils.verifySignatures` + `system_ext_mac_permissions.xml` (`platform`) support.

## Build & ROM Integration

```bash
# Build all ARM64 binaries, sync stages -> rom/, verify ELFs, run unit tests
./build.sh

# Bake all 7 stages into extracted Nothing OS 5.0 ROM partitions
# (auto-patches/signs MiuiCamera.apk, NothingSettings.apk, services.jar & precompiled_sepolicy)
./tools/termux_apply_rom.sh --rom-dir /path/to/rom_root [--cam-apk /path/to/MiuiCamera.apk]
```
