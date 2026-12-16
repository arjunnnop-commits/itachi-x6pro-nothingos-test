#include "FodWatcher.h"
#include "CpuBooster.h"
#include "FodConfig.h"
#include "HapticPulse.h"
#include "binder_ndk_platform.h"

#include <android/binder_ibinder.h>
#include <android/binder_parcel.h>
#include <android/log.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, itachi_fod::kLogTag, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, itachi_fod::kLogTag, __VA_ARGS__)

namespace itachi_fod {

namespace {

int openGoodixTsFd() {
    DIR* dir = opendir("/dev/input");
    if (!dir) return -1;
    struct dirent* de = nullptr;
    while ((de = readdir(dir)) != nullptr) {
        if (std::strncmp(de->d_name, "event", 5) != 0) continue;
        char path[128];
        std::snprintf(path, sizeof(path), "/dev/input/%s", de->d_name);
        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        char name[128] = {};
        if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) >= 0 &&
            std::strcmp(name, kTouchDeviceName) == 0) {
            closedir(dir);
            LOGI("[FOD] Opened %s (%s)", path, name);
            return fd;
        }
        close(fd);
    }
    closedir(dir);
    return -1;
}

int openUinputWakeupFd() {
    int ufd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (ufd < 0) {
        LOGW("[FOD] /dev/uinput open failed");
        return -1;
    }
    ioctl(ufd, UI_SET_EVBIT, EV_KEY);
    ioctl(ufd, UI_SET_EVBIT, EV_SYN);
    ioctl(ufd, UI_SET_KEYBIT, KEY_WAKEUP);
    ioctl(ufd, UI_SET_KEYBIT, KEY_SLEEP);
    ioctl(ufd, UI_SET_KEYBIT, KEY_GOTO);
    ioctl(ufd, UI_SET_KEYBIT, kScanUinputWake);
    ioctl(ufd, UI_SET_KEYBIT, kScanFodKey);

    struct uinput_setup usetup = {};
    usetup.id.bustype = BUS_VIRTUAL;
    usetup.id.vendor  = 0x1337;
    usetup.id.product = 0x0002;
    std::snprintf(usetup.name, UINPUT_MAX_NAME_SIZE, "%s", kUinputDeviceName);
    if (ioctl(ufd, UI_DEV_SETUP, &usetup) < 0 || ioctl(ufd, UI_DEV_CREATE) < 0) {
        close(ufd);
        return -1;
    }
    return ufd;
}

void emitKeyEvent(int ufd, uint16_t keyCode, int32_t value) {
    if (ufd < 0) return;
    struct input_event ev[2] = {};
    ev[0].type = EV_KEY; ev[0].code = keyCode; ev[0].value = value;
    ev[1].type = EV_SYN; ev[1].code = SYN_REPORT; ev[1].value = 0;
    write(ufd, ev, sizeof(ev));
}

void emitKey(int ufd, uint16_t keyCode) {
    if (ufd < 0) return;
    struct input_event ev[4] = {};
    ev[0].type = EV_KEY; ev[0].code = keyCode; ev[0].value = 1;
    ev[1].type = EV_SYN; ev[1].code = SYN_REPORT; ev[1].value = 0;
    ev[2].type = EV_KEY; ev[2].code = keyCode; ev[2].value = 0;
    ev[3].type = EV_SYN; ev[3].code = SYN_REPORT; ev[3].value = 0;
    write(ufd, ev, sizeof(ev));
}

void emitSingleTap(int ufd) {
    // Emit kScanSingleTapOut (143 -> WAKEUP in itachi-fod-wake.kl): Nothing OS
    // PhoneWindowManager intercepts scanCode 143 and dispatches onSystemKeyPressed(1002)
    // -> KeyguardViewMediatorEx.onKeyGestureSingleTap() -> DozeTriggersEx.handleSingleTapEvent()
    // which lights up the FOD icon ("tap to show") and AOD even when doze_always_on=0.
    emitKey(ufd, kScanSingleTapOut);
}

