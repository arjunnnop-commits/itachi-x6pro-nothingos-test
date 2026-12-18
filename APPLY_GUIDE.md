# Nothing OS 5.0 Apply Guide

The maintained Hinglish + English guide for the single-file installer (`itachi_nos_apply.sh`), DSU workflow, post-boot ADB checks, troubleshooting, and `UNVERIFIED` / experimental status is now in:

-> **[docs/APPLY_GUIDE.md](docs/APPLY_GUIDE.md)**

---

## Direct Script Usage (`tools/termux_apply_rom.sh` — Advanced / Linux / WSL)

If you cloned the full repo instead of using a Release single-file `itachi_nos_apply.sh`:

```bash
# 1. Dry-run preflight check (verifies python3, keytool, apksigner, secilc + partition dirs)
./tools/termux_apply_rom.sh --rom-dir ~/rom --check

# 2. Bake core stages (1,2,3,4,5,7; patches NothingSystemUI.apk WITHOUT re-signing; MiuiCamera excluded)
./tools/termux_apply_rom.sh --rom-dir ~/rom --backup

# Optional: skip SystemUI patch, or opt into re-signing NothingSystemUI.apk
./tools/termux_apply_rom.sh --rom-dir ~/rom --skip-sysui --backup
./tools/termux_apply_rom.sh --rom-dir ~/rom --sign-sysui --backup

# Optional: restore modified/added files from backup
./tools/termux_apply_rom.sh --rom-dir ~/rom --restore
```

### What `termux_apply_rom.sh` Currently Does
- Applies core stages `1,2,3,4,5,7` (`ro.product.brand_device_name` / `ro.vendor.brand_device_name`, RROs, SELinux `itachi.cil`, HALs/shims, AOD/FOD/wake gestures, charging bridge, RAM Booster).
- `--check` validates required host tools (`python3`, `keytool`, `apksigner`, and `secilc` unless `--skip-sepolicy`) as well as ROM partition directories.
- Keystore password can be configured via `--ks-pass` / `--ks-key-pass` or `ITACHI_KS_PASS` / `ITACHI_KS_KEY_PASS` (auto-generates `~/.itachi/itachi_cam.jks` if `--ks` is omitted).
- Patches, 16KB-aligns, and signs `NothingSettings.apk` (Stage 7 RAM Booster). `NothingSystemUI.apk` is patched & 16KB-aligned in-place **without re-signing** (preserves stock `META-INF/` + `APK Sig Block 42` signature; pass `--sign-sysui` only if re-signing is wanted, or `--skip-sysui` to skip).
- Patches `services.jar` (`PackageManagerServiceUtils.verifySignatures`, `ScanPackageUtils.applyPolicy`, and `AppIdPermissionPolicy.shouldGrantPermissionBySignature`) strictly scoped to exact `com.android.settings` and `com.android.systemui`, plus updates `system_ext_mac_permissions.xml` and cleans stale `oat/` directories.
- Native daemons use an honest property-based attribution check (`AuthorGate`, checking `ro.itachi.author` and `ro.itachi.project`) without unused `itachi.lic` signature files.
- Recompiles `vendor/etc/selinux/precompiled_sepolicy` with `itachi.cil` unless `--skip-sepolicy` is passed.
- Keeps **MiuiCamera excluded** by default (opt-in via `--with-miuicamera` or `./optional/miuicamera/apply_miuicamera.sh`).

### Rebuild Native Binaries & Verify Repo Sync (Linux / WSL)
```bash
./build.sh
python3 tools/check_sync.py --show-elf-hashes
bash tools/build_single_script.sh
```
