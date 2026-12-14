# Optional HyperOS MiuiCamera Pack (`optional/miuicamera`)

All HyperOS MiuiCamera fixes are isolated in this folder and are **NOT** applied by default in `rom/` or `tools/termux_apply_rom.sh`, so users preferring **GCam** get a completely clean stock camera stack.

## Contents

- `overlay/`
  - `system/bin/cameraserver`: 64MP Pro mode green-image fix.
  - `system_ext/etc/permissions/privapp-permissions-itachi-miuicamera.xml`: Nothing OS 5.0 priv-app permissions (`DUMP`, `TURN_SCREEN_ON`, etc.) preventing `system_server` bootloop.
  - `system_ext/etc/selinux/itachi_system_ext_file_contexts`: SELinux labels for `MiuiCamera`.
  - `vendor/build.prop.append`: `ro.product.mod_device=duchamp`, `vendor.camera.aux.packagelist`, `persist.vendor.camera.privapp.list`.
- `patch_miuicamera.py`: Bytecode patcher for `MiuiCamera.apk` (`6.4.000540.0`) — gate bypass, Leica/60fps unlock, 16MP selfie QCFA, `SoftwareCodecReprocessor` redirect & image closing, per-camera NV12 (Rear) / NV21 (Front) color fix, `Ln4/o;.run()` EXIF + MediaStore orientation fix (with & without watermark, zero `~2.jpg` duplicates), flash QuickView save fix, Front Portrait `initPreviewDecoders` stall fix, and `switchToOffline` crash bypass.
- `patch_awb_core.py`: 4-byte AArch64 fix for `/vendor/lib64/mt6897/lib3a.awb.core.so` (`awb_initialize_done` `0x233fc`) preventing `camerahalserver` `AWBThread` NULL-deref `SIGSEGV` during Selfie Torch.
- `patch_frontbokeh_json.py`: Reduces `/odm/etc/camera/xiaomi/frontbokehsnapshot.json` to 1 output sink (`SinkBuffer0`) so `Mibokehplugin::processRequest()` runs `ProcessBokehOnly` cleanly instead of out-of-bounds / green frames.
- `apply_miuicamera.sh`: Standalone installer/patcher.

## Usage (Optional)

```bash
./optional/miuicamera/apply_miuicamera.sh --rom-dir /path/to/rom_root [--cam-apk /path/to/MiuiCamera.apk]
```
