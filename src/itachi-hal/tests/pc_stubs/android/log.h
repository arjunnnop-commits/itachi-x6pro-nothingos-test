// pc stub: android/log.h
#pragma once
#define ANDROID_LOG_INFO  4
#define ANDROID_LOG_WARN  5
#define ANDROID_LOG_ERROR 6
// __android_log_print is overridden by macro in test file before this is included
// Provide a declaration so it compiles when the macro hasn't been set yet
#ifndef __android_log_print
#ifdef __cplusplus
extern "C"
#endif
int __android_log_print(int prio, const char* tag, const char* fmt, ...);
#endif
