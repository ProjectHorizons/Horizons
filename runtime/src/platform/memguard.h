// What the memory guard (memguard.cpp) asks each system: memguard_win.cpp, memguard_mac.cpp, memguard_linux.cpp.
#pragma once

#include <cstdint>

namespace nx::plat {

uint64_t memory_footprint();              // this process's memory in bytes, 0 when it can't be read
double memory_limit_gb(const char* env);  // NX_MEM_LIMIT_GB's value: a positive number, else the system's default

}  // namespace nx::plat
