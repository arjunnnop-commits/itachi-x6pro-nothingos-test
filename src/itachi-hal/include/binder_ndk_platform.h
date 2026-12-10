#pragma once
// binder_ndk_platform.h — Platform/APEX symbols present in device /system/lib64/libbinder_ndk.so
// Verified via llvm-nm -D evidence/phone/native/libbinder_ndk.so
#include <android/binder_ibinder.h>
#include <android/binder_status.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

binder_status_t AServiceManager_addService(AIBinder* binder, const char* instance);
AIBinder* AServiceManager_checkService(const char* instance);
bool ABinderProcess_setThreadPoolMaxThreadCount(uint32_t numThreads);
void ABinderProcess_startThreadPool(void);
void ABinderProcess_joinThreadPool(void);

#ifdef __cplusplus
}
#endif
