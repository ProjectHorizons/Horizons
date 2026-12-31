// The memory guard's Windows part (memguard.cpp): the private commit (PrivateUsage: the guest heap, host allocations and
// what the GPU driver commits for us; with an integrated GPU that includes its "video" memory).
#include "platform/memguard.h"

#include <windows.h>
#include <psapi.h>

#include <cstdlib>

namespace nx::plat {

uint64_t memory_footprint() {
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof pmc;
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof pmc))
        return 0;
    return uint64_t(pmc.PrivateUsage);
}

// The default: half the machine's RAM, at least 8. The driver's commits for the GPU count too, and supersampling with frame generation (5120x2880 targets and their copies) passed 8 GB
// without a leak; half the RAM still stops one long before swap.
double memory_limit_gb(const char* env) {
    double gb = env ? std::atof(env) : 0.0;
    if (gb > 0) return gb;
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof ms;
    const double half = GlobalMemoryStatusEx(&ms) ? double(ms.ullTotalPhys) / double(1ull << 30) / 2.0 : 0.0;
    return half > 8.0 ? half : 8.0;
}

}  // namespace nx::plat
