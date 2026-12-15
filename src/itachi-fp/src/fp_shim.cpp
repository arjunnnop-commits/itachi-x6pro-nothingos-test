// fp_shim.cpp — LD_PRELOAD shim for Xiaomi mfp-daemon on Nothing OS 5.0 (duchamp)
// Syncs FOD HAL state via IXiaomiFingerprint::extCmd AND ITouchFeature::setModeValue,
// tracks UDFPS pointer down/up + acquired callbacks, and re-applies panel backlight
// after LHBM release so brightness never sticks dim on Nothing OS.
//
// Author: @yooitachiijod
// License: Apache-2.0

#include <android/binder_ibinder.h>
#include <android/binder_parcel.h>
#include <android/binder_status.h>
#include <android/log.h>
#include <sys/system_properties.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <dlfcn.h>
#include <fcntl.h>
#include <mutex>
#include <thread>
#include <unistd.h>
#include <utility>

#include "BrightnessPolicy.h"

#define LOG_TAG "itachi-fp"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)

namespace {

// AOSP AIDL ISession transaction codes (FIRST_CALL_TRANSACTION=1)
constexpr transaction_code_t kTxSessionEnroll = 3;
constexpr transaction_code_t kTxSessionAuthenticate = 4;
constexpr transaction_code_t kTxSessionClose = 11;
constexpr transaction_code_t kTxSessionOnPointerDown = 12;
constexpr transaction_code_t kTxSessionOnPointerUp = 13;
constexpr transaction_code_t kTxSessionOnUiReady = 14;
constexpr transaction_code_t kTxSessionAuthenticateWithContext = 15;
constexpr transaction_code_t kTxSessionEnrollWithContext = 16;
constexpr transaction_code_t kTxSessionOnPointerDownWithContext = 18;
constexpr transaction_code_t kTxSessionOnPointerUpWithContext = 19;

// ICancellationSignal::cancel
constexpr transaction_code_t kTxCancelSignalCancel = 1;

// ISessionCallback transaction codes (verified in Nothing OS SDK 37 framework.jar)
constexpr transaction_code_t kTxSessionCbOnError = 4;
constexpr transaction_code_t kTxSessionCbOnAcquired = 3;
constexpr transaction_code_t kTxSessionCbOnEnrollmentProgress = 5;
constexpr transaction_code_t kTxSessionCbOnAuthSucceeded = 6;
constexpr transaction_code_t kTxSessionCbOnAuthFailed = 7;
constexpr transaction_code_t kTxSessionCbOnAuthSucceededWithResult = 17;

// IXiaomiFingerprint::extCmd(int cmd, int param)
constexpr const char* kXiaomiFpInstance =
    "vendor.xiaomi.hardware.fingerprintextension.IXiaomiFingerprint/default";
constexpr const char* kXiaomiFpDescriptor =
    "vendor.xiaomi.hardware.fingerprintextension.IXiaomiFingerprint";
constexpr transaction_code_t kTxXiaomiFpExtCmd = 1;

// mfp-daemon FodEngineCore::extCmd codes
constexpr int32_t kExtCmdTouchEnable = 1; // fodTouchEnable
constexpr int32_t kExtCmdCond1 = 3;       // lockout/precondition
constexpr int32_t kExtCmdFpState = 4;     // 0=IDLE, 1=AUTH, 3=ENROLL
constexpr int32_t kExtCmdLockout = 6;     // display/lockout reset

// ITouchFeature::setModeValue(int touchId, int mode, int value)
constexpr const char* kTouchFeatureInstance =
    "vendor.xiaomi.hw.touchfeature.ITouchFeature/default";
constexpr const char* kTouchFeatureDescriptor =
    "vendor.xiaomi.hw.touchfeature.ITouchFeature";
constexpr transaction_code_t kTxTouchSetModeValue = 9;
constexpr int32_t kTouchDevId = 0;
constexpr int32_t kTouchModeFod = 10;

// ISessionCallback::onAcquired(AcquiredInfo::VENDOR=7, vendorCode=22|23)
constexpr int8_t kAcquiredInfoVendor = 7;
constexpr int32_t kVendorFingerDown = 22;
constexpr int32_t kVendorFingerUp = 23;

constexpr const char* kLcdBacklightPath =
    "/sys/devices/platform/soc/soc:mtk-leds/leds/lcd-backlight/brightness";
constexpr const char* kDozeBrightnessPath =
    "/sys/class/mi_display/disp-DSI-0/doze_brightness";
constexpr const char* kBrightnessClonePath =
    "/sys/class/mi_display/disp-DSI-0/brightness_clone";
constexpr const char* kAwinicHapticDir =
    "/sys/bus/i2c/drivers/awinic_haptic/0-005a";

using DefineClassFn = AIBinder_Class* (*)(const char*, AIBinder_Class_onCreate,
                                          AIBinder_Class_onDestroy,
                                          AIBinder_Class_onTransact);
using AssociateClassFn = bool (*)(AIBinder*, const AIBinder_Class*);
using PrepareTxFn = binder_status_t (*)(AIBinder*, AParcel**);
using TransactFn = binder_status_t (*)(AIBinder*, transaction_code_t, AParcel**, AParcel**,
                                       binder_flags_t);
using WriteByteFn = binder_status_t (*)(AParcel*, int8_t);
using WriteInt32Fn = binder_status_t (*)(AParcel*, int32_t);
using ParcelDeleteFn = void (*)(AParcel*);
using CheckServiceFn = AIBinder* (*)(const char*);
using DecStrongFn = void (*)(AIBinder*);
using IsAliveFn = bool (*)(const AIBinder*);

DefineClassFn gOrigClassDefine = nullptr;
AssociateClassFn gOrigAssociateClass = nullptr;
PrepareTxFn gOrigPrepareTx = nullptr;
TransactFn gOrigTransact = nullptr;
WriteByteFn gOrigWriteByte = nullptr;
WriteInt32Fn gOrigWriteInt32 = nullptr;
ParcelDeleteFn gOrigParcelDelete = nullptr;
CheckServiceFn gOrigCheckService = nullptr;
DecStrongFn gOrigDecStrong = nullptr;
IsAliveFn gOrigIsAlive = nullptr;

AIBinder_Class_onTransact gOrigSessionOnTransact = nullptr;
AIBinder_Class_onTransact gOrigCancelOnTransact = nullptr;
AIBinder_Class* gSessionCbClass = nullptr;
AIBinder_Class* gXiaomiFpClass = nullptr;
AIBinder_Class* gTouchClass = nullptr;
std::atomic<AIBinder*> gSessionCbBinder{nullptr};
std::atomic<bool> gTouchDownActive{false};
std::atomic<int32_t> gDesiredFpState{0};
std::atomic<int32_t> gLastFpState{0};
std::atomic<int32_t> gLastOnBrightness{0};
std::atomic<bool> gLastAuthSucceeded{false};

enum class WorkKind { EXT_CMD, TOUCH_FOD, REAPPLY_BACKLIGHT, HAPTIC_PULSE };
struct WorkItem {
    WorkKind kind;
    int32_t cmd;
    int32_t param;
};

std::mutex gWorkMtx;
std::condition_variable gWorkCv;
std::deque<WorkItem> gWorkQueue;
bool gWorkerStarted = false;

thread_local bool tlInSessionCb = false;
thread_local AParcel* tlCbParcel = nullptr;
thread_local int tlArgStep = 0;
thread_local int8_t tlAcquiredInfo = -1;
thread_local int32_t tlVendorCode = -1;
thread_local int32_t tlEnrollRemaining = -1;

void ensureSymbols() {
    if (!gOrigClassDefine)
        gOrigClassDefine = reinterpret_cast<DefineClassFn>(dlsym(RTLD_NEXT, "AIBinder_Class_define"));
    if (!gOrigAssociateClass)
        gOrigAssociateClass = reinterpret_cast<AssociateClassFn>(dlsym(RTLD_NEXT, "AIBinder_associateClass"));
    if (!gOrigPrepareTx)
        gOrigPrepareTx = reinterpret_cast<PrepareTxFn>(dlsym(RTLD_NEXT, "AIBinder_prepareTransaction"));
    if (!gOrigTransact)
        gOrigTransact = reinterpret_cast<TransactFn>(dlsym(RTLD_NEXT, "AIBinder_transact"));
    if (!gOrigWriteByte)
        gOrigWriteByte = reinterpret_cast<WriteByteFn>(dlsym(RTLD_NEXT, "AParcel_writeByte"));
    if (!gOrigWriteInt32)
        gOrigWriteInt32 = reinterpret_cast<WriteInt32Fn>(dlsym(RTLD_NEXT, "AParcel_writeInt32"));
    if (!gOrigParcelDelete)
        gOrigParcelDelete = reinterpret_cast<ParcelDeleteFn>(dlsym(RTLD_NEXT, "AParcel_delete"));
    if (!gOrigCheckService)
        gOrigCheckService = reinterpret_cast<CheckServiceFn>(dlsym(RTLD_NEXT, "AServiceManager_checkService"));
    if (!gOrigDecStrong)
        gOrigDecStrong = reinterpret_cast<DecStrongFn>(dlsym(RTLD_NEXT, "AIBinder_decStrong"));
    if (!gOrigIsAlive)
        gOrigIsAlive = reinterpret_cast<IsAliveFn>(dlsym(RTLD_NEXT, "AIBinder_isAlive"));
}

bool writeSysfsVal(const char* name, const char* val) {
    char path[128];
    std::snprintf(path, sizeof(path), "%s/%s", kAwinicHapticDir, name);
    int fd = open(path, O_WRONLY);
    if (fd < 0) return false;
    write(fd, val, std::strlen(val));
    close(fd);
    return true;
}

bool isAwinicBusy() {
    char path[128];
    std::snprintf(path, sizeof(path), "%s/state", kAwinicHapticDir);
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    char buf[32] = {};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    return (n > 0 && std::strstr(buf, "1") != nullptr);
}

void triggerAwinicHaptic(bool skipIfBusy, int32_t durationMs) {
    if (durationMs <= 0) return;
    if (skipIfBusy && isAwinicBusy()) return;
    char durBuf[16];
    std::snprintf(durBuf, sizeof(durBuf), "%d", durationMs);
    writeSysfsVal("gain", "0x80");
    writeSysfsVal("activate_mode", "1");
    writeSysfsVal("duration", durBuf);
    writeSysfsVal("activate", "1");
}

int readIntSysfs(const char* path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    char buf[32] = {};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    return (n > 0) ? std::atoi(buf) : -1;
}

void clearDozeBrightnessIfSet() {
    int fd = open(kDozeBrightnessPath, O_RDONLY);
    if (fd < 0) return;
    char ch = '0';
    ssize_t n = read(fd, &ch, 1);
    close(fd);
    if (n == 1 && ch != '0') {
        int wfd = open(kDozeBrightnessPath, O_WRONLY);
        if (wfd >= 0) {
            write(wfd, "0", 1);
            close(wfd);
        }
    }
}

void writePanelBacklight(int target) {
    if (target <= 2) return;
    int fd = open(kLcdBacklightPath, O_WRONLY);
    if (fd < 0) return;
    char tmp[32];
    // leds_mtk quantizes 14-bit (0..16383) to 12-bit (target/4), so target-1 often maps
    // to the exact same DDIC level and gets deduplicated. Use a >=16 delta + 1 frame wait
    // to guarantee lcm_setbacklight_cmdq sends a real DSI packet to the panel DDIC.
    int kickVal = (target > 20) ? (target - 16) : (target + 16);
    int l1 = std::snprintf(tmp, sizeof(tmp), "%d", kickVal);
    write(fd, tmp, l1);
    usleep(12000);
    lseek(fd, 0, SEEK_SET);
    int l2 = std::snprintf(tmp, sizeof(tmp), "%d", target);
    write(fd, tmp, l2);
    close(fd);
}

void sampleNormalBrightness() {
    int dfd = open(kDozeBrightnessPath, O_RDONLY);
    char dozeCh = '0';
    if (dfd >= 0) {
        ssize_t n = read(dfd, &dozeCh, 1);
        close(dfd);
        if (n == 1 && dozeCh != '0') return;
    }
    int cur = readIntSysfs(kLcdBacklightPath);
    int cloneVal = readIntSysfs(kBrightnessClonePath);
    if (itachi_brightness::shouldSampleNormalBrightness(cur, cloneVal, dozeCh)) {
        gLastOnBrightness.store(std::max(cur, cloneVal), std::memory_order_release);
    }
}

void restoreBacklightBeforeLhbm(const char* source) {
    int saved = gLastOnBrightness.load(std::memory_order_acquire);
    int cur = readIntSysfs(kLcdBacklightPath);
    int cloneVal = readIntSysfs(kBrightnessClonePath);
    int target = itachi_brightness::computeRestoreTarget(cur, cloneVal, saved, 80);
    if (target > itachi_brightness::kDozeBrightnessFloor) {
        clearDozeBrightnessIfSet();
        if (readIntSysfs(kDozeBrightnessPath) > 0) return;
        writePanelBacklight(target);
        LOGI("Pre-LHBM backlight restore (%s: cur=%d clone=%d saved=%d -> target=%d)",
             source, cur, cloneVal, saved, target);
    }
}

void reapplyPanelBacklightAfterLhbm() {
    usleep(60000);
    clearDozeBrightnessIfSet();

    int saved = gLastOnBrightness.load(std::memory_order_acquire);
    int cur = readIntSysfs(kLcdBacklightPath);
    int cloneVal = readIntSysfs(kBrightnessClonePath);
    int ref = std::max(saved, std::max(0, cloneVal));
    // On fast FOD unlock, DisplayManager may update brightness_clone slightly after LHBM off
    for (int i = 0; i < 3 && (cur <= 0 || (ref > 0 && cur < (ref * 85) / 100 && cloneVal < (ref * 85) / 100)); ++i) {
        usleep(40000);
        clearDozeBrightnessIfSet();
        cur = readIntSysfs(kLcdBacklightPath);
        cloneVal = readIntSysfs(kBrightnessClonePath);
        ref = std::max(saved, std::max(0, cloneVal));
    }

    bool authOk = gLastAuthSucceeded.load(std::memory_order_acquire);
    int target = itachi_brightness::computeRestoreTarget(cur, cloneVal, authOk ? saved : 0, 90);
    if (target <= 0) {
        // Even when sysfs caches the right value (cur == cloneVal), Xiaomi mi-dsi-panel
        // DDIC can remain dim after LHBM exit; force a (target-1 -> target) hardware kick.
        int refKick = std::max(cur, std::max(cloneVal, authOk ? saved : 0));
        if (refKick > itachi_brightness::kDozeBrightnessFloor) {
            target = refKick;
        }
    }
    if (target > itachi_brightness::kDozeBrightnessFloor && readIntSysfs(kDozeBrightnessPath) <= 0) {
        writePanelBacklight(target);
        LOGI("Re-applied backlight after LHBM (cur=%d clone=%d saved=%d -> target=%d)",
             cur, cloneVal, saved, target);
    }

    // Second pass catches race where framework ramps or SF.setDisplayPowerMode finishes after LHBM release
    usleep(140000);
    clearDozeBrightnessIfSet();
    if (readIntSysfs(kDozeBrightnessPath) > 0) return;
    int cur2 = readIntSysfs(kLcdBacklightPath);
    int clone2 = readIntSysfs(kBrightnessClonePath);
    int target2 = itachi_brightness::computeRestoreTarget(cur2, clone2, authOk ? saved : 0, 90);
    if (target2 <= 0 && authOk) {
        int refKick2 = std::max(cur2, clone2);
        if (refKick2 > itachi_brightness::kDozeBrightnessFloor) {
            target2 = refKick2;
        }
    }
    if (target2 > itachi_brightness::kDozeBrightnessFloor) {
        writePanelBacklight(target2);
        LOGI("Re-applied backlight pass2 (cur=%d clone=%d saved=%d -> target=%d)",
             cur2, clone2, saved, target2);
    }
}

void workerLoop() {
    AIBinder* fpBinder = nullptr;
    AIBinder* touchBinder = nullptr;
    for (;;) {
        WorkItem item{};
        {
            std::unique_lock<std::mutex> lk(gWorkMtx);
            gWorkCv.wait(lk, [] { return !gWorkQueue.empty(); });
            item = gWorkQueue.front();
            gWorkQueue.pop_front();
        }

        if (item.kind == WorkKind::REAPPLY_BACKLIGHT) {
            reapplyPanelBacklightAfterLhbm();
            continue;
        }
        if (item.kind == WorkKind::HAPTIC_PULSE) {
            triggerAwinicHaptic(item.cmd == 0, item.param);
            continue;
        }

        ensureSymbols();
        if (!gOrigCheckService || !gOrigPrepareTx || !gOrigTransact ||
            !gOrigWriteInt32 || !gOrigParcelDelete) {
            continue;
        }

        if (item.kind == WorkKind::TOUCH_FOD) {
            if (touchBinder && gOrigIsAlive && !gOrigIsAlive(touchBinder)) {
                if (gOrigDecStrong) gOrigDecStrong(touchBinder);
                touchBinder = nullptr;
            }
            if (!touchBinder) {
                touchBinder = gOrigCheckService(kTouchFeatureInstance);
                if (touchBinder) {
                    if (!gTouchClass && gOrigClassDefine) {
                        gTouchClass = gOrigClassDefine(kTouchFeatureDescriptor, nullptr, nullptr, nullptr);
                    }
                    if (gTouchClass && gOrigAssociateClass) {
                        gOrigAssociateClass(touchBinder, gTouchClass);
                    }
                }
            }
            if (!touchBinder) continue;
            AParcel* in = nullptr;
            AParcel* out = nullptr;
            if (gOrigPrepareTx(touchBinder, &in) == STATUS_OK && in) {
                if (gOrigWriteInt32(in, kTouchDevId) == STATUS_OK &&
                    gOrigWriteInt32(in, kTouchModeFod) == STATUS_OK &&
                    gOrigWriteInt32(in, item.param) == STATUS_OK) {
                    binder_status_t st = gOrigTransact(touchBinder, kTxTouchSetModeValue, &in, &out, 0);
                    if (st == STATUS_OK && out) {
                        AStatus* ast = nullptr;
                        if (AParcel_readStatusHeader(out, &ast) == STATUS_OK && ast) {
                            AStatus_delete(ast);
                        }
                    } else if (st == STATUS_DEAD_OBJECT || st == STATUS_FAILED_TRANSACTION) {
                        if (gOrigDecStrong) gOrigDecStrong(touchBinder);
                        touchBinder = nullptr;
                    }
                    LOGI("ITouchFeature::setModeValue(FOD, %d) -> st=%d", item.param, st);
                } else {
                    gOrigParcelDelete(in);
                }
                if (in) gOrigParcelDelete(in);
                if (out) gOrigParcelDelete(out);
            }
            continue;
        }

        // WorkKind::EXT_CMD
        if (item.cmd == kExtCmdFpState && item.param != 0 &&
            gTouchDownActive.load(std::memory_order_acquire)) {
            continue;
        }

        if (fpBinder && gOrigIsAlive && !gOrigIsAlive(fpBinder)) {
            if (gOrigDecStrong) gOrigDecStrong(fpBinder);
            fpBinder = nullptr;
        }
        if (!fpBinder) {
            fpBinder = gOrigCheckService(kXiaomiFpInstance);
            if (fpBinder && gXiaomiFpClass && gOrigAssociateClass) {
                gOrigAssociateClass(fpBinder, gXiaomiFpClass);
            }
        }
        if (!fpBinder) continue;

        AParcel* in = nullptr;
        AParcel* out = nullptr;
        if (gOrigPrepareTx(fpBinder, &in) != STATUS_OK || !in) continue;
        if (gOrigWriteInt32(in, item.cmd) != STATUS_OK ||
            gOrigWriteInt32(in, item.param) != STATUS_OK) {
            gOrigParcelDelete(in);
            continue;
        }
        binder_status_t st = gOrigTransact(fpBinder, kTxXiaomiFpExtCmd, &in, &out, 0);
        if (st == STATUS_OK && out) {
            AStatus* replyStatus = nullptr;
            if (AParcel_readStatusHeader(out, &replyStatus) == STATUS_OK && replyStatus) {
                AStatus_delete(replyStatus);
            }
        }
        if (in) gOrigParcelDelete(in);
        if (out) gOrigParcelDelete(out);

        if (st == STATUS_OK && item.cmd == kExtCmdFpState) {
            gLastFpState.store(item.param, std::memory_order_release);
        } else if (st == STATUS_DEAD_OBJECT || st == STATUS_FAILED_TRANSACTION) {
            if (gOrigDecStrong) gOrigDecStrong(fpBinder);
            fpBinder = nullptr;
        }
        LOGI("IXiaomiFingerprint::extCmd(%d, %d) -> st=%d", item.cmd, item.param, st);
    }
}

void enqueueWork(std::initializer_list<WorkItem> items) {
    std::lock_guard<std::mutex> lk(gWorkMtx);
    if (!gWorkerStarted) {
        gWorkerStarted = true;
        std::thread(workerLoop).detach();
    }
    for (const auto& w : items) {
        gWorkQueue.push_back(w);
    }
    gWorkCv.notify_one();
}

void enqueueFpActive(int32_t targetState) {
    if (gTouchDownActive.load(std::memory_order_acquire)) return;
    const int32_t prev = gDesiredFpState.exchange(targetState, std::memory_order_acq_rel);
    if (prev == targetState && gLastFpState.load(std::memory_order_acquire) == targetState) {
        return;
    }
    enqueueWork({
        {WorkKind::TOUCH_FOD, 0, 1},
        {WorkKind::EXT_CMD, kExtCmdCond1, 1},
        {WorkKind::EXT_CMD, kExtCmdLockout, 0},
        {WorkKind::EXT_CMD, kExtCmdFpState, targetState},
        {WorkKind::EXT_CMD, kExtCmdTouchEnable, 1},
    });
}

void enqueueFpIdle() {
    const int32_t prev = gDesiredFpState.exchange(0, std::memory_order_acq_rel);
    if (prev == 0 && gLastFpState.load(std::memory_order_acquire) == 0) {
        return;
    }
    // Note: keep ITouchFeature FOD armed if screen-off FOD prop is enabled; mfp-daemon handles idle state via extCmd.
    enqueueWork({
        {WorkKind::EXT_CMD, kExtCmdCond1, 0},
        {WorkKind::EXT_CMD, kExtCmdFpState, 0},
        {WorkKind::EXT_CMD, kExtCmdTouchEnable, 0},
    });
}

binder_status_t hookedSessionOnTransact(AIBinder* binder, transaction_code_t code,
                                        const AParcel* in, AParcel* out) {
    // Arm FOD state BEFORE forwarding pointer down so mfp-daemon accepts LHBM/capture immediately
    if (code == kTxSessionAuthenticate || code == kTxSessionAuthenticateWithContext) {
        LOGI("ISession tx=%u (authenticate) -> syncing FOD state AUTH", code);
        gLastAuthSucceeded.store(false, std::memory_order_release);
        sampleNormalBrightness();
        enqueueFpActive(1);
    } else if (code == kTxSessionEnroll || code == kTxSessionEnrollWithContext) {
        LOGI("ISession tx=%u (enroll) -> syncing FOD state ENROLL", code);
        enqueueFpActive(3);
    } else if (code == kTxSessionOnPointerDown || code == kTxSessionOnPointerDownWithContext) {
        gLastAuthSucceeded.store(false, std::memory_order_release);
        gTouchDownActive.store(true, std::memory_order_release);
        restoreBacklightBeforeLhbm("onPointerDown");
        LOGI("ISession tx=%u (onPointerDown) -> touchDownActive=1", code);
    } else if (code == kTxSessionOnPointerUp || code == kTxSessionOnPointerUpWithContext) {
        gTouchDownActive.store(false, std::memory_order_release);
        LOGI("ISession tx=%u (onPointerUp) -> touchDownActive=0", code);
        enqueueWork({{WorkKind::REAPPLY_BACKLIGHT, 0, 0}});
    }

    binder_status_t st = gOrigSessionOnTransact
                             ? gOrigSessionOnTransact(binder, code, in, out)
                             : STATUS_UNKNOWN_TRANSACTION;

    if (st == STATUS_OK && code == kTxSessionClose) {
        LOGI("ISession tx=%u (close) -> syncing FOD state IDLE", code);
        gTouchDownActive.store(false, std::memory_order_release);
        enqueueFpIdle();
    } else if (code == kTxSessionOnUiReady || code == kTxSessionOnPointerDown ||
               code == kTxSessionOnPointerDownWithContext) {
        LOGI("ISession tx=%u handled -> st=%d", code, st);
    }
    return st;
}

binder_status_t hookedCancelOnTransact(AIBinder* binder, transaction_code_t code,
                                       const AParcel* in, AParcel* out) {
    binder_status_t st = gOrigCancelOnTransact
                             ? gOrigCancelOnTransact(binder, code, in, out)
                             : STATUS_UNKNOWN_TRANSACTION;
    if (st == STATUS_OK && code == kTxCancelSignalCancel) {
        LOGI("ICancellationSignal::cancel -> syncing FOD state IDLE");
        gTouchDownActive.store(false, std::memory_order_release);
        enqueueFpIdle();
    }
    return st;
}

} // namespace

