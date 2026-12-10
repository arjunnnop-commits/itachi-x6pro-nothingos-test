#pragma once

#include <cstdint>

namespace itachi_vib {

inline constexpr const char* kLogTag = "itachi-vibrator";
inline constexpr const char* kAuthorProp = "ro.itachi.author";
inline constexpr const char* kAuthorExpected = "@yooitachiijod";

inline constexpr const char* kServiceInstance = "android.hardware.vibrator.IVibrator/default";
inline constexpr const char* kInterfaceDescriptor = "android.hardware.vibrator.IVibrator";
inline constexpr int32_t kInterfaceVersion = 2;

inline constexpr const char* kHapticBaseDir = "/sys/bus/i2c/drivers/awinic_haptic/0-005a";

// IVibrator capabilities: CAP_AMPLITUDE_CONTROL (1 << 2)
inline constexpr int32_t kCapAmplitudeControl = 4;

// Gain bounds for aw86927 (0x10..0x80)
inline constexpr int32_t kMinGain = 0x10;
inline constexpr int32_t kMaxGain = 0x80;

} // namespace itachi_vib
