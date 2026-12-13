// ChargingPolicy.h — Pure charging-limit and smart-charging policy helpers
// Author: @yooitachiijod
// License: Apache-2.0

#pragma once

namespace itachi_charging {

struct ChargingAction {
    int smartChg = 0;       // /sys/class/power_supply/battery/smart_chg
    int nightCharging = 0;  // /sys/class/power_supply/battery/night_charging
    bool inputSuspend = false; // /sys/class/power_supply/battery/input_suspend
};

/// Map Nothing OS `Settings.System.nt_battery_health` + current battery capacity
/// to Xiaomi micharge sysfs actions.
///
/// Modes:
///   0: Off (normal charging)
///   1: Smart Charging Mode (overnight steady charge)
///   2: Custom Charging Mode 70%
///   3: Custom Charging Mode 80%
///   4: Custom Charging Mode 90%
///
/// Custom modes apply a 2% hysteresis band (suspend at >= limit, resume at <= limit - 2)
/// to avoid rapid charger relay toggling around the threshold.
inline ChargingAction computeChargingActions(int mode, int capacity, bool currentlySuspended) {
    ChargingAction out{};
    if (mode == 1) {
        out.smartChg = 1;
        out.nightCharging = 1;
        out.inputSuspend = false;
        return out;
    }

    int limit = 0;
    if (mode == 2) limit = 70;
    else if (mode == 3) limit = 80;
    else if (mode == 4) limit = 90;

    if (limit > 0) {
        if (capacity >= limit) {
            out.inputSuspend = true;
        } else if (capacity <= limit - 2) {
            out.inputSuspend = false;
        } else {
            out.inputSuspend = currentlySuspended;
        }
        return out;
    }

    return out;
}

} // namespace itachi_charging
