#pragma once

#include <atomic>
#include <thread>

namespace itachi_fod {

class CpuBooster;
class HapticPulse;

/**
 * Watches goodix_ts for FOD (338) and single-tap (354) events,
 * injects instant KEY_WAKEUP via uinput, and fires CPU boost + haptic.
 */
class FodWatcher {
public:
    FodWatcher(CpuBooster& booster, HapticPulse& haptic);
    ~FodWatcher();

    bool start();
    void stop();

    static void syncDozeBrightness();

private:
    void watchLoop();
    static bool isInPocket();

    CpuBooster& mBooster;
    HapticPulse& mHaptic;
    std::atomic<bool> mStop{false};
    int mUinputFd{-1};
    std::thread mThread;
};

} // namespace itachi_fod
