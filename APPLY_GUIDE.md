# Nothing OS 5.0 Apply Guide (Termux & Linux/WSL)

Step-by-step guide to bake all `itachi-x6pro-nothingos` fixes into an extracted Nothing OS 5.0 ROM for **POCO X6 Pro (`duchamp`)** using `tools/termux_apply_rom.sh`.

---

## 1. Requirements

### Termux (Android)
```bash
pkg update -y
pkg install -y git python openjdk-17 apksigner
termux-setup-storage
```
> **Note:** `secilc` does not need to be installed separately on Termux — the script automatically uses Android's built-in `/system/bin/secilc`.

### Linux / WSL (Ubuntu / Debian)
```bash
sudo apt update
sudo apt install -y git python3 openjdk-17-jre-headless apksigner secilc
```

---

## 2. Clone or Update the Repo

```bash
git clone https://github.com/arjunnnop-commits/itachi-x6pro-nothingos.git
cd itachi-x6pro-nothingos
chmod +x tools/termux_apply_rom.sh
```

If already cloned:
```bash
cd itachi-x6pro-nothingos
git pull
```

---

## 3. Prepare Extracted ROM Folder

Extract your ROM partitions into one root folder (for example `~/rom`) with this layout:
- `vendor/` *(required)*
- `system/` *(required)*
- `system_ext/` *(required)*
- `product/` *(optional, recommended for Glyph cleanup & SELinux)*
- `odm/` *(optional)*

---

## 4. Apply on Termux (Root / DNA `/data/DNA/...`)

If your extracted ROM is in a root-owned folder like `/data/DNA/<project_name>`, run `su` first and use Termux's `bash` with `HOME`/`PREFIX`/`TMPDIR`/`PATH` set (Android's `su` shell resets `PATH` and doesn't have `/usr/bin/env`):

```bash
cd ~/itachi-x6pro-nothingos
su
```

Now at the root `#` prompt, run the dry-run check first:
```bash
HOME=/data/data/com.termux/files/home PREFIX=/data/data/com.termux/files/usr TMPDIR=/data/data/com.termux/files/usr/tmp PATH=/data/data/com.termux/files/usr/bin:$PATH /data/data/com.termux/files/usr/bin/bash tools/termux_apply_rom.sh --rom-dir /data/DNA/<project_name> --check
```

Once it prints `=== Preflight check OK ===`, run the actual apply:
```bash
HOME=/data/data/com.termux/files/home PREFIX=/data/data/com.termux/files/usr TMPDIR=/data/data/com.termux/files/usr/tmp PATH=/data/data/com.termux/files/usr/bin:$PATH /data/data/com.termux/files/usr/bin/bash tools/termux_apply_rom.sh --rom-dir /data/DNA/<project_name>
```

> **Tip (Pulling updates while inside `su`):**
> Use `git -c safe.directory="*" pull` to avoid Git's root dubious-ownership error:
> ```bash
> HOME=/data/data/com.termux/files/home PREFIX=/data/data/com.termux/files/usr TMPDIR=/data/data/com.termux/files/usr/tmp PATH=/data/data/com.termux/files/usr/bin:$PATH /data/data/com.termux/files/usr/bin/bash -c 'git -c safe.directory="*" pull && bash tools/termux_apply_rom.sh --rom-dir /data/DNA/<project_name>'
> ```
> **Common Mistake:** Do NOT put `~/` before `/data/DNA/...` — always pass `/data/DNA/<project_name>` directly.

---

## 5. Apply on Linux / WSL (or Non-Root Termux)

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

### What the Script Automatically Does
- Applies core stages `1,2,3,4,5,7` (props, RROs + `config.xml`, SELinux policy/contexts, FOD/LHBM/Vibrator/AOD/Face HALs, displayconfig, audio XMLs, Custom/Smart Charging, 120Hz/Vulkan perf tuning, RAM Booster).
- Auto-generates `~/.itachi/itachi_cam.jks` if `--ks` is not passed.
- Patches, 16KB-aligns, and signs `NothingSettings.apk` (2/4/8 GB RAM Booster) and `NothingSystemUI.apk` (AOD-off single-tap 10s FOD icon).
- Updates `system_ext_mac_permissions.xml` and patches `services.jar` (`verifySignatures`) + cleans old `oat` files so re-signed system APKs boot cleanly.
- Removes unused Glyph Light bloat (`NothingGlyph`, `GlyphNotification`, Glyph permissions/overlay).
- Recompiles `vendor/etc/selinux/precompiled_sepolicy` with `itachi.cil`.
- Keeps **MiuiCamera excluded** by default so the camera stack stays clean for GCam.

---

## 6. Repack & Flash

Once you see:
```text
=== NOTHING OS 5.0 ROM BAKE COMPLETE ===
```
Repack your modified `system`, `system_ext`, `vendor`, and `product` partitions into `.img` / `super.img` / flashable zip and flash.

---

## Optional Commands

- **Skip SELinux recompile** (only if `secilc` is unavailable on host):
  ```bash
  ./tools/termux_apply_rom.sh --rom-dir ~/rom --skip-sepolicy
  ```
- **Apply separate HyperOS MiuiCamera pack** *(opt-in, not needed for GCam)*:
  ```bash
  ./optional/miuicamera/apply_miuicamera.sh --rom-dir ~/rom [--cam-apk /path/to/MiuiCamera.apk]
  ```
- **Rebuild native ARM64 binaries** *(Linux/WSL with Android NDK)*:
  ```bash
  ./build.sh
  ```