void emitInstantWakeup(int ufd) {
    // Emit kScanUinputWake (144 -> WAKEUP via itachi-fod-wake.kl) rather than
    // KEY_WAKEUP (143), because Nothing OS PhoneWindowManager intercepts scanCode 143
    // as AOD single-tap (1002) and drops the wake key.
    emitKey(ufd, kScanUinputWake);
}

bool isInFodBox(int32_t x, int32_t y) {
    return x >= kFodBoxMinX && x <= kFodBoxMaxX &&
           y >= kFodBoxMinY && y <= kFodBoxMaxY;
}

bool isInFodTapExclusion(int32_t x, int32_t y) {
    return x >= kDtExclusionMinX && x <= kDtExclusionMaxX &&
           y >= kDtExclusionMinY && y <= kDtExclusionMaxY;
}

void clearDozeBrightness() {
    int wfd = open("/sys/class/mi_display/disp-DSI-0/doze_brightness", O_WRONLY);
    if (wfd >= 0) {
        write(wfd, "0", 1);
        close(wfd);
    }
}

static void* remoteOnCreate(void* args) { return args; }
static void remoteOnDestroy(void*) {}
static binder_status_t remoteOnTransact(AIBinder*, transaction_code_t, const AParcel*, AParcel*) {
    return STATUS_UNKNOWN_TRANSACTION;
}

void setTouchFeatureMode(int32_t mode, int32_t val) {
    static AIBinder_Class* touchClazz = nullptr;
    if (!touchClazz) {
        touchClazz = AIBinder_Class_define(
            "vendor.xiaomi.hw.touchfeature.ITouchFeature",
            remoteOnCreate, remoteOnDestroy, remoteOnTransact);
    }
    static AIBinder* sTouchBinder = nullptr;
    if (!sTouchBinder || !AIBinder_isAlive(sTouchBinder)) {
        if (sTouchBinder) AIBinder_decStrong(sTouchBinder);
        sTouchBinder = AServiceManager_checkService(kTouchFeatureInstance);
        if (sTouchBinder && touchClazz) {
            AIBinder_associateClass(sTouchBinder, touchClazz);
        }
    }
    if (!sTouchBinder) return;
    AParcel* in = nullptr;
    AParcel* out = nullptr;
    if (AIBinder_prepareTransaction(sTouchBinder, &in) == STATUS_OK && in) {
        if (AParcel_writeInt32(in, kTouchDevId) == STATUS_OK &&
            AParcel_writeInt32(in, mode) == STATUS_OK &&
            AParcel_writeInt32(in, val) == STATUS_OK) {
            binder_status_t st = AIBinder_transact(
                sTouchBinder, kTxTouchSetModeValue, &in, &out, 0);
            if (st == STATUS_OK && out) {
                AStatus* ast = nullptr;
                if (AParcel_readStatusHeader(out, &ast) == STATUS_OK && ast) {
                    AStatus_delete(ast);
                }
            }
        } else {
            AParcel_delete(in);
        }
    }
    if (out) AParcel_delete(out);
}

void armNothingOsTouchModes() {
    setTouchFeatureMode(kTouchFodModeFlag, 1);
    setTouchFeatureMode(kTouchAodModeFlag, 1);
    setTouchFeatureMode(kTouchDoubleTapMode, 1);
    LOGI("[FOD] Armed ITouchFeature (FOD=1, AOD=1, DT2W=1)");
}

bool isScreenInteractive() {
    static AIBinder_Class* powerClazz = nullptr;
    if (!powerClazz) {
        powerClazz = AIBinder_Class_define(
            "android.os.IPowerManager", remoteOnCreate, remoteOnDestroy, remoteOnTransact);
    }
    static AIBinder* sPowerBinder = nullptr;
    if (!sPowerBinder || !AIBinder_isAlive(sPowerBinder)) {
        if (sPowerBinder) AIBinder_decStrong(sPowerBinder);
        sPowerBinder = AServiceManager_checkService("power");
        if (sPowerBinder && powerClazz) {
            AIBinder_associateClass(sPowerBinder, powerClazz);
        }
    }
    if (!sPowerBinder) return true;

    AParcel* in = nullptr;
    AParcel* out = nullptr;
    if (AIBinder_prepareTransaction(sPowerBinder, &in) != STATUS_OK) return true;
    binder_status_t st = AIBinder_transact(sPowerBinder, kPowerIsInteractiveTxn, &in, &out, 0);
    if (st != STATUS_OK || !out) {
        if (out) AParcel_delete(out);
        return true;
    }
    int32_t exc = 0;
    bool interactive = true;
    if (AParcel_readInt32(out, &exc) == STATUS_OK && exc == 0) {
        AParcel_readBool(out, &interactive);
    }
    AParcel_delete(out);
    return interactive;
}

} // namespace

