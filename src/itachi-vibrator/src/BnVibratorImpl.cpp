#include "BnVibratorImpl.h"
#include "AwinicDevice.h"
#include "VibratorConfig.h"
#include "binder_ndk_platform.h"

#include <algorithm>
#include <android/binder_parcel.h>
#include <android/binder_status.h>
#include <android/log.h>
#include <cstdint>
#include <dlfcn.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, itachi_vib::kLogTag, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, itachi_vib::kLogTag, __VA_ARGS__)

namespace itachi_vib {

namespace {

void writeOk(AParcel* out) {
    AStatus* st = AStatus_newOk();
    AParcel_writeStatusHeader(out, st);
    AStatus_delete(st);
}

void writeUnsupported(AParcel* out) {
    AStatus* st = AStatus_fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    AParcel_writeStatusHeader(out, st);
    AStatus_delete(st);
}

void* onCreate(void* args) { return args; }
void onDestroy(void*) {}

binder_status_t onTransact(AIBinder* binder,
                           transaction_code_t code,
                           const AParcel* in,
                           AParcel* out) {
    auto* dev = static_cast<AwinicDevice*>(AIBinder_getUserData(binder));
    if (!dev) return STATUS_UNEXPECTED_NULL;

    switch (code) {
    case 1: { // getCapabilities() -> int32_t
        writeOk(out);
        AParcel_writeInt32(out, kCapAmplitudeControl);
        return STATUS_OK;
    }
    case 2: { // off() -> void
        dev->off();
        writeOk(out);
        return STATUS_OK;
    }
    case 3: { // on(int32_t timeoutMs, IVibratorCallback cb) -> void
        int32_t timeoutMs = 0;
        AParcel_readInt32(in, &timeoutMs);
        dev->on(timeoutMs);
        writeOk(out);
        return STATUS_OK;
    }
    case 4: { // perform(Effect effect, EffectStrength strength, IVibratorCallback cb) -> int64_t
        int32_t effect = 0;
        int32_t strength = 1;
        AParcel_readInt32(in, &effect);
        AParcel_readInt32(in, &strength);
        int64_t ms = dev->performEffect(effect, strength);
        if (ms < 0) {
            writeUnsupported(out);
            return STATUS_OK;
        }
        writeOk(out);
        AParcel_writeInt64(out, ms);
        return STATUS_OK;
    }
    case 5: { // getSupportedEffects() -> Effect[]
        static constexpr int32_t kEffects[] = {0, 1, 2, 5, 21};
        writeOk(out);
        AParcel_writeInt32Array(out, kEffects, 5);
        return STATUS_OK;
    }
    case 6: { // setAmplitude(float amplitude) -> void
        float amp = 1.0f;
        AParcel_readFloat(in, &amp);
        dev->setAmplitude(amp);
        writeOk(out);
        return STATUS_OK;
    }
    case 7:   // setExternalControl
    case 14:  // alwaysOnEnable
    case 15:  // alwaysOnDisable
    {
        writeOk(out);
        return STATUS_OK;
    }
    case 8:   // getCompositionDelayMax
    case 9:   // getCompositionSizeMax
    case 11:  // getPrimitiveDuration
    case 21:  // getPwlePrimitiveDurationMax
    case 22:  // getPwleCompositionSizeMax
    case 27:  // getPwleV2PrimitiveDurationMaxMillis
    case 28:  // getPwleV2CompositionSizeMax
    case 29:  // getPwleV2PrimitiveDurationMinMillis
    {
        writeOk(out);
        AParcel_writeInt32(out, 0);
        return STATUS_OK;
    }
    case 10:  // getSupportedPrimitives
    case 13:  // getSupportedAlwaysOnEffects
    case 23:  // getSupportedBraking
    {
        writeOk(out);
        AParcel_writeInt32Array(out, nullptr, 0);
        return STATUS_OK;
    }
    case 12:  // compose
    case 16:  // getResonantFrequency
    case 17:  // getQFactor
    case 18:  // getFrequencyResolution
    case 19:  // getFrequencyMinimum
    case 20:  // getBandwidthAmplitudeMap
    case 24:  // composePwle
    case 25:  // performVendorEffect
    case 26:  // getFrequencyToOutputAccelerationMap
    case 30:  // composePwleV2
    {
        writeUnsupported(out);
        return STATUS_OK;
    }
    case 16777215: { // getInterfaceVersion
        writeOk(out);
        AParcel_writeInt32(out, kInterfaceVersion);
        return STATUS_OK;
    }
    case 16777214: { // getInterfaceHash
        writeOk(out);
        AParcel_writeString(out, "ea8742d6993e1a82917da38b9938e537aa74e326", 40);
        return STATUS_OK;
    }
    default:
        return STATUS_UNKNOWN_TRANSACTION;
    }
}

constexpr const char* kRichtapVibratorDescriptor =
    "vendor.aac.hardware.richtap.vibrator.IRichtapVibrator";

binder_status_t richtapOnTransact(AIBinder* binder,
                                  transaction_code_t code,
                                  const AParcel* in,
                                  AParcel* out) {
    auto* dev = static_cast<AwinicDevice*>(AIBinder_getUserData(binder));
    if (!dev) return STATUS_UNEXPECTED_NULL;

    switch (code) {
    case 1:   // oneway init(IRichtapCallback)
    case 2:   // oneway setDynamicScale(int32_t, IRichtapCallback)
    case 3:   // oneway setF0(int32_t, IRichtapCallback)
        return STATUS_OK;
    case 4:   // stop(IRichtapCallback)
        dev->off();
        if (out) writeOk(out);
        return STATUS_OK;
    case 5: { // oneway setAmplitude(int32_t, IRichtapCallback)
        int32_t amp = 255;
        if (AParcel_readInt32(in, &amp) == STATUS_OK) {
            float norm = std::clamp(static_cast<float>(amp) / 255.0f, 0.0f, 1.0f);
            dev->setAmplitude(norm);
        }
        return STATUS_OK;
    }
    case 6:   // performHeParam(int32_t, int32_t, int32_t, IRichtapCallback)
        if (out) writeOk(out);
        return STATUS_OK;
    case 7:   // oneway off(IRichtapCallback)
        dev->off();
        return STATUS_OK;
    case 8: { // oneway on(int32_t timeoutMs, IRichtapCallback)
        int32_t ms = 0;
        AParcel_readInt32(in, &ms);
        dev->on(ms);
        return STATUS_OK;
    }
    case 9: { // perform(int32_t effect, int8_t strength, IRichtapCallback) -> int32_t
        int32_t effect = 0;
        int8_t strength = 1;
        AParcel_readInt32(in, &effect);
        AParcel_readByte(in, &strength);
        int64_t ms = dev->performEffect(effect, static_cast<int32_t>(strength));
        if (out) {
            writeOk(out);
            AParcel_writeInt32(out, static_cast<int32_t>(ms > 0 ? ms : 15));
        }
        return STATUS_OK;
    }
    case 10:  // oneway performEnvelope(int32_t[], bool, int32_t, IRichtapCallback)
        dev->on(30);
        return STATUS_OK;
    case 11:  // oneway performRtp(ParcelFileDescriptor, IRichtapCallback)
        dev->performEffect(0, 1);
        return STATUS_OK;
    case 12: { // oneway performHe(int32_t looper, int32_t interval, int32_t amplitude, int32_t freq, int32_t[], cb)
        int32_t looper = 1, interval = 0, amplitude = 255, freq = 0;
        AParcel_readInt32(in, &looper);
        AParcel_readInt32(in, &interval);
        AParcel_readInt32(in, &amplitude);
        AParcel_readInt32(in, &freq);
        if (amplitude > 0) {
            float norm = std::clamp(static_cast<float>(amplitude) / 255.0f, 0.1f, 1.0f);
            dev->setAmplitude(norm);
        }
        dev->on(25);
        return STATUS_OK;
    }
    case 16777215: // getInterfaceVersion
        if (out) {
            writeOk(out);
            AParcel_writeInt32(out, 1);
        }
        return STATUS_OK;
    case 16777214: // getInterfaceHash
        if (out) {
            writeOk(out);
            AParcel_writeString(out, "notfrozen", 9);
        }
        return STATUS_OK;
    default:
        return STATUS_UNKNOWN_TRANSACTION;
    }
}

} // namespace

bool registerVibratorService(AwinicDevice* device) {
    AIBinder_Class* clazz = AIBinder_Class_define(
        kInterfaceDescriptor, onCreate, onDestroy, onTransact);
    if (!clazz) {
        LOGE("AIBinder_Class_define failed");
        return false;
    }
    AIBinder* binder = AIBinder_new(clazz, device);
    if (!binder) {
        LOGE("AIBinder_new failed");
        return false;
    }

    // Attach vendor.aac.hardware.richtap.vibrator.IRichtapVibrator extension
    AIBinder_Class* extClazz = AIBinder_Class_define(
        kRichtapVibratorDescriptor, onCreate, onDestroy, richtapOnTransact);
    if (extClazz) {
        AIBinder* extBinder = AIBinder_new(extClazz, device);
        if (extBinder) {
            using SetExtFn = binder_status_t (*)(AIBinder*, AIBinder*);
            void* lib = dlopen("libbinder_ndk.so", RTLD_NOW);
            auto setExt = lib ? reinterpret_cast<SetExtFn>(dlsym(lib, "AIBinder_setExtension")) : nullptr;
            if (setExt && setExt(binder, extBinder) == STATUS_OK) {
                LOGI("Attached IRichtapVibrator extension");
            } else {
                LOGE("AIBinder_setExtension failed");
            }
            AIBinder_decStrong(extBinder);
        }
    }

    binder_status_t st = AServiceManager_addService(binder, kServiceInstance);
    AIBinder_decStrong(binder);
    if (st != STATUS_OK) {
        LOGE("AServiceManager_addService(%s) failed: %d", kServiceInstance, st);
        return false;
    }
    LOGI("Registered: %s", kServiceInstance);
    return true;
}

} // namespace itachi_vib
