#include "AwinicDevice.h"
#include "VibratorConfig.h"

#include <android/log.h>
#include <algorithm>
#include <cstdio>
#include <string>
#include <unistd.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, itachi_vib::kLogTag, __VA_ARGS__)

namespace itachi_vib {

AwinicDevice::AwinicDevice() {
    std::string actPath = std::string(kHapticBaseDir) + "/activate";
    mAvailable = (access(actPath.c_str(), W_OK) == 0);
    LOGI("AwinicDevice aw86927 available=%d", mAvailable ? 1 : 0);
}

bool AwinicDevice::writeAttr(const char* attr, const char* val) {
    std::string path = std::string(kHapticBaseDir) + "/" + attr;
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    std::fputs(val, f);
    std::fclose(f);
    return true;
}

void AwinicDevice::applyGainLocked(int32_t gain) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%02x", gain);
    writeAttr("gain", buf);
}

void AwinicDevice::on(int32_t timeoutMs) {
    if (!mAvailable || timeoutMs <= 0) return;
    std::lock_guard<std::mutex> lock(mLock);
    char durBuf[16];
    std::snprintf(durBuf, sizeof(durBuf), "%d", timeoutMs);
    writeAttr("activate_mode", "1");
    applyGainLocked(mCurrentGain);
    writeAttr("duration", durBuf);
    writeAttr("activate", "1");
}

void AwinicDevice::off() {
    if (!mAvailable) return;
    std::lock_guard<std::mutex> lock(mLock);
    writeAttr("activate", "0");
}

void AwinicDevice::setAmplitude(float amplitude) {
    if (!mAvailable) return;
    float clamped = std::max(0.0f, std::min(1.0f, amplitude));
    int32_t gain = kMinGain + static_cast<int32_t>(clamped * (kMaxGain - kMinGain));
    std::lock_guard<std::mutex> lock(mLock);
    mCurrentGain = gain;
    applyGainLocked(gain);
}

int64_t AwinicDevice::performEffect(int32_t effect, int32_t strength) {
    if (!mAvailable || effect < 0) return -1;

    int32_t baseMs = 18;
    switch (effect) {
    case 0:  // CLICK
        baseMs = 15;
        break;
    case 1:  // DOUBLE_CLICK / Oplus light tap
        baseMs = 18;
        break;
    case 2:  // TICK
    case 21: // TEXTURE_TICK
        baseMs = 10;
        break;
    case 3:  // THUD / Oplus back/toggle
    case 4:  // POP
    case 5:  // HEAVY_CLICK
        baseMs = 25;
        break;
    default:
        // ColorOS OplusPrebakedSegment / OplusVibrationEffectSegment IDs (49, 69, 471, etc.)
        baseMs = (effect >= 400) ? 30 : 18;
        break;
    }

    int32_t gain = 0x68;
    if (strength == 0) gain = 0x40;      // LIGHT
    else if (strength == 1) gain = 0x60; // MEDIUM
    else if (strength >= 2) gain = 0x80; // STRONG

    std::lock_guard<std::mutex> lock(mLock);
    char durBuf[16];
    std::snprintf(durBuf, sizeof(durBuf), "%d", baseMs);
    writeAttr("activate_mode", "1");
    applyGainLocked(gain);
    writeAttr("duration", durBuf);
    writeAttr("activate", "1");
    return baseMs;
}

} // namespace itachi_vib
