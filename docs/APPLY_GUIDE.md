# Nothing OS 5.0 Single-File ROM Apply Guide (`itachi_nos_apply.sh`)

> **Author / Credits:** `@yooitachiijod` | **License:** Apache-2.0
> Target: **POCO X6 Pro 5G (`duchamp`, MT6897)** — Nothing OS 5.0 (Android 17, SDK 37)

---

## Hinglish Guide (Sabse Pehle)

### 1. Zarooraten (Requirements)
- **Rooted phone** (KernelSU ya Magisk me Termux ko root permission enabled ho).
- **Termux** (F-Droid ya GitHub Releases se install kiya hua — Play Store wala old build use mat karna).
- **Storage permission**: Termux me ek baar `termux-setup-storage` run karke allow karo (taaki `/sdcard/itachi_apply.log` save ho sake).
- **Extracted ROM folder**: `/data/DNA/DNA_nos` me unpacked ROM partitions honi chahiye (`vendor/`, `system/`, `system_ext/`, aur optional `product/`, `odm/`). Agar kisi aur folder me hai to `/data/DNA/` ke andar rakh sakte ho — script list dikha kar poochegi, ya `--rom-dir` pass karo.
- **Free space**: Kam se kam **2–4 GB** free internal storage (`/data`) repack aur temp APK work ke liye.
- **Repack tool**: ROM repack karne ke liye DNA / Android image kitchen jaisa tool.

### 2. Download aur Verify (Install)
GitHub **Releases** page se `itachi_nos_apply.sh` aur `itachi_nos_apply.sh.sha256` download karo.

> **Security Warning:** Kabhi bhi `curl ... | bash` ko root (`su`) ke sath directly run mat karna. Pehle file download karke SHA-256 verify karo!

```bash
cd ~/storage/downloads
sha256sum -c itachi_nos_apply.sh.sha256
```
Expected output:
```text
itachi_nos_apply.sh: OK
```

*(Script apne andar ke embedded payload ka bhi SHA-256 khud check karti hai. Missing Termux packages — `python`, `openjdk-17`, `apksigner` — bhi auto install ho jate hain aur script khud `su` maang leti hai.)*

### 3. Check -> Apply -> Verify (Exact Commands)

#### Step A: Dry-Run Preflight (`--check`)
Bina kisi file ko touch kiye tools aur ROM folders check karo:
```bash
bash itachi_nos_apply.sh --check
```
Expected output:
```text
[1/4] Checking Termux/Host environment & packages...
[2/4] Verifying embedded payload SHA-256 & extracting...
  -> Payload verified OK (...)
[3/4] Locating extracted ROM directory & running preflight...
=== [1/4] Checking Host/Termux Requirements ===
  ...
=== Preflight check OK ===
[4/4] Dry-run (--check) completed with 0 modifications.
```

#### Step B: Apply ROM Fixes (`--backup` ke sath recommended)
```bash
bash itachi_nos_apply.sh --backup
```
*(Script `NothingSystemUI.apk` me AOD-off 10s FOD patch apply karke original signature preserve karti hai — **re-sign nahi karti**. Agar explicit re-sign chahiye to `--sign-sysui`, ya skip karne ke liye `--skip-sysui`, aur `--skip-sepolicy`, `--rom-dir /path/to/rom`, `--yes` pass kar sakte ho.)*

Expected output (end me):
```text
=== SUMMARY: applied=... skipped=... warnings=0 ===
=== NOTHING OS 5.0 ROM BAKE COMPLETE ===
[5/5] Post-apply verification...
ro.itachi.author=@yooitachiijod
ro.itachi.project=itachi-x6pro-nothingos
ro.itachi.version=1.0.0
ro.product.brand_device_name=POCO X6 Pro 5G
pm.dexopt.first-boot=speed
pm.dexopt.boot-after-ota=speed
pm.dexopt.install=speed-profile
ro.vendor.brand_device_name=POCO X6 Pro 5G
 Post-Apply Verify: warnings=0
 Log Saved        : /sdcard/itachi_apply.log
```
*Note:* Dubara run karne par already applied lines/patches repeat nahi hote (`already applied` dikha kar skip hota hai).

#### Step C: Manual Check (Optional)
```bash
grep -E '^(ro\.itachi\.|ro\.product\.brand_device_name=|pm\.dexopt\.)' /data/DNA/DNA_nos/system/build.prop
ls -l /data/DNA/DNA_nos/vendor/bin/hw/itachi-* /data/DNA/DNA_nos/vendor/etc/selinux/itachi.cil
```

