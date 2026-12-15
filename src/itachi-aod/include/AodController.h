#pragma once
// AodController.h — Synchronizes Xiaomi mi_display doze_brightness with ColorOS AOD state
// Author: @yooitachiijod
// License: Apache-2.0

#include <chrono>

namespace itachi_aod {

class AodController {
public:
    AodController() = default;

    // Polls PowerManager/display state, updates doze_brightness, and returns next poll delay (ms).
    int tick();

    // Clears doze_brightness back to normal (0) on shutdown or wake.
    void resetDozeBrightness();

private:
    bool isScreenInteractive();
    bool isDisplayDpmsOn();
    int readIntSysfs(const char* path);
    int readBrightnessClone();
    int readLcdBacklight();
    char readDozeBrightness();
    bool writeDozeBrightness(char val);
    void startWakeHold(std::chrono::steady_clock::time_point now, int durationMs);
    void reapplyBacklight(bool kickTransition = false);

    bool mLastInteractive = true;
    int mLastCloneVal = 0;
    int mLastOnBrightness = 0;
    int mCandidateBrightness = 0;
    int mCandidateStableTicks = 0;
    int mLowOnStreakTicks = 0;
    int mIdleDozeCheckTicks = 0;
    char mLastWritten = '0';
    bool mWakeHoldActive = false;
    bool mWakeFirstKickDone = false;
    bool mWakeMidKickDone = false;
    int mRampSettledTicks = 0;
    std::chrono::steady_clock::time_point mWakeStartedAt{};
    std::chrono::steady_clock::time_point mWakeHoldUntil{};
    int mDozeSettleTicks = 0;
};

} // namespace itachi_aod
