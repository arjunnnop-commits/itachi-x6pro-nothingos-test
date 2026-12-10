#pragma once

#include <android/binder_ibinder.h>

namespace itachi_vib {

class AwinicDevice;

/**
 * Registers android.hardware.vibrator.IVibrator/default with ServiceManager.
 */
bool registerVibratorService(AwinicDevice* device);

} // namespace itachi_vib
