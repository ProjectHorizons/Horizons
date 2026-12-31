#include <cstdarg>
#include <cstdio>

#include "saves/save_log.h"
#if defined(__ANDROID__)
#include <android/log.h>
#endif

namespace nx {

void log(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
#if defined(__ANDROID__)
    __android_log_vprint(ANDROID_LOG_INFO, "nx_launcher", fmt, ap);
#else
    std::vfprintf(stderr, fmt, ap);
    std::fputc('\n', stderr);
#endif
    va_end(ap);
}

}  // namespace nx
