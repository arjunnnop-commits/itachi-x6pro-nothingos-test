// main.cpp — system_ext sensor watcher for Raise-to-Wake & Pocket Gate
// Author: @yooitachiijod
// License: Apache-2.0
//
// Runs in /system_ext/bin/itachi-sensors (default linker namespace with libandroid.so).
// Watches xiaomi.sensor.pocket (33171095/33171027) -> /dev/itachi_pocket
// Watches xiaomi.sensor.pickup (33171036)          -> KEY_WAKEUP via /dev/uinput

#include "AuthorGate.h"
#include "ChargingPolicy.h"
#include "DisplayPolicy.h"
#include <android/log.h>
#include <android/looper.h>
#include <android/sensor.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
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

int readSysfsInt(const char* path, int fallback) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return fallback;
    char buf[32] = {};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return fallback;
    return std::atoi(buf);
}

void writeSysfsInt(const char* path, int val) {
    int fd = open(path, O_WRONLY);
    if (fd < 0) return;
    char buf[16];
    int len = std::snprintf(buf, sizeof(buf), "%d", val);
    if (len > 0) write(fd, buf, static_cast<size_t>(len));
    close(fd);
}

int readBatteryHealthSetting() {
    FILE* fp = popen("/system/bin/cmd settings get system nt_battery_health 2>/dev/null", "r");
    if (!fp) return 0;
    char buf[32] = {};
    if (!std::fgets(buf, sizeof(buf), fp)) {
        pclose(fp);
        return 0;
    }
    pclose(fp);
    if (buf[0] < '0' || buf[0] > '9') return 0;
    return std::atoi(buf);
}

int readSettingInt(const char* cmd, int fallback) {
    FILE* fp = popen(cmd, "r");
    if (!fp) return fallback;
    char buf[32] = {};
    if (!std::fgets(buf, sizeof(buf), fp)) {
        pclose(fp);
        return fallback;
    }
    pclose(fp);
    if (buf[0] < '0' || buf[0] > '9') return fallback;
    return std::atoi(buf);
}

class ColorTempSync {
public:
    void tick() {
        const int kelvin = readSettingInt(
            "/system/bin/cmd settings get global current_screen_color_temperature 2>/dev/null",
            6500);
        if (kelvin == lastKelvin_) return;
        lastKelvin_ = kelvin;

        const auto gains = itachi_display::computeColorTempRgb(kelvin);
        char cmd[256];
        if (gains.isIdentity()) {
            std::snprintf(cmd, sizeof(cmd),
                "/system/bin/service call SurfaceFlinger 1015 i32 0 >/dev/null 2>&1");
        } else {
            std::snprintf(cmd, sizeof(cmd),
                "/system/bin/service call SurfaceFlinger 1015 i32 1 "
                "f %.3f f 0 f 0 f 0 f 0 f %.3f f 0 f 0 f 0 f 0 f %.3f f 0 f 0 f 0 f 0 f 1.0 >/dev/null 2>&1",
                gains.r, gains.g, gains.b);
        }
        std::system(cmd);
        LOGI("ColorTempSync kelvin=%d -> rgb=(%.3f,%.3f,%.3f)", kelvin, gains.r, gains.g, gains.b);
    }

private:
    int lastKelvin_ = -1;
};

class AutoBrightnessSync {
public:
    void onRawSample(float rawClear) {
        if (rawClear < 0.0f) return;
        if (!hasSample_) {
            emaRaw_ = rawClear;
            hasSample_ = true;
        } else {
            emaRaw_ = 0.45f * rawClear + 0.55f * emaRaw_;
        }
    }

    void tick() {
        if (!hasSample_) return;
        if (readSettingInt("/system/bin/cmd settings get system screen_brightness_mode 2>/dev/null", 0) != 1) {
            return;
        }
        const int doze = readSysfsInt("/sys/class/mi_display/disp-DSI-0/doze_brightness", 0);
        const int clone = readSysfsInt("/sys/class/mi_display/disp-DSI-0/brightness_clone", 0);
        if (doze != 0 || clone <= 0) return;

        const float target = itachi_display::computeBrightnessFromRawAls(emaRaw_);
        if (lastApplied_ >= 0.0f && std::fabs(target - lastApplied_) < 0.04f) {
            return;
        }
        lastApplied_ = target;
        char cmd[128];
        std::snprintf(cmd, sizeof(cmd),
            "/system/bin/cmd display set-brightness %.3f >/dev/null 2>&1", target);
        std::system(cmd);
        LOGI("AutoBrightnessSync raw=%.1f -> target=%.3f", emaRaw_, target);
    }

private:
    bool hasSample_ = false;
    float emaRaw_ = 0.0f;
    float lastApplied_ = -1.0f;
};

