#pragma once

#include <cstdint>
#include <mutex>

namespace itachi_vib {

/**
 * Low-level sysfs controller for aw86927 linear resonant actuator.
 */
class AwinicDevice {
public:
    AwinicDevice();

    bool isAvailable() const { return mAvailable; }
    void on(int32_t timeoutMs);
    void off();
    void setAmplitude(float amplitude);

    /**
     * Trigger a predefined Effect (CLICK, DOUBLE_CLICK, TICK, HEAVY_CLICK, TEXTURE_TICK).
     * Returns duration in ms, or -1 if unsupported.
     */
    int64_t performEffect(int32_t effect, int32_t strength);

private:
    bool writeAttr(const char* attr, const char* val);
    void applyGainLocked(int32_t gain);

    std::mutex mLock;
    bool mAvailable{false};
    int32_t mCurrentGain{0x80};
};

} // namespace itachi_vib