extern "C" AIBinder_Class* AIBinder_Class_define(const char* interfaceDescriptor,
                                                 AIBinder_Class_onCreate onCreate,
                                                 AIBinder_Class_onDestroy onDestroy,
                                                 AIBinder_Class_onTransact onTransact) {
    ensureSymbols();
    if (!gOrigClassDefine) return nullptr;

    if (interfaceDescriptor &&
        std::strcmp(interfaceDescriptor,
                    "android.hardware.biometrics.fingerprint.ISession") == 0) {
        LOGI("Hooking ISession AIBinder_Class_define for Nothing OS FOD sync");
        gOrigSessionOnTransact = onTransact;
        return gOrigClassDefine(interfaceDescriptor, onCreate, onDestroy, hookedSessionOnTransact);
    }

    if (interfaceDescriptor &&
        std::strcmp(interfaceDescriptor,
                    "android.hardware.biometrics.common.ICancellationSignal") == 0) {
        LOGI("Hooking ICancellationSignal AIBinder_Class_define for FOD idle sync");
        gOrigCancelOnTransact = onTransact;
        return gOrigClassDefine(interfaceDescriptor, onCreate, onDestroy, hookedCancelOnTransact);
    }

    AIBinder_Class* cls = gOrigClassDefine(interfaceDescriptor, onCreate, onDestroy, onTransact);
    if (cls && interfaceDescriptor &&
        std::strcmp(interfaceDescriptor,
                    "android.hardware.biometrics.fingerprint.ISessionCallback") == 0) {
        gSessionCbClass = cls;
        LOGI("Captured ISessionCallback AIBinder_Class (%p)", cls);
    } else if (cls && interfaceDescriptor &&
               std::strcmp(interfaceDescriptor, kXiaomiFpDescriptor) == 0) {
        gXiaomiFpClass = cls;
        LOGI("Captured IXiaomiFingerprint AIBinder_Class (%p)", cls);
    } else if (cls && interfaceDescriptor &&
               std::strcmp(interfaceDescriptor, kTouchFeatureDescriptor) == 0) {
        gTouchClass = cls;
        LOGI("Captured ITouchFeature AIBinder_Class (%p)", cls);
    }
    return cls;
}

