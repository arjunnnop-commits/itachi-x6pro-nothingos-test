// test_logic.cpp — Host unit tests for itachi-x6pro pure state machines
// Author: @yooitachiijod
// License: Apache-2.0

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "BrightnessPolicy.h"
#include "ChargingPolicy.h"
#include "DisplayPolicy.h"

namespace {

// 1. FOD / LHBM State Machine
struct FodState {
    bool fpEnabled = false;
    int lockoutMode = 2; // 2 = locked out initially
    int powerMode = 0;   // must be in {1,3,5} for LHBM
    bool lhbmOn = false;
    bool touchArmed = false;

    void onHighlightControl(bool enable) {
        if (enable) {
            fpEnabled = true;
            lockoutMode = 0;
            powerMode = 1;
            touchArmed = (lockoutMode != 2);
            lhbmOn = ((1 << powerMode) & 0x2a) != 0;
        } else {
            lhbmOn = false;
            powerMode = 0;
            fpEnabled = false;
        }
    }
};

// 2. AOD Doze Brightness Mapping (featureID == 10)
int mapDozeBrightness(int oplusVal) {
    // 0 = off, 1 = low, 2 = high, >=3 = hbm/normal
    if (oplusVal <= 0) return 0;
    if (oplusVal == 1) return 1;
    return 2;
}

// 3. Tap / Wake Gesture State Machine
enum class WakeAction { NONE, WAKE_SCREEN, FOD_BOOST_HAPTIC };

WakeAction evaluateTouchEvent(int scanCode, bool isInteractive, bool inPocket, bool dt2wEnabled) {
    if (inPocket) return WakeAction::NONE;
    if (scanCode == 338) { // FOD touch down
        return WakeAction::FOD_BOOST_HAPTIC;
    }
    if (scanCode == 354) { // Single tap in AOD/screen-off
        return isInteractive ? WakeAction::NONE : WakeAction::WAKE_SCREEN;
    }
    if (scanCode == 330) { // BTN_TOUCH in DOZE window
        return isInteractive ? WakeAction::NONE : WakeAction::WAKE_SCREEN;
    }
    if (scanCode == 143 || scanCode == 254) { // Double tap
        return (!isInteractive && dt2wEnabled) ? WakeAction::WAKE_SCREEN : WakeAction::NONE;
    }
    return WakeAction::NONE;
}

// 4. Enrollment Progress Mapping (remaining steps -> 0..100%)
int mapEnrollProgress(int totalSteps, int remainingSteps) {
    if (totalSteps <= 0) return 0;
    if (remainingSteps <= 0) return 100;
    if (remainingSteps >= totalSteps) return 0;
    return ((totalSteps - remainingSteps) * 100) / totalSteps;
}

void testFodStateMachine() {
    FodState s;
    assert(!s.fpEnabled && !s.lhbmOn && !s.touchArmed);
    s.onHighlightControl(true);
    assert(s.fpEnabled && s.touchArmed && s.lhbmOn);
    s.onHighlightControl(false);
    assert(!s.lhbmOn && !s.fpEnabled);
    std::printf("[PASS] testFodStateMachine\n");
}

void testAodDozeMapping() {
    assert(mapDozeBrightness(0) == 0);
    assert(mapDozeBrightness(1) == 1);
    assert(mapDozeBrightness(2) == 2);
    assert(mapDozeBrightness(5) == 2);
    std::printf("[PASS] testAodDozeMapping\n");
}

void testWakeGestures() {
    // Pocket blocks everything
    assert(evaluateTouchEvent(338, false, true, true) == WakeAction::NONE);
    assert(evaluateTouchEvent(354, false, true, true) == WakeAction::NONE);
    // FOD works both screen-on and screen-off when not in pocket
    assert(evaluateTouchEvent(338, false, false, true) == WakeAction::FOD_BOOST_HAPTIC);
    assert(evaluateTouchEvent(338, true, false, true) == WakeAction::FOD_BOOST_HAPTIC);
    // Single tap & DOZE BTN_TOUCH wake only when non-interactive
    assert(evaluateTouchEvent(354, false, false, true) == WakeAction::WAKE_SCREEN);
    assert(evaluateTouchEvent(354, true, false, true) == WakeAction::NONE);
    assert(evaluateTouchEvent(330, false, false, true) == WakeAction::WAKE_SCREEN);
    // Double tap obeys toggle
    assert(evaluateTouchEvent(143, false, false, true) == WakeAction::WAKE_SCREEN);
    assert(evaluateTouchEvent(143, false, false, false) == WakeAction::NONE);
    std::printf("[PASS] testWakeGestures\n");
}

void testEnrollProgress() {
    assert(mapEnrollProgress(20, 20) == 0);
    assert(mapEnrollProgress(20, 10) == 50);
    assert(mapEnrollProgress(20, 1) == 95);
    assert(mapEnrollProgress(20, 0) == 100);
    std::printf("[PASS] testEnrollProgress\n");
}

void testRelativeBrightnessPolicy() {
    using namespace itachi_brightness;
    // Doze mode never samples
    assert(!shouldSampleNormalBrightness(80, 80, '1'));
    assert(!shouldSampleNormalBrightness(0, 80, '0'));
    // Dim manual/auto brightness (30, 80, 150) samples cleanly when converged
    assert(shouldSampleNormalBrightness(30, 30, '0'));
    assert(shouldSampleNormalBrightness(80, 82, '0'));
    assert(shouldSampleNormalBrightness(150, 150, '0'));
    assert(shouldSampleNormalBrightness(3815, 3815, '0'));
    // Mid-ramp divergence rejected
    assert(!shouldSampleNormalBrightness(100, 3815, '0'));

    // Restore at dim brightness (saved=30, cur=0 or cur=15 < 85% of 30)
    assert(computeRestoreTarget(0, 0, 30, 85) == 30);
    assert(computeRestoreTarget(15, 30, 30, 85) == 30);
    // Restore at 80 & 150 when cur dropped dim
    assert(computeRestoreTarget(40, 80, 80, 90) == 80);
    assert(computeRestoreTarget(100, 150, 150, 90) == 150);
    // Never write below clone even when cur >= 90% of ref
    assert(computeRestoreTarget(145, 150, 150, 90) == 150);
    // Already converged at clone & saved -> no write needed
    assert(computeRestoreTarget(80, 80, 80, 90) == 0);
    assert(computeRestoreTarget(3815, 3815, 3815, 90) == 0);

    // Fast wake catch triggers when panel lags clone or clone=0 while saved>0
    assert(needsFastWakeCatch(0, 0, 30, 85));
    assert(needsFastWakeCatch(60, 80, 80, 85));
    assert(!needsFastWakeCatch(80, 80, 80, 85));
    // Lowering slider to dim level (cur==clone) must not false-trigger wake hold
    assert(!needsFastWakeCatch(297, 297, 3815, 85));
    std::printf("[PASS] testRelativeBrightnessPolicy\n");
}

void testChargingPolicy() {
    using namespace itachi_charging;
    // Mode 0 (Off): normal charging
    auto a0 = computeChargingActions(0, 95, true);
    assert(a0.smartChg == 0 && a0.nightCharging == 0 && !a0.inputSuspend);

    // Mode 1 (Smart Charging): smart_chg + night_charging enabled, no input_suspend
    auto a1 = computeChargingActions(1, 80, false);
    assert(a1.smartChg == 1 && a1.nightCharging == 1 && !a1.inputSuspend);

    // Mode 2/3/4 (Custom 70/80/90%): suspend at >= limit, resume at <= limit - 2, hold in hysteresis band
    auto c70_below = computeChargingActions(2, 68, true);
    assert(!c70_below.inputSuspend && c70_below.smartChg == 0 && c70_below.nightCharging == 0);
    auto c70_band = computeChargingActions(2, 69, true);
    assert(c70_band.inputSuspend);
    auto c70_hit = computeChargingActions(2, 70, false);
    assert(c70_hit.inputSuspend);

    auto c80_below = computeChargingActions(3, 79, false);
    assert(!c80_below.inputSuspend);
    auto c80_hit = computeChargingActions(3, 80, false);
    assert(c80_hit.inputSuspend);

    auto c90_hit = computeChargingActions(4, 90, false);
    assert(c90_hit.inputSuspend);
    auto c90_resume = computeChargingActions(4, 88, true);
    assert(!c90_resume.inputSuspend);

    std::printf("[PASS] testChargingPolicy\n");
}

void testDisplayPolicy() {
    using namespace itachi_display;
    // Raw ALS curve: dark <= 15 -> 0.06, indoor ~120 -> 0.22, torch >= 10000 -> 1.0
    assert(computeBrightnessFromRawAls(0.0f) <= 0.061f);
    assert(computeBrightnessFromRawAls(120.0f) > 0.21f && computeBrightnessFromRawAls(120.0f) < 0.23f);
    assert(computeBrightnessFromRawAls(3000.0f) > 0.75f && computeBrightnessFromRawAls(3000.0f) < 0.85f);
    assert(computeBrightnessFromRawAls(12000.0f) >= 0.999f);

    // Color temperature: 6500K neutral -> identity; <6500K warm -> lower B; >6500K cool -> lower R
    auto n = computeColorTempRgb(6500);
    assert(n.isIdentity());
    auto w = computeColorTempRgb(5000);
    assert(!w.isIdentity() && w.r >= 0.999f && w.b < w.g && w.g < w.r);
    auto c = computeColorTempRgb(8000);
    assert(!c.isIdentity() && c.b >= 0.999f && c.r < c.g && c.g < c.b);

    std::printf("[PASS] testDisplayPolicy\n");
}

} // namespace

int main() {
    testFodStateMachine();
    testAodDozeMapping();
    testWakeGestures();
    testEnrollProgress();
    testRelativeBrightnessPolicy();
    testChargingPolicy();
    testDisplayPolicy();
    std::printf("ALL 7 LOGIC SUITES PASSED\n");
    return 0;
}
