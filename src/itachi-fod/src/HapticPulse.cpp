#include "HapticPulse.h"
#include "FodConfig.h"

#include <android/log.h>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <unistd.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, itachi_fod::kLogTag, __VA_ARGS__)

namespace itachi_fod {

namespace {

bool writeSysfs(const std::string& path, const char* val) {
    // Open O_WRONLY without O_CREAT so SELinux never sees sysfs dir add_name / create.
    int fd = open(path.c_str(), O_WRONLY | O_CLOEXEC);
    if (fd < 0) return false;
    size_t len = std::strlen(val);
    ssize_t wrote = write(fd, val, len);
    close(fd);
    return wrote == static_cast<ssize_t>(len);
}

} // namespace

HapticPulse::HapticPulse() {
    std::string actPath = std::string(kHapticBaseDir) + "/activate";
    mAvailable = (access(actPath.c_str(), W_OK) == 0);
}

HapticPulse::~HapticPulse() {
    stop();
}

void HapticPulse::start() {
    mStop.store(false);
    mWorker = std::thread([this]() { workerLoop(); });
    LOGI("[HAPTIC] awinic_haptic sysfs=%s", mAvailable ? "ready" : "unavailable");
}

void HapticPulse::stop() {
    mStop.store(true);
    mCv.notify_all();
    if (mWorker.joinable()) mWorker.join();
}

void HapticPulse::triggerPulse(int durationMs) {
    if (!mAvailable || durationMs <= 0) return;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mPendingDurationMs = durationMs;
    }
    mCv.notify_one();
}

void HapticPulse::fireOnce(int durationMs) {
    char durBuf[16];
    std::snprintf(durBuf, sizeof(durBuf), "%d", durationMs);
    std::string base(kHapticBaseDir);
    writeSysfs(base + "/gain", "0x80");
    writeSysfs(base + "/activate_mode", "1");
    writeSysfs(base + "/duration", durBuf);
    writeSysfs(base + "/activate", "1");
}

void HapticPulse::workerLoop() {
    std::unique_lock<std::mutex> lock(mMutex);
    while (!mStop.load()) {
        mCv.wait(lock, [this]() { return mStop.load() || mPendingDurationMs > 0; });
        if (mStop.load()) break;
        int dur = mPendingDurationMs;
        mPendingDurationMs = 0;
        lock.unlock();
        fireOnce(dur);
        lock.lock();
    }
}

} // namespace itachi_fod
