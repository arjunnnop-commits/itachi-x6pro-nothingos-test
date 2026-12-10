// test_logic.cpp — Host unit tests for itachi-x6pro pure state machines
// Author: @yooitachiijod
// License: Apache-2.0

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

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

} // namespace

int main() {
    testFodStateMachine();
    testAodDozeMapping();
    testWakeGestures();
    testEnrollProgress();
    std::printf("ALL 4 LOGIC SUITES PASSED\n");
    return 0;
}
