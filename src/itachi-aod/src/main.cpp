// main.cpp — Dedicated AOD daemon for ColorOS on Xiaomi disp-DSI-0
// Author: @yooitachiijod
// License: Apache-2.0

#include "AodConfig.h"
#include "AodController.h"
#include "AuthorGate.h"

#include <android/log.h>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstring>
#include <thread>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, itachi_aod::kLogTag, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, itachi_aod::kLogTag, __VA_ARGS__)

namespace {

std::atomic<bool> gQuit{false};

void onSignal(int) {
    gQuit.store(true);
}

} // namespace

int main() {
    if (!itachi::checkAuthorGate(itachi::LicenseSlot::AOD)) {
        LOGE("[GATE] AuthorGate verification failed, exiting");
        return 1;
    }

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    itachi_aod::AodController controller;
    LOGI("itachi-aod online (author=%s)", itachi_aod::kAuthorExpected);

    while (!gQuit.load()) {
        int sleepMs = controller.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(sleepMs));
    }

    controller.resetDozeBrightness();
    LOGI("itachi-aod stopped");
    return 0;
}
