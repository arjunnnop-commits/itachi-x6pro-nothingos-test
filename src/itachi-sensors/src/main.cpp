// main.cpp — system_ext sensor watcher for Raise-to-Wake & Pocket Gate
// Author: @yooitachiijod
// License: Apache-2.0
//
// Runs in /system_ext/bin/itachi-sensors (default linker namespace with libandroid.so).
// Watches xiaomi.sensor.pocket (33171095/33171027) -> /dev/itachi_pocket
// Watches xiaomi.sensor.pickup (33171036)          -> KEY_WAKEUP via /dev/uinput

#include "AuthorGate.h"
#include <android/log.h>
#include <android/looper.h>
#include <android/sensor.h>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <dlfcn.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <sys/system_properties.h>
#include <thread>
#include <unistd.h>

#define LOG_TAG "itachi-sensors"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)

namespace {

std::atomic<bool> gStop{false};

void handleSignal(int) {
    gStop.store(true);
}

void writePocketState(bool inPocket) {
    int fd = open("/dev/itachi_pocket", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        const char ch = inPocket ? '1' : '0';
        write(fd, &ch, 1);
        close(fd);
    }
}

int openUinputWakeupFd() {
    int ufd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (ufd < 0) return -1;
    ioctl(ufd, UI_SET_EVBIT, EV_KEY);
    ioctl(ufd, UI_SET_EVBIT, EV_SYN);
    ioctl(ufd, UI_SET_KEYBIT, KEY_WAKEUP);

    struct uinput_setup usetup = {};
    usetup.id.bustype = BUS_VIRTUAL;
    usetup.id.vendor  = 0x1337;
    usetup.id.product = 0x0003;
    std::snprintf(usetup.name, UINPUT_MAX_NAME_SIZE, "itachi-sensors-wake");
    if (ioctl(ufd, UI_DEV_SETUP, &usetup) < 0 || ioctl(ufd, UI_DEV_CREATE) < 0) {
        close(ufd);
        return -1;
    }
    return ufd;
}

void emitWakeupKey(int ufd) {
    if (ufd < 0) return;
    struct input_event ev[4] = {};
    ev[0].type = EV_KEY; ev[0].code = KEY_WAKEUP; ev[0].value = 1;
    ev[1].type = EV_SYN; ev[1].code = SYN_REPORT; ev[1].value = 0;
    ev[2].type = EV_KEY; ev[2].code = KEY_WAKEUP; ev[2].value = 0;
    ev[3].type = EV_SYN; ev[3].code = SYN_REPORT; ev[3].value = 0;
    write(ufd, ev, sizeof(ev));
}

struct BinderLiveness {
    using CheckFn = void* (*)(const char*);
    using AliveFn = bool (*)(void*);
    using DecFn = void (*)(void*);
    CheckFn checkService = nullptr;
    AliveFn isAlive = nullptr;
    DecFn decStrong = nullptr;
    void* initialBinder = nullptr;

    void init() {
        void* lib = dlopen("libbinder_ndk.so", RTLD_LAZY);
        if (!lib) return;
        checkService = reinterpret_cast<CheckFn>(dlsym(lib, "AServiceManager_checkService"));
        isAlive = reinterpret_cast<AliveFn>(dlsym(lib, "AIBinder_isAlive"));
        decStrong = reinterpret_cast<DecFn>(dlsym(lib, "AIBinder_decStrong"));
        if (checkService) {
            initialBinder = checkService("sensorservice");
        }
    }

    bool ok() {
        if (!checkService || !isAlive || !decStrong || !initialBinder) return true;
        if (!isAlive(initialBinder)) return false;
        void* cur = checkService("sensorservice");
        if (cur) {
            bool same = (cur == initialBinder);
            decStrong(cur);
            if (!same) return false;
        }
        return true;
    }

    ~BinderLiveness() {
        if (initialBinder && decStrong) {
            decStrong(initialBinder);
            initialBinder = nullptr;
        }
    }
};

} // namespace

