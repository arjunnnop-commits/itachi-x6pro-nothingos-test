// face_shim.cpp — LD_PRELOAD shim for Xiaomi mifaced (IFace V3) on Oplus OxygenOS 16
// Translates deprecated V1/V2 ISession calls:
//   authenticate (5)       -> authenticateWithContext (15)
//   enroll (4)             -> enrollWithContext (16)
//   detectInteraction (6)  -> detectInteractionWithContext (17)

#include <android/binder_ibinder.h>
#include <android/binder_parcel.h>
#include <android/log.h>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <vector>

#define LOG_TAG "itachi-face"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN,  LOG_TAG, __VA_ARGS__)

namespace {

constexpr const char* kSessionDesc = "android.hardware.biometrics.face.ISession";
constexpr transaction_code_t kTxnEnroll = 4;
constexpr transaction_code_t kTxnAuthenticate = 5;
constexpr transaction_code_t kTxnDetectInteraction = 6;
constexpr transaction_code_t kTxnAuthWithContext = 15;
constexpr transaction_code_t kTxnEnrollWithContext = 16;
constexpr transaction_code_t kTxnDetectWithContext = 17;

using FnDefineClass = AIBinder_Class* (*)(const char*,
                                          AIBinder_Class_onCreate,
                                          AIBinder_Class_onDestroy,
                                          AIBinder_Class_onTransact);

AIBinder_Class_onTransact gOrigSessionTransact = nullptr;

// Write a default non-null android.hardware.biometrics.common.OperationContext (V3)
void writeDefaultOperationContext(AParcel* p) {
    AParcel_writeInt32(p, 1); // non-null parcelable
    int32_t startPos = AParcel_getDataPosition(p);
    AParcel_writeInt32(p, 0); // placeholder for parcelable size

    AParcel_writeInt32(p, 0); // id = 0
    AParcel_writeBool(p, false); // isAod = false
    AParcel_writeBool(p, false); // isCrypto = false
    AParcel_writeInt32(p, 0); // wakeReason = UNKNOWN (0)
    AParcel_writeInt32(p, 0); // displayState = UNKNOWN (0)
    AParcel_writeInt32(p, -1); // authenticateReason = null (-1 for nullable union in NDK!)
    AParcel_writeInt32(p, 0); // foldState = UNKNOWN (0)

    int32_t endPos = AParcel_getDataPosition(p);
    AParcel_setDataPosition(p, startPos);
    AParcel_writeInt32(p, endPos - startPos);
    AParcel_setDataPosition(p, endPos);
}

binder_status_t shimSessionTransact(AIBinder* binder,
                                    transaction_code_t code,
                                    const AParcel* in,
                                    AParcel* out) {
    if (!gOrigSessionTransact) return STATUS_UNKNOWN_ERROR;

    if (code == kTxnAuthenticate) {
        int64_t operationId = 0;
        AParcel_readInt64(in, &operationId);
        AParcel* in2 = nullptr;
        if (AIBinder_prepareTransaction(binder, &in2) == STATUS_OK && in2) {
            AParcel_writeInt64(in2, operationId);
            writeDefaultOperationContext(in2);
            // Position in2 right after interface token (same as `in` on entry to onTransact)
            int32_t pos = AParcel_getDataPosition(in2);
            (void)pos;
            // Read interface token off in2? Wait: AIBinder_prepareTransaction leaves position AFTER token!
            // Rewind to just after token:
            AParcel* tokOnly = nullptr;
            int32_t tokEnd = 0;
            if (AIBinder_prepareTransaction(binder, &tokOnly) == STATUS_OK && tokOnly) {
                tokEnd = AParcel_getDataPosition(tokOnly);
                AParcel_delete(tokOnly);
            }
            AParcel_setDataPosition(in2, tokEnd);
            binder_status_t st = gOrigSessionTransact(binder, kTxnAuthWithContext, in2, out);
            LOGI("Shim: authenticateWithContext(15) -> st=%d", st);
            AParcel_delete(in2);
            return st;
        }
    } else if (code == kTxnDetectInteraction) {
        AParcel* in2 = nullptr;
        if (AIBinder_prepareTransaction(binder, &in2) == STATUS_OK && in2) {
            int32_t tokEnd = AParcel_getDataPosition(in2);
            writeDefaultOperationContext(in2);
            AParcel_setDataPosition(in2, tokEnd);
            LOGI("Shim: detectInteraction -> detectInteractionWithContext(17)");
            binder_status_t st = gOrigSessionTransact(binder, kTxnDetectWithContext, in2, out);
            AParcel_delete(in2);
            return st;
        }
    } else if (code == kTxnEnroll) {
        // Check if `in` already has OperationContext or needs it:
        // Wait: in V1/V2 enroll has (HardwareAuthToken, EnrollmentType, Feature[], NativeHandle)
        // We can copy marshaled bytes and append OperationContext if needed
        int32_t curPos = AParcel_getDataPosition(in);
        int32_t totalSize = AParcel_getDataSize(in);
        std::vector<uint8_t> raw(static_cast<size_t>(totalSize > 0 ? totalSize : 0));
        if (totalSize > 0 && AParcel_marshal(in, raw.data(), 0, static_cast<size_t>(totalSize)) == STATUS_OK) {
            AParcel* in2 = nullptr;
            if (AIBinder_prepareTransaction(binder, &in2) == STATUS_OK && in2) {
                AParcel_unmarshal(in2, raw.data(), static_cast<size_t>(totalSize));
                AParcel_setDataPosition(in2, totalSize);
                writeDefaultOperationContext(in2);
                AParcel_setDataPosition(in2, curPos);
                LOGI("Shim: enroll -> enrollWithContext(16)");
                binder_status_t st = gOrigSessionTransact(binder, kTxnEnrollWithContext, in2, out);
                AParcel_delete(in2);
                return st;
            }
        }
    }

    return gOrigSessionTransact(binder, code, in, out);
}

} // namespace

extern "C" AIBinder_Class* AIBinder_Class_define(
    const char* interfaceDescriptor,
    AIBinder_Class_onCreate onCreate,
    AIBinder_Class_onDestroy onDestroy,
    AIBinder_Class_onTransact onTransact) {
    static FnDefineClass realDefine = nullptr;
    if (!realDefine) {
        realDefine = reinterpret_cast<FnDefineClass>(dlsym(RTLD_NEXT, "AIBinder_Class_define"));
    }
    if (!realDefine) return nullptr;

    if (interfaceDescriptor && std::strcmp(interfaceDescriptor, kSessionDesc) == 0 && onTransact) {
        LOGI("Hooked %s AIBinder_Class_define!", interfaceDescriptor);
        gOrigSessionTransact = onTransact;
        return realDefine(interfaceDescriptor, onCreate, onDestroy, shimSessionTransact);
    }
    return realDefine(interfaceDescriptor, onCreate, onDestroy, onTransact);
}
