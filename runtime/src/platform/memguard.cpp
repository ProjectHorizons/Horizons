// Memory guard (Windows, macOS, Linux; memguard_android.cpp has its own): the process's memory is checked every 250 ms;
// past the limit (NX_MEM_LIMIT_GB) the process ends at once, so a leak can never push the machine into swap until it
// freezes. The footprint is logged every 30 s so growth shows early. memguard_<system>.cpp says what is counted.
#include "platform/memguard.h"

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include <nx/runtime.h>

#include "platform/platform.h"

namespace nx::plat {

void start_memory_guard() {
    const double gb = memory_limit_gb(std::getenv("NX_MEM_LIMIT_GB"));
    log("memory: guard on, limit %.1f GB (NX_MEM_LIMIT_GB)", gb);
    std::thread([gb] {
        constexpr double kGiB = double(1ull << 30);
        const uint64_t limit = uint64_t(gb * kGiB);
        uint64_t ticks = 0, peak = 0;
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            const uint64_t f = memory_footprint();
            peak = std::max(peak, f);
            if (++ticks % 120 == 0)
                log("memory: %.2f GB (peak %.2f GB, limit %.1f GB)", double(f) / kGiB, double(peak) / kGiB, gb);
            if (f <= limit) continue;
            char msg[160];
            std::snprintf(msg, sizeof msg, "memory: %.2f GB is over the %.1f GB limit (NX_MEM_LIMIT_GB): stopping",
                          double(f) / kGiB, gb);
            log("%s", msg);
            std::fprintf(stderr, "%s\n", msg);
            std::fflush(nullptr);
#if defined(_WIN32)
            TerminateProcess(GetCurrentProcess(), 3);
#else
            _exit(3);
#endif
        }
    }).detach();
}

uint64_t memguard_overlap_ns(uint64_t, uint64_t) { return 0; }

}  // namespace nx::plat
