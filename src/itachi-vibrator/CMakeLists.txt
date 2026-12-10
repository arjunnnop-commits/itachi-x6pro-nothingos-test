cmake_minimum_required(VERSION 3.18)
project(itachi-vibrator CXX)

set(CMAKE_CXX_STANDARD 17)
set(ANDROID_ABI aarch64-v8a)

set(NDK "/opt/android-ndk")
set(LLVM_BIN "${NDK}/toolchains/llvm/prebuilt/linux-x86_64/bin")
set(SYSROOT "${NDK}/toolchains/llvm/prebuilt/linux-x86_64/sysroot")
set(TARGET "aarch64-linux-android34")

set(CMAKE_CXX_COMPILER "${LLVM_BIN}/clang++")
set(CMAKE_SYSROOT "${SYSROOT}")

set(COMMON_FLAGS
    "--target=${TARGET}"
    "-Wall" "-Wextra" "-Werror=return-type"
    "-ffunction-sections" "-fdata-sections"
    "-fstack-protector-strong"
    "-D_FORTIFY_SOURCE=2"
)
set(COMMON_LINK_FLAGS
    "-Wl,--gc-sections"
    "-Wl,-z,max-page-size=16384"
    "-Wl,-z,relro,-z,now"
    "-static-libstdc++"
)

include_directories(
    include
    ../itachi-hal/include
    "${SYSROOT}/usr/include"
    "${SYSROOT}/usr/include/aarch64-linux-android"
)

add_executable(itachi-vibrator
    src/main.cpp
    src/AwinicDevice.cpp
    src/BnVibratorImpl.cpp
)
target_compile_options(itachi-vibrator PRIVATE ${COMMON_FLAGS} "-O2")
target_link_options(itachi-vibrator PRIVATE ${COMMON_LINK_FLAGS})
target_link_libraries(itachi-vibrator
    "-lbinder_ndk"
    "-llog"
    "-lc++"
)
