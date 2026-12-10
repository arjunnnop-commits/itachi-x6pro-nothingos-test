#pragma once

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace itachi_fod {

/**
 * Non-blocking CPU frequency booster for instant FOD wake/unlock.
 * Raises scaling_min_freq on policy0/4/7 for a short window and restores
 * each policy's prior floor automatically without blocking the input thread.
 */
class CpuBooster {
public:
    CpuBooster();
    ~CpuBooster();

    void start();
    void stop();

    /** Trigger or extend a boost window (non-blocking). */
    void triggerBoost(int durationMs);

private:
    void workerLoop();
    void applyBoost();
    void restoreBaseline();

    std::atomic<bool> mStop{false};
    std::atomic<bool> mBoostActive{false};
    std::mutex mMutex;
    std::condition_variable mCv;
    std::chrono::steady_clock::time_point mBoostUntil{};
    std::vector<std::string> mBaselineMinFreqs;
    std::thread mWorker;
};

} // namespace itachi_fod