FodWatcher::FodWatcher(CpuBooster& booster, HapticPulse& haptic)
    : mBooster(booster), mHaptic(haptic) {}

FodWatcher::~FodWatcher() {
    stop();
}

void FodWatcher::syncDozeBrightness() {
    static constexpr const char* kDozeBrightPath =
        "/sys/class/mi_display/disp-DSI-0/doze_brightness";
    static constexpr const char* kBrightClonePath =
        "/sys/class/mi_display/disp-DSI-0/brightness_clone";

    bool interactive = isScreenInteractive();
    int cloneVal = -1;
    {
        int bfd = open(kBrightClonePath, O_RDONLY);
        if (bfd >= 0) {
            char buf[32] = {};
            ssize_t bn = read(bfd, buf, sizeof(buf) - 1);
            close(bfd);
            if (bn > 0) cloneVal = atoi(buf);
        }
    }

    int fd = open(kDozeBrightPath, O_RDONLY);
    if (fd < 0) return;
    char ch = '0';
    ssize_t n = read(fd, &ch, 1);
    close(fd);
    if (n != 1) return;

    if (!interactive && cloneVal == 0 && ch == '0') {
        int wfd = open(kDozeBrightPath, O_WRONLY);
        if (wfd >= 0) {
            write(wfd, "2", 1);
            close(wfd);
        }
    } else if ((interactive || cloneVal > 0) && ch != '0') {
        int wfd = open(kDozeBrightPath, O_WRONLY);
        if (wfd >= 0) {
            write(wfd, "0", 1);
            close(wfd);
        }
    }
}

bool FodWatcher::isInPocket() {
    int fd = open(kPocketStatePath, O_RDONLY);
    if (fd < 0) return false;
    char ch = '0';
    ssize_t n = read(fd, &ch, 1);
    close(fd);
    return (n == 1 && ch == '1');
}

bool FodWatcher::start() {
    mUinputFd = openUinputWakeupFd();
    if (mUinputFd < 0) return false;
    mStop.store(false);
    mThread = std::thread([this]() { watchLoop(); });
    return true;
}

void FodWatcher::stop() {
    mStop.store(true);
    if (mThread.joinable()) mThread.join();
    if (mUinputFd >= 0) {
        ioctl(mUinputFd, UI_DEV_DESTROY);
        close(mUinputFd);
        mUinputFd = -1;
    }
}

static bool isKeyguardShowingNow() {
    FILE* fp = popen("/system/bin/dumpsys window policy 2>/dev/null", "r");
    if (!fp) return false;
    char line[512];
    bool inKeyguard = false;
    bool showing = false;
    while (fgets(line, sizeof(line), fp) != nullptr) {
        if (std::strstr(line, "KeyguardServiceDelegate") != nullptr) {
            inKeyguard = true;
            continue;
        }
        if (inKeyguard) {
            if (std::strstr(line, "showing=true") != nullptr) {
                showing = true;
                break;
            }
            if (std::strstr(line, "showing=false") != nullptr) {
                break;
            }
        }
    }
    pclose(fp);
    return showing;
}