class ChargingSync {
public:
    void tick() {
        const int mode = readBatteryHealthSetting();
        const int cap = readSysfsInt("/sys/class/power_supply/battery/capacity", 50);
        const auto act = itachi_charging::computeChargingActions(mode, cap, lastSuspended_);
        const int suspendVal = act.inputSuspend ? 1 : 0;

        if (mode != lastMode_ || act.smartChg != lastSmart_ || act.nightCharging != lastNight_ || suspendVal != (lastSuspended_ ? 1 : 0)) {
            writeSysfsInt("/sys/class/power_supply/battery/smart_chg", act.smartChg);
            writeSysfsInt("/sys/class/power_supply/battery/night_charging", act.nightCharging);
            writeSysfsInt("/sys/class/power_supply/battery/input_suspend", suspendVal);
            LOGI("ChargingSync mode=%d cap=%d -> smart_chg=%d night=%d suspend=%d",
                 mode, cap, act.smartChg, act.nightCharging, suspendVal);
            lastMode_ = mode;
            lastSmart_ = act.smartChg;
            lastNight_ = act.nightCharging;
            lastSuspended_ = act.inputSuspend;
        }
    }

private:
    int lastMode_ = -1;
    int lastSmart_ = -1;
    int lastNight_ = -1;
    bool lastSuspended_ = false;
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
    const ASensor* alsRaw = ASensorManager_getDefaultSensor(sm, 33171111);
    if (!pocket || !pickup || !alsRaw) {
        ASensorList list = nullptr;
        int cnt = ASensorManager_getSensorList(sm, &list);
        for (int i = 0; i < cnt && list; ++i) {
            int t = ASensor_getType(list[i]);
            if (!pocket && (t == 33171095 || t == 33171027)) pocket = list[i];
            if (!pickup && t == 33171036) pickup = list[i];
            if (!alsRaw && t == 33171111) alsRaw = list[i];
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
    if (alsRaw) {
        ASensorEventQueue_enableSensor(queue, alsRaw);
        ASensorEventQueue_setEventRate(queue, alsRaw, 200000);
    }
    LOGI("itachi-sensors online (pocket=%d, pickup=%d, alsRaw=%d)",
         pocket != nullptr, pickup != nullptr, alsRaw != nullptr);

    BinderLiveness liveness;
    liveness.init();
    ChargingSync chargingSync;
    ColorTempSync colorTempSync;
    AutoBrightnessSync autoBrightnessSync;
    auto lastLivenessCheck = std::chrono::steady_clock::now();
    auto lastChargingCheck = std::chrono::steady_clock::now() - std::chrono::seconds(5);
    auto lastColorTempCheck = std::chrono::steady_clock::now() - std::chrono::seconds(2);
    auto lastAlsCheck = std::chrono::steady_clock::now();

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
        if (nowCheck - lastChargingCheck >= std::chrono::seconds(5)) {
            lastChargingCheck = nowCheck;
            chargingSync.tick();
        }
        if (nowCheck - lastColorTempCheck >= std::chrono::milliseconds(1500)) {
            lastColorTempCheck = nowCheck;
            colorTempSync.tick();
        }
        if (nowCheck - lastAlsCheck >= std::chrono::milliseconds(800)) {
            lastAlsCheck = nowCheck;
            autoBrightnessSync.tick();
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
                            const int wakeEnabled = readSettingInt(
                                "/system/bin/cmd settings get secure wake_gesture_enabled 2>/dev/null", 1);
                            if (wakeEnabled != 0) {
                                lastWake = now;
                                LOGI("Raise-to-wake triggered -> KEY_WAKEUP");
                                emitWakeupKey(ufd);
                            } else {
                                LOGI("Raise-to-wake suppressed (wake_gesture_enabled=0)");
                            }
                        }
                    }
                    // Re-arm if pickup is a one-shot / special-trigger sensor
                    int rmode = ASensor_getReportingMode(pickup);
                    if (rmode == AREPORTING_MODE_ONE_SHOT || rmode == AREPORTING_MODE_SPECIAL_TRIGGER) {
                        ASensorEventQueue_enableSensor(queue, pickup);
                    }
                } else if (alsRaw && ev[i].type == 33171111) {
                    autoBrightnessSync.onRawSample(ev[i].data[0]);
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
    if (alsRaw) ASensorEventQueue_disableSensor(queue, alsRaw);
    ASensorManager_destroyEventQueue(sm, queue);
    if (ufd >= 0) {
        ioctl(ufd, UI_DEV_DESTROY);
        close(ufd);
    }
    return 0;
}
