// AuthorGate.cpp — Honest property-based build attribution check
// Author: @yooitachiijod
// License: Apache-2.0
#include "AuthorGate.h"

#include <android/log.h>
#include <sys/system_properties.h>
#include <cstring>

#define LOG_TAG "itachi-gate"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN,  LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace itachi {

namespace {

const char* slotName(LicenseSlot slot) {
    switch (slot) {
        case LicenseSlot::FOD: return "fod";
        case LicenseSlot::AOD: return "aod";
        case LicenseSlot::VIBRATOR: return "vibrator";
        case LicenseSlot::SENSORS: return "sensors";
        default: return "unknown";
    }
}

bool checkPropExact(const char* prop, const char* expected, const char* tag) {
    char propBuf[PROP_VALUE_MAX] = {};
    int len = __system_property_get(prop, propBuf);
    if (len <= 0) {
        LOGE("Author gate (%s): missing property %s (expected '%s' — check stage1 build.prop)",
             tag, prop, expected);
        return false;
    }
    if (std::strcmp(propBuf, expected) != 0) {
        LOGE("Author gate (%s): %s mismatch (got '%s', expected '%s')",
             tag, prop, propBuf, expected);
        return false;
    }
    return true;
}

} // namespace

bool checkAuthorGate(LicenseSlot slot, const char* licPath) {
    (void)licPath;
    const char* tag = slotName(slot);
#ifdef ITACHI_DEV
    LOGW("Author gate (%s): ITACHI_DEV build — skipping property check", tag);
    return true;
#else
    if (!checkPropExact(kAuthorProp, kAuthorTag, tag)) {
        return false;
    }
    if (!checkPropExact(kProjectProp, kProjectTag, tag)) {
        return false;
    }
    LOGI("Author gate (%s): OK (%s / %s)", tag, kAuthorTag, kProjectTag);
    return true;
#endif
}

} // namespace itachi