static bool isBouncerShowingNow() {
    FILE* fp = popen("/system/bin/dumpsys activity service com.android.systemui/.SystemUIService 2>/dev/null", "r");
    if (!fp) return false;
    char line[512];
    bool bouncer = false;
    while (fgets(line, sizeof(line), fp) != nullptr) {
        if (std::strstr(line, "bouncerShowing=true") != nullptr ||
            std::strstr(line, "bouncerShowing: true") != nullptr ||
            std::strstr(line, "isBouncerShowing(): true") != nullptr ||
            std::strstr(line, "isPrimaryBouncerShowingOrWillBeShowing=true") != nullptr) {
            bouncer = true;
            break;
        }
    }
    pclose(fp);
    return bouncer;
}

static bool isSysfsEnabled(const char* path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return true;
    char buf[32] = {};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return true;
    return std::strstr(buf, "disabled") == nullptr;
}

void FodWatcher::watchLoop() {
    int evfd = openGoodixTsFd();
    if (evfd < 0) {
        LOGW("[FOD] goodix_ts not found");
        return;
    }
    armNothingOsTouchModes();
    struct pollfd pfd = { evfd, POLLIN, 0 };
    auto lastWake = std::chrono::steady_clock::now() - std::chrono::seconds(5);
    auto lastSingleTap = std::chrono::steady_clock::now() - std::chrono::seconds(5);
    auto lastTouchCheck = std::chrono::steady_clock::now();
    auto lastSleep = std::chrono::steady_clock::now() - std::chrono::seconds(5);
    bool wasInteractive = isScreenInteractive();

    // Lockscreen DT2S / AOD BTN_TOUCH DT2W & FOD animation touch tracker
    bool touchDown = false;
    bool pendingTouchDown = false;
    bool pendingTouchUp = false;
    bool fodKeyDown = false;
    bool fodPhysicalDown = false;
    bool fodAnimRetryPending = false;
    auto fodAnimRetryAt = std::chrono::steady_clock::now();
    int32_t curSlot = 0;
    int32_t curX = 0, curY = 0;
    int32_t downX = 0, downY = 0;
    auto downTime = std::chrono::steady_clock::now();
    bool hasPrevTap = false;
    bool prevTapInteractive = false;
    int32_t prevTapX = 0, prevTapY = 0;
    auto prevTapTime = std::chrono::steady_clock::now() - std::chrono::seconds(5);

    while (!mStop.load()) {
        int pollMs = fodAnimRetryPending ? 25 : 500;
        int pr = poll(&pfd, 1, pollMs);
        auto now = std::chrono::steady_clock::now();
        if (pr > 0) {
            struct input_event ev;
            while (read(evfd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
                if (ev.type == EV_ABS) {
                    if (ev.code == ABS_MT_SLOT) curSlot = ev.value;
                    else if (curSlot == 0) {
                        if (ev.code == ABS_MT_POSITION_X || ev.code == ABS_X) curX = ev.value;
                        else if (ev.code == ABS_MT_POSITION_Y || ev.code == ABS_Y) curY = ev.value;
                    }
                    continue;
                }
                if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
                    now = std::chrono::steady_clock::now();
                    if (pendingTouchDown) {
                        pendingTouchDown = false;
                        touchDown = true;
                        downX = curX;
                        downY = curY;
                        downTime = now;
                        if (!fodKeyDown && isInFodBox(curX, curY) &&
                            isScreenInteractive() && isKeyguardShowingNow()) {
                            emitKeyEvent(mUinputFd, kScanFodKey, 1);
                            fodKeyDown = true;
                            fodPhysicalDown = true;
                            if (now - lastWake < std::chrono::milliseconds(250)) {
                                fodAnimRetryPending = true;
                                fodAnimRetryAt = now + std::chrono::milliseconds(135);
                            }
                            LOGI("[FOD] FOD area touch -> scan=%u down (x=%d y=%d)",
                                 kScanFodKey, curX / 16, curY / 16);
                        }
                    }
                    if (pendingTouchUp && touchDown) {
                        pendingTouchUp = false;
                        touchDown = false;
                        curSlot = 0;
                        fodPhysicalDown = false;
                        fodAnimRetryPending = false;
                        if (fodKeyDown) {
                            emitKeyEvent(mUinputFd, kScanFodKey, 0);
                            fodKeyDown = false;
                            LOGI("[FOD] FOD area touch up -> scan=%u up", kScanFodKey);
                        }
                        bool interactiveNow = isScreenInteractive();
                        // Double-tap outside FOD exclusion: DT2S when interactive on keyguard,
                        // or DT2W during AOD draw when goodix_ts emits raw BTN_TOUCH instead of KEY_WAKEUP
                        if (downY > kDtMinY && downY < kDtMaxY &&
                            !isInFodTapExclusion(downX, downY)) {
                            auto durMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - downTime).count();
                            int32_t dx = std::abs(curX - downX);
                            int32_t dy = std::abs(curY - downY);
                            if (durMs <= 350 && dx <= 700 && dy <= 700) {
                                auto gapMs = std::chrono::duration_cast<std::chrono::milliseconds>(downTime - prevTapTime).count();
                                if (hasPrevTap && prevTapInteractive == interactiveNow &&
                                    gapMs >= 10 && gapMs <= 550 &&
                                    std::abs(downX - prevTapX) <= 1800 &&
                                    std::abs(downY - prevTapY) <= 1800) {
                                    if (interactiveNow) {
                                        if (now - lastSleep >= std::chrono::milliseconds(800) &&
                                            isKeyguardShowingNow() &&
                                            !isBouncerShowingNow()) {
                                            hasPrevTap = false;
                                            lastSleep = now;
                                            emitKey(mUinputFd, KEY_SLEEP);
                                            LOGI("[FOD] Lockscreen DT2S -> KEY_SLEEP (x=%d y=%d)", downX / 16, downY / 16);
                                        }
                                    } else if (now - lastWake >= std::chrono::milliseconds(kWakeCooldownMs) &&
                                               !isInPocket()) {
                                        hasPrevTap = false;
                                        lastWake = now;
                                        clearDozeBrightness();
                                        emitInstantWakeup(mUinputFd);
                                        LOGI("[FOD] AOD BTN_TOUCH DT2W -> instant wake (x=%d y=%d)", downX / 16, downY / 16);
                                    }
                                } else {
                                    hasPrevTap = true;
                                    prevTapInteractive = interactiveNow;
                                    prevTapX = downX;
                                    prevTapY = downY;
                                    prevTapTime = now;
                                    if (!interactiveNow && !isInPocket() &&
                                        now - lastSingleTap >= std::chrono::milliseconds(500)) {
                                        lastSingleTap = now;
                                        emitSingleTap(mUinputFd);
                                        LOGI("[FOD] AOD BTN_TOUCH single-tap -> scan=143 (x=%d y=%d)", downX / 16, downY / 16);
                                    }
                                }
                            } else {
                                hasPrevTap = false;
                            }
                        } else {
                            hasPrevTap = false;
                        }
                    } else if (pendingTouchUp) {
                        pendingTouchUp = false;
                        curSlot = 0;
                        fodPhysicalDown = false;
                        fodAnimRetryPending = false;
                        if (fodKeyDown) {
                            emitKeyEvent(mUinputFd, kScanFodKey, 0);
                            fodKeyDown = false;
                        }
                    }
                    continue;
                }
                if (ev.type != EV_KEY) continue;

                if (ev.code == BTN_TOUCH) {
                    if (ev.value == 1) pendingTouchDown = true;
                    else if (ev.value == 0) pendingTouchUp = true;
                    continue;
                }

                if (ev.code == kScanFodTouch && ev.value == 0) {
                    fodPhysicalDown = false;
                    fodAnimRetryPending = false;
                    if (fodKeyDown) {
                        emitKeyEvent(mUinputFd, kScanFodKey, 0);
                        fodKeyDown = false;
                        LOGI("[FOD] FOD key up -> scan=%u up", kScanFodKey);
                    }
                    continue;
                }

                if (ev.value != 1) continue;
                bool isFod = (ev.code == kScanFodTouch);
                bool isDoubleTap = (ev.code == KEY_WAKEUP);
                bool isSingleTap = (ev.code == kScanSingleTap);
                if (!isFod && !isDoubleTap && !isSingleTap) continue;
                // Check interactive lazily; if goodix_ts.kl WAKEUP raced ahead by 1ms
                // for FOD (338) / DT2W (143), allow when !wasInteractive so haptic & boost fire.
                bool currentlyInteractive = isScreenInteractive();
                if (isFod && currentlyInteractive && wasInteractive) {
                    fodPhysicalDown = true;
                    if (!fodKeyDown && isKeyguardShowingNow()) {
                        emitKeyEvent(mUinputFd, kScanFodKey, 1);
                        fodKeyDown = true;
                        if (now - lastWake < std::chrono::milliseconds(250)) {
                            fodAnimRetryPending = true;
                            fodAnimRetryAt = now + std::chrono::milliseconds(135);
                        }
                        LOGI("[FOD] FOD key down on lockscreen -> scan=%u down", kScanFodKey);
                    }
                    continue;
                }
                bool allowWakeEvent = !currentlyInteractive ||
                    ((isFod || isDoubleTap) && !wasInteractive);
                if (!allowWakeEvent) continue;
                if (isInPocket()) continue;

                now = std::chrono::steady_clock::now();
                if (isSingleTap) {
                    if (now - lastSingleTap < std::chrono::milliseconds(500)) continue;
                    lastSingleTap = now;
                    emitSingleTap(mUinputFd);
                    LOGI("[FOD] Single-tap (354) -> scan=143 (onSystemKeyPressed 1002)");
                    continue;
                }

                if (now - lastWake < std::chrono::milliseconds(kWakeCooldownMs)) continue;
                lastWake = now;

                // Clear doze LBM before waking so FOD HBM capture doesn't start at low brightness
                clearDozeBrightness();
                emitInstantWakeup(mUinputFd);
                if (isFod) {
                    fodPhysicalDown = true;
                    if (!fodKeyDown) {
                        emitKeyEvent(mUinputFd, kScanFodKey, 1);
                        fodKeyDown = true;
                    }
                    // SystemUI UdfpsOverlayInteractor.shouldHandleTouches flips true ~100-130ms
                    // after AOD wake; re-sync scan=249 once settled so scanning animation renders.
                    fodAnimRetryPending = true;
                    fodAnimRetryAt = now + std::chrono::milliseconds(135);
                    mBooster.triggerBoost(kCpuBoostDurationMs);
                    mHaptic.triggerPulse(35);
                }
                LOGI("[FOD] Instant wake scan=%u boost=%dms", ev.code,
                     isFod ? kCpuBoostDurationMs : 0);
            }
        }

        now = std::chrono::steady_clock::now();
        if (fodAnimRetryPending && now >= fodAnimRetryAt) {
            fodAnimRetryPending = false;
            if (fodPhysicalDown && isScreenInteractive() && isKeyguardShowingNow()) {
                if (fodKeyDown) {
                    emitKeyEvent(mUinputFd, kScanFodKey, 0);
                }
                emitKeyEvent(mUinputFd, kScanFodKey, 1);
                fodKeyDown = true;
                LOGI("[FOD] Re-synced FOD key down after AOD wake -> scan=%u down", kScanFodKey);
            }
        }

        bool interactive = isScreenInteractive();
        if (!interactive) {
            if (wasInteractive) {
                lastTouchCheck = now;
                armNothingOsTouchModes();
                if (fodKeyDown) {
                    emitKeyEvent(mUinputFd, kScanFodKey, 0);
                    fodKeyDown = false;
                }
                fodPhysicalDown = false;
                fodAnimRetryPending = false;
            } else if (now - lastTouchCheck >= std::chrono::seconds(2)) {
                lastTouchCheck = now;
                if (!isSysfsEnabled("/sys/devices/platform/goodix_ts.0/double_tap_enable") ||
                    !isSysfsEnabled("/sys/devices/platform/goodix_ts.0/aod_enable") ||
                    !isSysfsEnabled("/sys/devices/platform/goodix_ts.0/fod_enable")) {
                    armNothingOsTouchModes();
                }
            }
        } else if (!wasInteractive) {
            curSlot = 0;
        }
        wasInteractive = interactive;
    }
    close(evfd);
}

} // namespace itachi_fod
