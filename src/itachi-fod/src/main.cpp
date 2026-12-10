#include "AuthorGate.h"
#include "CpuBooster.h"
#include "FodConfig.h"
#include "FodWatcher.h"
#include "HapticPulse.h"

#include <android/log.h>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstring>
#include <thread>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, itachi_fod::kLogTag, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, itachi_fod::kLogTag, __VA_ARGS__)

namespace {

std::atomic<bool> gQuit{false};

void onSignal(int) {
    gQuit.store(true);
}

} // namespace

int main() {
    if (!itachi::checkAuthorGate(itachi::LicenseSlot::FOD)) {
        LOGE("[GATE] AuthorGate verification failed, exiting");
        return 1;
    }

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    itachi_fod::CpuBooster booster;
    itachi_fod::HapticPulse haptic;
    itachi_fod::FodWatcher watcher(booster, haptic);

    booster.start();
    haptic.start();
    if (!watcher.start()) {
        LOGE("[FOD] Failed to start FodWatcher");
        haptic.stop();
        booster.stop();
        return 2;
    }

    // Subtle ready pulse on boot when FOD turbo daemon comes online
    haptic.triggerPulse(10);
    LOGI("itachi-fod online (author=%s)", itachi_fod::kAuthorExpected);

    while (!gQuit.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }

    watcher.stop();
    haptic.stop();
    booster.stop();
    LOGI("itachi-fod stopped");
    return 0;
}
