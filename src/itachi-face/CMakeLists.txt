cmake_minimum_required(VERSION 3.18)
project(itachi-face CXX)

set(CMAKE_CXX_STANDARD 17)
set(ANDROID_ABI aarch64-v8a)

add_library(itachi_face_shim SHARED
    src/face_shim.cpp
)
target_link_libraries(itachi_face_shim
    "-lbinder_ndk"
    "-llog"
    "-ldl"
)
