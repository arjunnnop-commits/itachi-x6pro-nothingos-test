#include "AuthorGate.h"
#include "AwinicDevice.h"
#include "BnVibratorImpl.h"
#include "VibratorConfig.h"
#include "binder_ndk_platform.h"

#include <android/log.h>
#include <cstring>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, itachi_vib::kLogTag, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, itachi_vib::kLogTag, __VA_ARGS__)

int main() {
    if (!itachi::checkAuthorGate(itachi::LicenseSlot::VIBRATOR)) {
        LOGE("[GATE] AuthorGate verification failed, exiting");
        return 1;
    }

    itachi_vib::AwinicDevice device;
    ABinderProcess_setThreadPoolMaxThreadCount(4);
    ABinderProcess_startThreadPool();

    if (!itachi_vib::registerVibratorService(&device)) {
        return 2;
    }

    LOGI("itachi-vibrator online");
    ABinderProcess_joinThreadPool();
    return 0;
}
