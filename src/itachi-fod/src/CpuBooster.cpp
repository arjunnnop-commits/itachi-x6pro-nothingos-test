#include "CpuBooster.h"
#include "FodConfig.h"

#include <android/log.h>
#include <cstdio>
#include <cstring>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, itachi_fod::kLogTag, __VA_ARGS__)

namespace itachi_fod {

namespace {

bool readSysfsLine(const char* path, std::string& out) {
    FILE* f = std::fopen(path, "r");
    if (!f) return false;
    char buf[64] = {};
    bool ok = (std::fgets(buf, sizeof(buf), f) != nullptr);
    std::fclose(f);
    if (!ok) return false;
    size_t len = std::strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' || buf[len - 1] == ' ')) {
        buf[--len] = '\0';
    }
    out.assign(buf, len);
    return !out.empty();
}

bool writeSysfsLine(const char* path, const char* val) {
    FILE* f = std::fopen(path, "w");
    if (!f) return false;
    std::fputs(val, f);
    std::fclose(f);
    return true;
}

} // namespace

CpuBooster::CpuBooster() {
    for (const auto& spec : kCpuPolicies) {
        std::string baseline;
        if (!readSysfsLine(spec.minFreqPath, baseline)) {
            baseline = "0";
        }
        mBaselineMinFreqs.push_back(baseline);
    }
}

CpuBooster::~CpuBooster() {
    stop();
}

void CpuBooster::start() {
    mStop.store(false);
    mWorker = std::thread([this]() { workerLoop(); });
}

void CpuBooster::stop() {
    mStop.store(true);
    mCv.notify_all();
    if (mWorker.joinable()) mWorker.join();
    if (mBoostActive.exchange(false)) {
        restoreBaseline();
    }
}

void CpuBooster::triggerBoost(int durationMs) {
    auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(durationMs);
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (until > mBoostUntil) {
            mBoostUntil = until;
        }
    }
    mCv.notify_one();
}

void CpuBooster::applyBoost() {
    // Capture current baseline before raising if not already boosted
    if (!mBoostActive.load()) {
        constexpr size_t n = sizeof(kCpuPolicies) / sizeof(kCpuPolicies[0]);
        for (size_t i = 0; i < n; ++i) {
            std::string cur;
            if (readSysfsLine(kCpuPolicies[i].minFreqPath, cur)) {
                mBaselineMinFreqs[i] = cur;
            }
        }
    }
    for (const auto& spec : kCpuPolicies) {
        writeSysfsLine(spec.minFreqPath, spec.boostFreqKhz);
    }
    mBoostActive.store(true);
    LOGI("[BOOST] CPU min_freq boosted for FOD wake");
}

void CpuBooster::restoreBaseline() {
    constexpr size_t n = sizeof(kCpuPolicies) / sizeof(kCpuPolicies[0]);
    for (size_t i = 0; i < n; ++i) {
        if (!mBaselineMinFreqs[i].empty() && mBaselineMinFreqs[i] != "0") {
            writeSysfsLine(kCpuPolicies[i].minFreqPath, mBaselineMinFreqs[i].c_str());
        }
    }
    LOGI("[BOOST] CPU min_freq restored to baseline");
}

void CpuBooster::workerLoop() {
    std::unique_lock<std::mutex> lock(mMutex);
    while (!mStop.load()) {
        auto now = std::chrono::steady_clock::now();
        if (mBoostUntil > now) {
            if (!mBoostActive.load()) {
                lock.unlock();
                applyBoost();
                lock.lock();
                continue;
            }
            mCv.wait_until(lock, mBoostUntil);
            continue;
        }
        if (mBoostActive.exchange(false)) {
            lock.unlock();
            restoreBaseline();
            lock.lock();
        }
        mCv.wait(lock, [this]() {
            return mStop.load() || mBoostUntil > std::chrono::steady_clock::now();
        });
    }
}

} // namespace itachi_fod