extern "C" bool AIBinder_associateClass(AIBinder* binder, const AIBinder_Class* clazz) {
    ensureSymbols();
    if (!gOrigAssociateClass) return false;
    bool ok = gOrigAssociateClass(binder, clazz);
    if (ok && binder && clazz && clazz == gSessionCbClass) {
        gSessionCbBinder.store(binder, std::memory_order_release);
    }
    return ok;
}

extern "C" binder_status_t AIBinder_prepareTransaction(AIBinder* binder, AParcel** parcel) {
    ensureSymbols();
    if (!gOrigPrepareTx) return STATUS_UNKNOWN_ERROR;
    binder_status_t st = gOrigPrepareTx(binder, parcel);
    if (st == STATUS_OK && binder && binder == gSessionCbBinder.load(std::memory_order_acquire) &&
        parcel && *parcel) {
        tlInSessionCb = true;
        tlCbParcel = *parcel;
        tlArgStep = 0;
        tlAcquiredInfo = -1;
        tlVendorCode = -1;
        tlEnrollRemaining = -1;
    } else {
        tlInSessionCb = false;
        tlCbParcel = nullptr;
    }
    return st;
}

extern "C" binder_status_t AParcel_writeByte(AParcel* parcel, int8_t val) {
    ensureSymbols();
    if (!gOrigWriteByte) return STATUS_UNKNOWN_ERROR;
    if (tlInSessionCb && parcel == tlCbParcel && tlArgStep == 0) {
        tlAcquiredInfo = val;
        tlArgStep = 1;
    }
    return gOrigWriteByte(parcel, val);
}

