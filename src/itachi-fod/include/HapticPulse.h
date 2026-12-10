#pragma once

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace itachi_fod {

/**
 * Non-blocking tactile pulse helper for awinic_haptic on FOD touch.
 */
class HapticPulse {
public:
    HapticPulse();
    ~HapticPulse();

    void start();
    void stop();

    /** Enqueue a short crisp vibration pulse (non-blocking). */
    void triggerPulse(int durationMs);

private:
    void workerLoop();
    void fireOnce(int durationMs);

    std::atomic<bool> mStop{false};
    std::mutex mMutex;
    std::condition_variable mCv;
    int mPendingDurationMs{0};
    bool mAvailable{false};
    std::thread mWorker;
};

} // namespace itachi_fod