int main() {
    std::signal(SIGTERM, handleSignal);
    std::signal(SIGINT, handleSignal);

    if (!itachi::checkAuthorGate(itachi::LicenseSlot::SENSORS)) {
        LOGW("AuthorGate verification failed; exiting");
        return 1;
    }

    int ufd = openUinputWakeupFd();
    if (ufd < 0) {
        LOGW("Failed to open /dev/uinput");
    }
    writePocketState(false);

    ALooper* looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
    ASensorManager* sm = ASensorManager_getInstanceForPackage("itachi-sensors");
    if (!sm || !looper) {
        LOGW("ASensorManager unavailable");
        if (ufd >= 0) close(ufd);
        return 1;
    }

    const ASensor* pocket = ASensorManager_getDefaultSensor(sm, 33171095);
    if (!pocket) pocket = ASensorManager_getDefaultSensor(sm, 33171027);
    const ASensor* pickup = ASensorManager_getDefaultSensor(sm, 33171036);
    if (!pocket || !pickup) {
        ASensorList list = nullptr;
        int cnt = ASensorManager_getSensorList(sm, &list);
        for (int i = 0; i < cnt && list; ++i) {
            int t = ASensor_getType(list[i]);
            if (!pocket && (t == 33171095 || t == 33171027)) pocket = list[i];
            if (!pickup && t == 33171036) pickup = list[i];
        }
    }

    ASensorEventQueue* queue = ASensorManager_createEventQueue(sm, looper, 1, nullptr, nullptr);
    if (!queue) {
        LOGW("Failed to create sensor event queue");
        if (ufd >= 0) close(ufd);
        return 1;
    }
    if (pocket) {
        ASensorEventQueue_enableSensor(queue, pocket);
        ASensorEventQueue_setEventRate(queue, pocket, 200000);
    }
    if (pickup) {
        ASensorEventQueue_enableSensor(queue, pickup);
        ASensorEventQueue_setEventRate(queue, pickup, 200000);
    }
    LOGI("itachi-sensors online (pocket=%d, pickup=%d)", pocket != nullptr, pickup != nullptr);

    BinderLiveness liveness;
    liveness.init();
    auto lastLivenessCheck = std::chrono::steady_clock::now();

    bool inPocket = false;
    auto lastWake = std::chrono::steady_clock::now() - std::chrono::seconds(5);
    while (!gStop.load()) {
        auto nowCheck = std::chrono::steady_clock::now();
        if (nowCheck - lastLivenessCheck >= std::chrono::seconds(2)) {
            lastLivenessCheck = nowCheck;
            if (!liveness.ok()) {
                LOGW("sensorservice restarted; exiting for clean reconnect");
                break;
            }
        }
        int pollRc = ALooper_pollOnce(500, nullptr, nullptr, nullptr);
        if (pollRc == ALOOPER_POLL_ERROR) {
            LOGW("ALooper_pollOnce error; exiting for restart");
            break;
        }
        ASensorEvent ev[8];
        ssize_t n = 0;
        bool gotAny = false;
        while ((n = ASensorEventQueue_getEvents(queue, ev, 8)) > 0) {
            gotAny = true;
            for (ssize_t i = 0; i < n; ++i) {
                if (pocket && ev[i].type == ASensor_getType(pocket)) {
                    bool nowPocket = (ev[i].data[0] < 0.5f);
                    if (nowPocket != inPocket) {
                        inPocket = nowPocket;
                        writePocketState(inPocket);
                    }
                } else if (pickup && ev[i].type == 33171036) {
                    if (ev[i].data[0] > 0.5f && !inPocket) {
                        auto now = std::chrono::steady_clock::now();
                        if (now - lastWake >= std::chrono::milliseconds(1500)) {
                            lastWake = now;
                            LOGI("Raise-to-wake triggered -> KEY_WAKEUP");
                            emitWakeupKey(ufd);
                        }
                    }
                    // Re-arm if pickup is a one-shot / special-trigger sensor
                    int rmode = ASensor_getReportingMode(pickup);
                    if (rmode == AREPORTING_MODE_ONE_SHOT || rmode == AREPORTING_MODE_SPECIAL_TRIGGER) {
                        ASensorEventQueue_enableSensor(queue, pickup);
                    }
                }
            }
        }
        if (n < 0) {
            LOGW("ASensorEventQueue_getEvents error (%zd); exiting for restart", n);
            break;
        }
        if (!gotAny || pollRc < 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }

    if (pocket) ASensorEventQueue_disableSensor(queue, pocket);
    if (pickup) ASensorEventQueue_disableSensor(queue, pickup);
    ASensorManager_destroyEventQueue(sm, queue);
    if (ufd >= 0) {
        ioctl(ufd, UI_DEV_DESTROY);
        close(ufd);
    }
    return 0;
}