extern "C" binder_status_t AParcel_writeInt32(AParcel* parcel, int32_t val) {
    ensureSymbols();
    if (!gOrigWriteInt32) return STATUS_UNKNOWN_ERROR;
    if (tlInSessionCb && parcel == tlCbParcel) {
        if (tlArgStep == 0) {
            tlArgStep = 10;
        } else if (tlArgStep == 10) {
            tlEnrollRemaining = val;
            tlArgStep = 11;
        } else if (tlArgStep == 1) {
            tlVendorCode = val;
            tlArgStep = 2;
        }
    }
    return gOrigWriteInt32(parcel, val);
}

extern "C" binder_status_t AIBinder_transact(AIBinder* binder, transaction_code_t code,
                                             AParcel** in, AParcel** out,
                                             binder_flags_t flags) {
    ensureSymbols();
    if (!gOrigTransact) return STATUS_UNKNOWN_ERROR;

    const bool isCb = tlInSessionCb && in && *in == tlCbParcel &&
                      binder == gSessionCbBinder.load(std::memory_order_acquire);
    const int argStep = tlArgStep;
    const int8_t acqInfo = tlAcquiredInfo;
    const int32_t vCode = tlVendorCode;
    const int32_t enrollRem = tlEnrollRemaining;
    tlInSessionCb = false;
    tlCbParcel = nullptr;

    if (isCb && code == kTxSessionCbOnAcquired && argStep == 2) {
        const bool fpActive = (gDesiredFpState.load(std::memory_order_acquire) != 0);
        LOGI("ISessionCallback::onAcquired(info=%d, vendor=%d, active=%d)", acqInfo, vCode,
             fpActive ? 1 : 0);
        if (acqInfo == kAcquiredInfoVendor && vCode == kVendorFingerDown && fpActive) {
            gTouchDownActive.store(true, std::memory_order_release);
            restoreBacklightBeforeLhbm("vendorFingerDown");
            enqueueWork({{WorkKind::HAPTIC_PULSE, 0, 25}});
        }
    }

    binder_status_t st = gOrigTransact(binder, code, in, out, flags);

    if (isCb) {
        if (code == kTxSessionCbOnAcquired && argStep == 2 &&
            acqInfo == kAcquiredInfoVendor && vCode == kVendorFingerUp) {
            if (gTouchDownActive.exchange(false, std::memory_order_acq_rel)) {
                enqueueWork({{WorkKind::REAPPLY_BACKLIGHT, 0, 0}});
            }
        } else if (code == kTxSessionCbOnEnrollmentProgress && argStep == 11) {
            LOGI("ISessionCallback::onEnrollmentProgress(remaining=%d)", enrollRem);
            enqueueWork({{WorkKind::HAPTIC_PULSE, 1, 30}});
            if (enrollRem == 0) {
                gTouchDownActive.store(false, std::memory_order_release);
                enqueueFpIdle();
                enqueueWork({{WorkKind::REAPPLY_BACKLIGHT, 0, 0}});
            }
        } else if (code == kTxSessionCbOnError || code == kTxSessionCbOnAuthFailed ||
                   code == kTxSessionCbOnAuthSucceeded ||
                   code == kTxSessionCbOnAuthSucceededWithResult) {
            bool needReapply = false;
            if (code == kTxSessionCbOnAuthSucceeded ||
                code == kTxSessionCbOnAuthSucceededWithResult) {
                gLastAuthSucceeded.store(true, std::memory_order_release);
                enqueueWork({{WorkKind::HAPTIC_PULSE, 1, 35}});
                needReapply = true;
            } else if (gTouchDownActive.exchange(false, std::memory_order_acq_rel)) {
                needReapply = true;
            }
            if (code == kTxSessionCbOnAuthFailed) {
                enqueueWork({{WorkKind::HAPTIC_PULSE, 1, 50}});
            }
            if (code == kTxSessionCbOnError || code == kTxSessionCbOnAuthSucceeded ||
                code == kTxSessionCbOnAuthSucceededWithResult) {
                gTouchDownActive.store(false, std::memory_order_release);
                LOGI("ISessionCallback terminal tx=%u -> syncing FOD state IDLE", code);
                enqueueFpIdle();
            }
            if (needReapply) {
                enqueueWork({{WorkKind::REAPPLY_BACKLIGHT, 0, 0}});
            }
        }
    }

    return st;
}
