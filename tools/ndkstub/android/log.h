#pragma once
enum { ANDROID_LOG_INFO = 4, ANDROID_LOG_ERROR = 6 };
extern "C" int __android_log_print(int prio, const char* tag, const char* fmt, ...);
