# itachi-x6pro-nothingos

Native HAL, framework & camera bring-up suite adapting the `itachi-x6pro` fixes for **Nothing OS 5.0 (Android 17, SDK 37)** GSI / Port on **POCO X6 Pro 5G (`duchamp`)**.

- **Author:** `@yooitachiijod`
- **License:** Apache-2.0

---

## Quick Start (3 Commands — Termux / Linux)

1. Download `itachi_nos_apply.sh` and `itachi_nos_apply.sh.sha256` from the [Releases](../../releases) page (never pipe `curl | bash` into root).
2. Run these 3 commands:

```bash
sha256sum -c itachi_nos_apply.sh.sha256
bash itachi_nos_apply.sh --check
bash itachi_nos_apply.sh --backup
```

Full Hinglish + English guide (DSU notes, post-boot ADB checks, troubleshooting, rollback): **[docs/APPLY_GUIDE.md](docs/APPLY_GUIDE.md)** (and [APPLY_GUIDE.md](APPLY_GUIDE.md) for repo/WSL scripts).

---

## Key Fixes Adapted for Nothing OS 5.0

1. **System Vibrator (`itachi-vibrator`, `vendor/bin/hw/itachi-vibrator`)**:
   - Registers standard AOSP `android.hardware.vibrator.IVibrator/default` (AIDL V2/V3 compat, including `25..30` stubs) over `/sys/bus/i2c/drivers/awinic_haptic/0-005a`.
   - Declares `IVibrator/default` in `vendor/etc/vintf/manifest/itachi_hal_manifest.xml` with `vendor_configs_file` context.
2. **Optical FOD + LHBM (`libitachi_fp_shim.so` via `vendor.itachi.fp.rc`)**:
   - Hooks `mfp-daemon` `ISession`, `ICancellationSignal`, and `ISessionCallback` (`framework.jar` SDK 37 tx codes: `onError=4`, `onAcquired=3`, `onEnrollmentProgress=5`, `onAuthenticationSucceeded=6`, `onAuthenticationFailed=7`).
   - Sends `IXiaomiFingerprint::extCmd` (`(3,1)`, `(6,0)`, `(4, 1/3)`, `(1,1)`) AND `ITouchFeature::setModeValue(0, 10, 1)`, and re-applies `lcd-backlight` after LHBM release.
3. **Nothing Features (`ro.build.nothing.feature.diff.device.duchamp`), Device Name & Static RROs**:
   - Sets `ro.build.nothing.feature.diff.device.duchamp=0x10004800048028d101294000050802000L` plus static SDK-34 RROs (`ItachiX6ProFrameworkOverlay.apk`, `ItachiX6ProSystemUIOverlay.apk`, `ItachiX6ProSettingsOverlay.apk`) and `system_ext/overlay/config/config.xml`.
   - Sets `ro.product.brand_device_name=POCO X6 Pro 5G` and `ro.vendor.brand_device_name=POCO X6 Pro 5G` alongside `ro.product.marketname=POCO X6 Pro 5G` *(experimental / needs device test on clean DSU install)*.
4. **AOD, Off-Screen FOD (10s) & Brightness Fix (`itachi-aod`, `libitachi_fp_shim.so`, `NothingSystemUI`)**:
   - By default patches `NothingSystemUI.apk` (`classes12.dex` + `classes16.dex`) and 16KB-aligns it **without re-signing** (preserves stock `META-INF/` + `APK Sig Block 42` platform signature; use `--sign-sysui` only if explicit re-sign is needed) so single-tap with AOD off draws the FOD icon for **10 seconds** without waking the lockscreen.
   - Fixes post-LHBM / lock-unlock dim brightness via `LHBM_OFF -> REAPPLY_BACKLIGHT` ordering and `vendor/etc/displayconfig/display_id_4627039422300187648.xml`.
5. **Screen-Off FOD, DT2W, Raise-to-Wake & Pocket Gate (`itachi-fod`, `itachi-sensors`, `goodix_ts.kl`, `itachi-fod-wake.kl`)**:
   - Arms `ITouchFeature` (`10`=FOD, `11`=AOD, `14`=DT2W), adds `goodix_ts.kl` and `itachi-fod-wake.kl`, FOD haptic pulse (`O_WRONLY` sysfs fix — *experimental / needs device test*), CPU boost, and `xiaomi.sensor.pocket` + `xiaomi.sensor.pickup` (`wake_gesture_enabled` Settings toggle sync — *experimental / needs device test*).
6. **Custom Charging (70/80/90%) & Smart Charging (`itachi-charging`)**:
   - Bridges Nothing OS `nt_battery_health` (`0=Off`, `1=Smart`, `2=70%`, `3=80%`, `4=90%`) to `/sys/class/power_supply/battery/{input_suspend,night_charging,smart_chg}`.
7. **Audio, Bluetooth, VoLTE/VoWiFi, Nothing Gallery & MTE Off**:
   - Fixes Bluetooth A2DP offload routing, call earpiece/speaker routing, VoLTE/VoWiFi IMS props, MTE off, Nothing brand/manufacturer props for Nothing Gallery, and removes unused Glyph bloat.
8. **Smoothness, Dexopt & Gaming Tuning (`system_ext.itachi.perf.rc` + `build.prop.append`)**:
   - Enables Skia Vulkan (`skiavk` / `skiavkthreaded`), 120Hz SurfaceFlinger phase tuning, `top-app` uclamp, UFS/VM tuning, plus `pm.dexopt.first-boot=speed` / `pm.dexopt.boot-after-ota=speed` / `pm.dexopt.install=speed-profile` *(experimental / needs device test for first-boot black-screen timing)*.
9. **Face Unlock Compat (`libitachi_face_shim.so` via `vendor.itachi.face.rc`)**:
   - Bridges `mifaced` `IFace/default` V3 `ISession`.
10. **Enforcing SELinux (`stages/stage2_selinux/`)**:
    - `itachi.cil` includes DSU-observed `itachi_hal` / `system_server` permissions (`secilc`-compiled cleanly against DSU CILs; *Enforcing runtime behavior experimental / needs device test*).
11. **RAM Booster 8 GB (`stages/stage7_ram_booster/`, `tools/patch_nothingsettings.py`, `tools/patch_services_sig.py`)**:
    - Enables Android 17 `mmd` ZRAM + 8 GB writeback, patches `NothingSettings.apk` (`2/4/8 GB`), and patches `services.jar` (`verifySignatures`, `ScanPackageUtils.applyPolicy`, `AppIdPermissionPolicy.shouldGrantPermissionBySignature`) strictly for exact `com.android.settings` and `com.android.systemui` *(exact-match update experimental / needs device test)*.
12. **Honest Attribution Gate (`AuthorGate`) & Optional MiuiCamera Pack (`optional/miuicamera/`)**:
    - Daemons verify `ro.itachi.author` & `ro.itachi.project` cleanly with descriptive error logs (no unused dead license file). MiuiCamera stays excluded by default for GCam.
