#pragma once
// BrightnessPolicy.h — Relative backlight sampling & restore policy for AOD/LHBM transitions
// Author: @yooitachiijod
// License: Apache-2.0

#include <algorithm>
#include <cstdlib>

namespace itachi_brightness {

inline constexpr int kDozeBrightnessFloor = 0;

// Returns true when normal (non-doze) panel backlight and framework clone have converged
// above the doze floor, so it is safe to record the user's steady interactive brightness.
inline bool shouldSampleNormalBrightness(int curLcd, int cloneVal, char dozeBrightness) {
    if (dozeBrightness != '0') return false;
    if (curLcd <= kDozeBrightnessFloor || cloneVal <= kDozeBrightnessFloor) return false;
    const int tol = std::clamp(cloneVal / 5, 20, 120);
    return std::abs(curLcd - cloneVal) <= tol;
}

// Computes the panel backlight target to restore on wake or LHBM release.
// Returns 0 if no restore write is needed. Never returns a value below cloneVal.
inline int computeRestoreTarget(int curLcd, int cloneVal, int savedBrightness, int thresholdPct) {
    if (curLcd < 0) curLcd = 0;
    if (cloneVal < 0) cloneVal = 0;
    if (savedBrightness < 0) savedBrightness = 0;

    const int ref = std::max(savedBrightness, cloneVal);
    if (ref <= kDozeBrightnessFloor) return 0;

    const int floorTarget = std::max(curLcd, cloneVal);
    const int threshold = (ref * thresholdPct) / 100;
    if (curLcd < threshold) {
        return std::max(floorTarget, ref);
    }
    if (cloneVal > kDozeBrightnessFloor && curLcd < cloneVal) {
        return cloneVal;
    }
    return 0;
}

// Returns true when interactive panel brightness dropped well below the expected target
// (e.g. fast AOD->wake or post-LHBM dimness) and needs wake-hold recovery.
inline bool needsFastWakeCatch(int curLcd, int cloneVal, int savedBrightness, int thresholdPct = 85) {
    if (curLcd < 0) return false;
    if (cloneVal > kDozeBrightnessFloor) {
        return curLcd < (cloneVal * thresholdPct) / 100 || curLcd < cloneVal - std::max(5, cloneVal / 20);
    }
    if (savedBrightness <= kDozeBrightnessFloor) return false;
    return curLcd < (savedBrightness * thresholdPct) / 100;
}

} // namespace itachi_brightness
