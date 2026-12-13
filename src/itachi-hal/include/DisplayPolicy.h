// DisplayPolicy.h — Pure ALS-to-brightness and color-temperature matrix helpers
// Author: @yooitachiijod
// License: Apache-2.0

#pragma once

namespace itachi_display {

struct RgbGains {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    bool isIdentity() const {
        return r >= 0.999f && g >= 0.999f && b >= 0.999f;
    }
};

/// Map raw Clear-channel ALS counts (tcs3701 / xiaomi.sensor.ambientlight.raw)
/// to a normalized Android brightness scalar in [0.06, 1.00].
inline float computeBrightnessFromRawAls(float rawClear) {
    if (rawClear <= 0.0f) return 0.06f;

    struct Point { float raw; float brt; };
    static constexpr Point kCurve[] = {
        {   15.0f, 0.06f },
        {  120.0f, 0.22f },
        {  500.0f, 0.45f },
        { 2000.0f, 0.72f },
        { 6000.0f, 0.92f },
        {10000.0f, 1.00f },
    };
    constexpr int kCount = sizeof(kCurve) / sizeof(kCurve[0]);

    if (rawClear <= kCurve[0].raw) return kCurve[0].brt;
    for (int i = 1; i < kCount; ++i) {
        if (rawClear <= kCurve[i].raw) {
            const float t = (rawClear - kCurve[i - 1].raw) / (kCurve[i].raw - kCurve[i - 1].raw);
            return kCurve[i - 1].brt + t * (kCurve[i].brt - kCurve[i - 1].brt);
        }
    }
    return 1.00f;
}

/// Map Nothing OS `Settings.Global.current_screen_color_temperature` (Kelvin, 6500 = neutral)
/// to diagonal RGB gains for SurfaceFlinger `setColorTransform` (transaction 1015).
inline RgbGains computeColorTempRgb(int kelvin) {
    RgbGains out{};
    if (kelvin <= 0 || kelvin == 6500) return out;

    if (kelvin < 4000) kelvin = 4000;
    if (kelvin > 9000) kelvin = 9000;

    if (kelvin < 6500) {
        const float t = static_cast<float>(6500 - kelvin) / 2500.0f;
        out.r = 1.0f;
        out.g = 1.0f - 0.12f * t;
        out.b = 1.0f - 0.30f * t;
    } else {
        const float t = static_cast<float>(kelvin - 6500) / 2500.0f;
        out.r = 1.0f - 0.22f * t;
        out.g = 1.0f - 0.08f * t;
        out.b = 1.0f;
    }
    return out;
}

} // namespace itachi_display
