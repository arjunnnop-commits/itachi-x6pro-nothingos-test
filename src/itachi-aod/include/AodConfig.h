#pragma once
// AodConfig.h — Constants for itachi-aod ColorOS AOD controller daemon
// Author: @yooitachiijod
// License: Apache-2.0

namespace itachi_aod {

static constexpr const char* kLogTag = "itachi-aod";
static constexpr const char* kAuthorProp = "ro.itachi.author";
static constexpr const char* kAuthorExpected = "@yooitachiijod";

static constexpr const char* kDozeBrightPath = "/sys/class/mi_display/disp-DSI-0/doze_brightness";
static constexpr const char* kBrightClonePath = "/sys/class/mi_display/disp-DSI-0/brightness_clone";
static constexpr const char* kLcdBacklightPath = "/sys/devices/platform/soc/soc:mtk-leds/leds/lcd-backlight/brightness";
static constexpr const char* kDrmDpmsPath = "/sys/class/drm/card0-DSI-1/dpms";
static constexpr const char* kDozeAlwaysOnProp = "persist.sys.doze_always_on";

static constexpr int kPollIntervalMs = 50;
static constexpr int kWakePollIntervalMs = 4;
static constexpr int kPowerIsInteractiveTxn = 21;

} // namespace itachi_aod