### 4. Repack, Flash / DSU & First Boot
1. Modified partitions (`system`, `system_ext`, `vendor`, aur agar present ho to `product`, `odm`) ko DNA/repack tool se repack karke flash karo ya **DSU** image load karo.
2. **First boot lamba hoga**: `pm.dexopt.first-boot=speed` ki wajah se ART first boot par system apps (`NothingSystemUI`, `NothingSettings`, `services.jar`, launcher) compile karta hai ("Optimizing apps"). **Force-reboot bilkul mat karna**, poora boot hone do.
3. **DSU Important Note**: Agar ROM **DSU** par chal raha hai to normal `reboot` karne se phone **Host OS (HyperOS)** me wapas aa jata hai aur current session logs loss ho sakte hain.
   - *(UNVERIFIED manual DSU re-entry steps)*: Host OS rooted shell ya `adb shell` me `gsi_tool status` check karo; agar sticky mode use karni hai to `gsi_tool enable -s` (ya DSU dubara install/launch karo) aur phir reboot karo.

### 5. Post-Boot Checklist (PC se `adb` par run karo)
Boot complete hone ke turant baad PC se ye commands chalao:

1. **DSU Partitions verify (check karo `vendor` DSU ka hai ya host ka):**
   ```bash
   adb shell "ls -l /dev/block/mapper/ | grep gsi; mount | grep -E 'system|vendor|product|odm|system_ext'"
   ```
2. **About Phone Device Name (`POCO X6 Pro 5G` hona chahiye):**
   ```bash
   adb shell "getprop ro.product.brand_device_name; getprop ro.product.marketname; settings get global device_name"
   ```
3. **Lift-to-Wake (`itachi-sensors` + Settings toggle sync):**
   ```bash
   adb shell "getprop init.svc.system_ext.itachi.sensors; settings get secure wake_gesture_enabled"
   adb shell "dumpsys sensorservice | grep -i pickup"
   adb shell "getevent -lp | grep -A3 itachi-sensors-wake"
   adb logcat -d -s itachi-sensors | grep -i raise
   ```
4. **FOD / AOD / Vibrator / Charging daemons & AVC check:**
   ```bash
   adb shell "getprop | grep -E 'init\.svc.*itachi'"
   adb logcat -d -s itachi-fod itachi-aod itachi-vibrator itachi-gate
   adb shell "dmesg | grep -i avc | grep -i itachi"
   ```
5. **Black-screen Timeline & Full Log Collection:**
   ```bash
   adb logcat -b all -d > boot.log
   adb logcat -b events -d | grep -E "boot_progress|am_proc_start|am_proc_died|am_crash|sf_stop_bootanim|wm_boot_animation_done"
   ```

### 6. Troubleshooting Table

| Symptom | Cause | Exact Fix |
| --- | --- | --- |
| `Root (su) nahi mila` | KernelSU/Magisk me Termux root denied | KSU/Magisk Manager me Termux ko Superuser grant karo aur `bash itachi_nos_apply.sh` run karo |
| `secilc: NOT FOUND` | Termux me standalone `secilc` nahi aur `/system/bin/secilc` missing | `--skip-sepolicy` pass karo ya Linux/WSL par `sudo apt install -y secilc` karke chalao |
| Keystore / password error | Custom keystore password mismatch ya missing `keytool` | Default auto-keystore use karo ya `--ks <file> --ks-pass pass:<pw> --ks-key-pass pass:<pw>` (ya `ITACHI_KS_PASS`) set karo |
| ROM directory not found | `/data/DNA/DNA_nos` nahi mila | `ls /data/DNA` check karo aur interactive menu me pick karo ya `--rom-dir /data/DNA/<folder>` pass karo |
| `itachi-*` daemons exited | `ro.itachi.author` / `ro.itachi.project` missing ya mismatch (`itachi-gate` log dekho) | Stage 1 apply confirm karo aur `grep ro.itachi /system/build.prop` verify karo |
| Bootanim ke baad black screen | First boot dexopt ya `--patch-sysui` / display mode timing | First boot 2-3 min wait karo; `boot.log` + `events` capture karke `am_crash`/`am_proc_died` check karo (`experimental`) |
| Wrong device name (`Nothing Phone`) | Old userdata DB me `device_name` cached ya purana ROM bake | Naya DSU install / clean flash karo (stage1 `ro.product.brand_device_name` + `ro.vendor.brand_device_name` ke sath) |
| Reboot par Host OS khul gaya | Normal DSU behavior (single-boot DSU exits on reboot) | Host root se `gsi_tool status` / `gsi_tool enable -s` use karo ya DSU dubara install karo |

### 7. Rollback
1. **Unpack ROM folder par undo karne ke liye:**
   ```bash
   bash itachi_nos_apply.sh --restore --rom-dir /data/DNA/DNA_nos
   ```
