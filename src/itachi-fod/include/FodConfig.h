#pragma once

#include <cstdint>

namespace itachi_fod {

inline constexpr const char* kLogTag = "itachi-fod";
inline constexpr const char* kAuthorProp = "ro.itachi.author";
inline constexpr const char* kAuthorExpected = "@yooitachiijod";
inline constexpr const char* kPocketStatePath = "/dev/itachi_pocket";

inline constexpr const char* kTouchDeviceName = "goodix_ts";
inline constexpr const char* kUinputDeviceName = "itachi-fod-wake";

inline constexpr uint16_t kScanFodTouch = 338;
inline constexpr uint16_t kScanSingleTap = 354;
inline constexpr uint16_t kScanBtnTouch = 330; // BTN_TOUCH during DOZE before tp suspend
inline constexpr uint16_t kScanSingleTapOut = 143; // Maps to WAKEUP scanCode 143 -> Nothing PWM onSystemKeyPressed(1002) single-tap AOD/FOD
inline constexpr uint16_t kScanUinputWake = 144;   // Maps to WAKEUP in itachi-fod-wake.kl (bypasses scanCode 143 filter)
inline constexpr uint16_t kScanFodKey = 249;     // Maps to Nothing OS onSystemKeyPressed(1000/1001) FOD scan anim
inline constexpr uint32_t kPowerIsInteractiveTxn = 21;

// Lockscreen FOD touch bounding box in goodix_ts native 16x coords (1220x2712 -> 19520x43392)
// Panel FOD center ~(609, 2437), sensor box [390..830] x [2240..2660]
inline constexpr int32_t kFodBoxMinX = 390 * 16;
inline constexpr int32_t kFodBoxMaxX = 830 * 16;
inline constexpr int32_t kFodBoxMinY = 2240 * 16;
inline constexpr int32_t kFodBoxMaxY = 2660 * 16;

// Double-tap (AOD BTN_TOUCH DT2W & lockscreen DT2S) valid Y bounds and FOD exclusion box
inline constexpr int32_t kDtMinY = 80 * 16;
inline constexpr int32_t kDtMaxY = 2630 * 16;
// Restrict lockscreen DT2S to upper area (above PIN/password/pattern bouncer)
// so fast repeated PIN digits (e.g. "88") never trigger KEY_SLEEP.
inline constexpr int32_t kDt2sMaxY = 1050 * 16;
inline constexpr int32_t kDtExclusionMinX = 430 * 16;
inline constexpr int32_t kDtExclusionMaxX = 790 * 16;
inline constexpr int32_t kDtExclusionMinY = 2250 * 16;
inline constexpr int32_t kDtExclusionMaxY = 2630 * 16;

// Xiaomi ITouchFeature::setModeValue(dev=0, mode, val)
inline constexpr const char* kTouchFeatureInstance =
    "vendor.xiaomi.hw.touchfeature.ITouchFeature/default";
inline constexpr uint32_t kTxTouchSetModeValue = 9;
inline constexpr int32_t kTouchDevId = 0;
inline constexpr int32_t kTouchFodModeFlag = 10;
inline constexpr int32_t kTouchAodModeFlag = 11;
inline constexpr int32_t kTouchDoubleTapMode = 14;

inline constexpr int kWakeCooldownMs = 300;
inline constexpr int kCpuBoostDurationMs = 500;
inline constexpr int kHapticDurationMs = 15;

struct PolicyBoostSpec {
    const char* minFreqPath;
    const char* boostFreqKhz;
};

inline constexpr PolicyBoostSpec kCpuPolicies[] = {
    {"/sys/devices/system/cpu/cpufreq/policy0/scaling_min_freq", "2200000"},
    {"/sys/devices/system/cpu/cpufreq/policy4/scaling_min_freq", "3200000"},
    {"/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq", "3350000"},
};

inline constexpr const char* kHapticBaseDir = "/sys/bus/i2c/drivers/awinic_haptic/0-005a";

} // namespace itachi_fod
