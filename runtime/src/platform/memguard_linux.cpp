// The memory guard's Linux part (memguard.cpp): the resident memory (/proc/self/statm; the guest heap, host allocations
// and what the GPU driver maps into us), 10 GB unless the player says otherwise.
#include "platform/memguard.h"

#include <unistd.h>

#include <cstdio>
#include <cstdlib>

namespace nx::plat {

uint64_t memory_footprint() {
    FILE* f = std::fopen("/proc/self/statm", "r");
    if (!f) return 0;
    unsigned long long size = 0, resident = 0;
    int n = std::fscanf(f, "%llu %llu", &size, &resident);
    std::fclose(f);
    return n == 2 ? uint64_t(resident) * uint64_t(sysconf(_SC_PAGESIZE)) : 0;
}

double memory_limit_gb(const char* env) {
    const double gb = env ? std::atof(env) : 0.0;  // as the launcher sets it: the same when another program starts the game
    return gb > 0 ? gb : 10.0;
}

}  // namespace nx::plat
