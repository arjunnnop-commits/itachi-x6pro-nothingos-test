# Architecture — itachi-x6pro-nothingos

Target: POCO X6 Pro (`duchamp`) running Nothing OS 5.0 (`C5.0-261112-1938`, Android 17 SDK 37, Kernel 6.1.138).

## Key Differences from ColorOS (`itachi-x6pro`)

| Component | ColorOS 16/17 | Nothing OS 5.0 (`duchamp`) |
| --- | --- | --- |
| Display/Touch vendor bridge | Oplus `IDisplayPanelFeature` + `IOplusTouch` (`itachi-hal`) | Not needed — Nothing SystemUI uses standard AOSP UDFPS + `NtFeatures` (`diff.device.duchamp`) |
| FOD HAL state sync | `libitachi_fp_shim.so` + `itachi-hal` Oplus tx `1019`/`1002` | `libitachi_fp_shim.so` drives `IXiaomiFingerprint::extCmd` + `ITouchFeature::setModeValue(0,10,1)` directly; fixed SDK 37 `ISessionCallback` tx (`onError=4`, `onEnrollProgress=5`, `onAuthSucceeded=6`, `onAuthFailed=7`) |
| Vibrator | `IVibrator/default` + `IOplusVibrator` | `IVibrator/default` (`itachi-vibrator` AIDL V2 + PWLE V2 `25..30` stubs) + `itachi_hal_manifest.xml` |
| Wake Gestures | `/vendor/usr/keylayout/goodix_ts.kl` + `KEY_F4` single tap | `goodix_ts.kl` (`143`/`338` `WAKEUP`) + `itachi-fod` (`ITouchFeature` `10/11/14`, `KEY_GOTO` pass-through) |
| SELinux compilation | Explicit `34.0.cil` | Explicit `plat_sepolicy_vers.txt` (`34.0`) excluding `system_ext_sepolicy_oem.cil` |