2. **DSU user:** DSU discard/reinstall karke stock DSU image load karo.
3. **Permanent flash user:** Original unmodified `system`/`system_ext`/`vendor`/`product`/`odm` images reflash karo.

---

## English Guide

### 1. Requirements
- Rooted device (Magisk or KernelSU with root granted to Termux).
- Termux from F-Droid / GitHub Releases (`termux-setup-storage` granted for `/sdcard/itachi_apply.log`).
- Unpacked Nothing OS 5.0 ROM at `/data/DNA/DNA_nos` containing `vendor/`, `system/`, `system_ext/` (and optional `product/`, `odm/`).
- At least 2–4 GB free space and ROM repack tools.

### 2. Install & Verify Integrity
Download `itachi_nos_apply.sh` and `itachi_nos_apply.sh.sha256` from GitHub **Releases**. Never pipe `curl | bash` into root.

```bash
cd ~/storage/downloads
sha256sum -c itachi_nos_apply.sh.sha256
```

### 3. Steps (`check` -> `apply` -> `verify`)
```bash
# 1. Dry-run preflight
bash itachi_nos_apply.sh --check

# 2. Apply with backup of modified files
bash itachi_nos_apply.sh --backup

# 3. Verify applied props & daemons
grep -E '^(ro\.itachi\.|ro\.product\.brand_device_name=|pm\.dexopt\.)' /data/DNA/DNA_nos/system/build.prop
```
If `/data/DNA/DNA_nos` is absent, `itachi_nos_apply.sh` lists folders under `/data/DNA` so you can pick one interactively, or pass `--rom-dir <path>`.

### 4. Repack, Flash / DSU & First Boot
Repack modified partitions and flash or load as a DSU image. First boot takes longer due to dexopt (`pm.dexopt.first-boot=speed`); do not force-reboot.
On DSU, any normal reboot exits back to the host OS; use host root `gsi_tool status` / `gsi_tool enable -s` *(UNVERIFIED manual steps)* or reinstall DSU to re-enter. Check `mount` / `/dev/block/mapper/` to confirm whether `vendor` is DSU's own or the host's.

### 5. Post-Boot Verification & Log Capture (via PC ADB)
```bash
adb shell "getprop ro.product.brand_device_name; settings get global device_name"
adb shell "getprop | grep -E 'init\.svc.*itachi'"
adb shell "dmesg | grep -i avc | grep -i itachi"
adb logcat -b all -d > boot.log
```

### 6. Rollback
- Undo edits in unpacked ROM: `bash itachi_nos_apply.sh --restore --rom-dir /data/DNA/DNA_nos`
- On device: discard/reinstall DSU, or reflash stock partitions.

---

## 8. Known Limitations & UNVERIFIED (`experimental / needs device test`) List

> **Honesty policy:** Static builds, `dex2oat64`, `secilc`, and mock-ROM idempotency tests pass on host/WSL, **but device runtime behavior after a clean DSU install cannot be verified without your next DSU boot logs.**

| Item | Status | Notes |
| --- | --- | --- |
| `ro.product.brand_device_name` + `ro.vendor.brand_device_name=POCO X6 Pro 5G` | **experimental / needs device test** | Root cause proven via `nt_init` + `MtkSettingsProvider.apk` + `NothingSettings.apk`; needs clean DSU install + fresh Settings DB check |
| `pm.dexopt.first-boot=speed` / `boot-after-ota=speed` black-screen impact | **experimental / needs device test** | Verified `service-art.jar` (`ReasonMapping`) honors `pm.dexopt.*`, first-boot timing unverified |
| `itachi-sensors` `wake_gesture_enabled` Settings toggle sync | **experimental / needs device test** | Built & stripped cleanly; live raise-to-wake ON/OFF toggle behavior needs phone test |
| Live `"Raise-to-wake triggered -> KEY_WAKEUP"` log | **UNVERIFIED** | `main` logcat ring buffer had rotated past `20:46`; needs live pickup test |
| Enforcing SELinux with updated `itachi.cil` + `HapticPulse` `O_WRONLY` + `itachi_hal_manifest.xml` context | **experimental / needs device test** | `secilc` compiled 1.9 MB `test_sepolicy` cleanly against DSU CILs; enforcing runtime AVC test pending clean DSU install |
| Exact package match (`com.android.settings` & `com.android.systemui`) in `services.jar` | **experimental / needs device test** | Patched cleanly & verified with Android 17 ART `dex2oat64` (`exit=0`); needs clean DSU boot test |
| Honest `AuthorGate` attribution prop check (Option A) | **experimental / needs device test** | Host unit tests pass; runtime daemon startup on clean DSU install needs phone verification |
| Manual DSU re-entry (`gsi_tool enable -s`) | **UNVERIFIED** | Not executed on phone (reboots forbidden from agent session) |
