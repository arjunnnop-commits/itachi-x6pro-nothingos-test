// AodController.cpp — ColorOS AOD <-> Xiaomi mi_display doze_brightness sync
// Author: @yooitachiijod
// License: Apache-2.0

#include "AodController.h"
#include "AodConfig.h"
#include "BrightnessPolicy.h"
#include "binder_ndk_platform.h"

#include <algorithm>
#include <android/binder_ibinder.h>
#include <android/binder_parcel.h>
#include <android/log.h>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, kLogTag, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, kLogTag, __VA_ARGS__)

namespace itachi_aod {

namespace {

void* remoteOnCreate(void*) { return nullptr; }
void remoteOnDestroy(void*) {}
binder_status_t remoteOnTransact(AIBinder*, transaction_code_t, const AParcel*, AParcel*) {
    return STATUS_UNKNOWN_TRANSACTION;
}

} // namespace

bool AodController::isScreenInteractive() {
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

int AodController::readIntSysfs(const char* path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    char buf[32] = {};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return -1;
    return std::atoi(buf);
}

int AodController::readBrightnessClone() {
    return readIntSysfs(kBrightClonePath);
}

int AodController::readLcdBacklight() {
    return readIntSysfs(kLcdBacklightPath);
}

char AodController::readDozeBrightness() {
    int fd = open(kDozeBrightPath, O_RDONLY);
    if (fd < 0) return '0';
    char ch = '0';
    ssize_t n = read(fd, &ch, 1);
    close(fd);
    return (n == 1) ? ch : '0';
}

bool AodController::writeDozeBrightness(char val) {
    int wfd = open(kDozeBrightPath, O_WRONLY);
    if (wfd < 0) return false;
    ssize_t n = write(wfd, &val, 1);
    close(wfd);
    if (n == 1) {
        mLastWritten = val;
        return true;
    }
    return false;
}

void AodController::resetDozeBrightness() {
    if (readDozeBrightness() != '0') {
        writeDozeBrightness('0');
    }
}

void AodController::startWakeHold(std::chrono::steady_clock::time_point now, int durationMs) {
    mWakeHoldActive = true;
    mWakeFirstKickDone = false;
    mWakeMidKickDone = false;
    mRampSettledTicks = 0;
    mWakeStartedAt = now;
    mWakeHoldUntil = now + std::chrono::milliseconds(durationMs);
    reapplyBacklight(true);
}

void AodController::reapplyBacklight(bool kickTransition) {
    if (!isScreenInteractive()) return;
    // Ensure doze_brightness is cleared before writing normal backlight,
    // otherwise mtk_drm drops it with "lcm_setbacklight_cmdq: return when aod on".
    if ((kickTransition || mLastWritten != '0') && readDozeBrightness() != '0') {
        writeDozeBrightness('0');
    }
    if (readDozeBrightness() != '0') return;
    int cloneVal = readBrightnessClone();
    int fd = open(kLcdBacklightPath, O_RDWR);
    if (fd < 0) return;
    char buf[32] = {};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    if (n <= 0) {
        close(fd);
        return;
    }
    int cur = std::atoi(buf);
    int thresholdPct = mWakeHoldActive ? 90 : 85;
    int target = itachi_brightness::computeRestoreTarget(cur, cloneVal, mLastOnBrightness, thresholdPct);
    if (target <= 0 && kickTransition && cloneVal > itachi_brightness::kDozeBrightnessFloor) {
        target = std::max(cur, cloneVal);
    }
    if (target <= 0) {
        close(fd);
        return;
    }
    if (target > 2 && cur != target) {
        char tmp[32];
        if (kickTransition || cur <= 200) {
            int kickVal = (target > 20) ? (target - 16) : (target + 16);
            int len1 = std::snprintf(tmp, sizeof(tmp), "%d", kickVal);
            lseek(fd, 0, SEEK_SET);
            write(fd, tmp, len1);
            usleep(12000);
        }
        int len2 = std::snprintf(tmp, sizeof(tmp), "%d", target);
        lseek(fd, 0, SEEK_SET);
        write(fd, tmp, len2);
        if (!mWakeFirstKickDone || cur <= 200) {
            LOGI("[AOD] Restored panel backlight (cur=%d clone=%d saved=%d -> target=%d) on DOZE exit",
                 cur, cloneVal, mLastOnBrightness, target);
        }
    } else if (kickTransition && target > 2) {
        char tmp[32];
        int kickVal = (target > 20) ? (target - 16) : (target + 16);
        int len1 = std::snprintf(tmp, sizeof(tmp), "%d", kickVal);
        lseek(fd, 0, SEEK_SET);
        write(fd, tmp, len1);
        usleep(12000);
        int len2 = std::snprintf(tmp, sizeof(tmp), "%d", target);
        lseek(fd, 0, SEEK_SET);
        write(fd, tmp, len2);
        LOGI("[AOD] Kicked panel backlight (cur=%d clone=%d -> target=%d) after DOZE exit",
             cur, cloneVal, target);
    }
    mWakeFirstKickDone = true;
    close(fd);
}

bool AodController::isDisplayDpmsOn() {
    int fd = open(kDrmDpmsPath, O_RDONLY);
    if (fd < 0) return true; // fallback if node unavailable
    char buf[16] = {};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n < 2) return true;
    return (buf[0] == 'O' && buf[1] == 'n');
}

int AodController::tick() {
    auto now = std::chrono::steady_clock::now();
    bool interactive = isScreenInteractive();
    int cloneVal = readBrightnessClone();
    bool dpmsOn = isDisplayDpmsOn();

    // Only write doze_brightness=2 when the panel is actually powered ON in DOZE
    // (!interactive && cloneVal == 0 && dpmsOn). When Power Saving AOD turns the
    // panel OFF (dpmsOn == false), reset settle/state so any subsequent OFF -> DOZE
    // wake (single-tap, notification, pickup) cleanly re-sends doze_brightness=2
    // after lcm_panel_vci_enable completes (~400ms).
    if (!interactive && cloneVal == 0) {
        mWakeHoldActive = false;
        mWakeFirstKickDone = false;
        mLowOnStreakTicks = 0;
        mIdleDozeCheckTicks = 0;
        if (!dpmsOn) {
            mDozeSettleTicks = 0;
            mLastWritten = '0';
        } else if (mLastWritten == '2' && readDozeBrightness() != '2') {
            // Kernel cleared doze_brightness (e.g., lcm_panel_vci_disable turning
            // Power Saving AOD OFF just before DRM dpms flips to Off). Reset settle
            // counter instead of immediately hammering '2' into a powering-off DDIC.
            mLastWritten = '0';
            mDozeSettleTicks = 0;
        } else {
            if (mDozeSettleTicks < 6) {
                ++mDozeSettleTicks;
            }
            if (mDozeSettleTicks >= 2 && mLastWritten != '2' && !isScreenInteractive()) {
                // If kernel cached '2' across OFF->DOZE, toggle 0->2 so DDIC receives cmd
                if (readDozeBrightness() == '2') {
                    writeDozeBrightness('0');
                }
                if (writeDozeBrightness('2')) {
                    LOGI("[AOD] Entered DOZE LBM (doze_brightness=2)");
                }
            }
        }
    } else if (interactive || cloneVal > 0) {
        mDozeSettleTicks = 0;
        if (mLastWritten != '0' || !mLastInteractive) {
            if (readDozeBrightness() != '0' && writeDozeBrightness('0')) {
                LOGI("[AOD] Exited DOZE LBM -> normal (doze_brightness=0)");
            } else {
                mLastWritten = '0';
            }
        }
        if (!mLastInteractive && interactive) {
            // Hold panel backlight at pre-AOD level across Framework's 0->target
            // wake ramp (~600ms) and LHBM release window.
            startWakeHold(now, 900);
        } else if (interactive && mLastCloneVal == 0 && cloneVal > 0 && !mWakeHoldActive) {
            startWakeHold(now, 750);
        } else if (interactive && mWakeHoldActive) {
            int freshClone = readBrightnessClone();
            bool minHoldDone = (now - mWakeStartedAt >= std::chrono::milliseconds(550));
            int cloneMargin = std::clamp(mLastOnBrightness / 10, 12, 120);
            bool cloneAtTarget = (mLastOnBrightness > 0 && freshClone >= mLastOnBrightness - cloneMargin);
            if (!cloneAtTarget) {
                mRampSettledTicks = 0;
            }
            bool rampFinished = minHoldDone && cloneAtTarget && (++mRampSettledTicks >= 3);
            if (now >= mWakeHoldUntil || rampFinished) {
                reapplyBacklight(true);
                mWakeHoldActive = false;
            } else if (!mWakeMidKickDone && (now - mWakeStartedAt >= std::chrono::milliseconds(140))) {
                // Force a DDIC hardware kick after SF.setDisplayPowerMode(ON) completes (~30-80ms)
                mWakeMidKickDone = true;
                reapplyBacklight(true);
            } else {
                reapplyBacklight(false);
            }
        } else if (interactive && mLastInteractive && !mWakeHoldActive) {
            // Avoid polling kernel doze_brightness every 50ms while settled interactive
            if (++mIdleDozeCheckTicks >= 20) {
                mIdleDozeCheckTicks = 0;
                if (readDozeBrightness() != '0') {
                    writeDozeBrightness('0');
                }
            }
            char dozeCh = readDozeBrightness();
            int curLcd = readLcdBacklight();
            if (dozeCh == '0' && cloneVal > itachi_brightness::kDozeBrightnessFloor) {
                int stableTol = std::max(4, cloneVal / 50);
                if (std::abs(cloneVal - mCandidateBrightness) <= stableTol) {
                    ++mCandidateStableTicks;
                } else {
                    mCandidateBrightness = cloneVal;
                    mCandidateStableTicks = 1;
                }
                if (itachi_brightness::shouldSampleNormalBrightness(curLcd, cloneVal, dozeCh)) {
                    if (mCandidateStableTicks >= 2) {
                        mLastOnBrightness = std::max(curLcd, cloneVal);
                    }
                    mLowOnStreakTicks = 0;
                } else if (mCandidateStableTicks >= 8 && curLcd > cloneVal + stableTol) {
                    // Framework slider was lowered below stale mLastOnBrightness; converge back to cloneVal
                    mLastOnBrightness = cloneVal;
                    mLowOnStreakTicks = 0;
                    reapplyBacklight(true);
                } else if (itachi_brightness::needsFastWakeCatch(curLcd, cloneVal, mLastOnBrightness, 85)) {
                    mLowOnStreakTicks = 0;
                    mWakeHoldActive = true;
                    mWakeFirstKickDone = false;
                    mWakeHoldUntil = now + std::chrono::milliseconds(850);
                    reapplyBacklight(true);
                } else {
                    mLowOnStreakTicks = 0;
                }
            } else if (dozeCh == '0' &&
                       itachi_brightness::needsFastWakeCatch(curLcd, cloneVal, mLastOnBrightness, 85)) {
                // Catch ultra-fast AOD->wake where cloneVal is still 0
                if (++mLowOnStreakTicks >= 2) {
                    mLowOnStreakTicks = 0;
                    mWakeHoldActive = true;
                    mWakeFirstKickDone = false;
                    mWakeHoldUntil = now + std::chrono::milliseconds(850);
                    reapplyBacklight(true);
                }
            } else {
                mLowOnStreakTicks = 0;
            }
        }
    }

    mLastInteractive = interactive;
    mLastCloneVal = cloneVal;
    return mWakeHoldActive ? kWakePollIntervalMs : kPollIntervalMs;
}

} // namespace itachi_aod
