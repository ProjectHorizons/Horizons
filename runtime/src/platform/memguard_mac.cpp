// The memory guard's macOS part (memguard.cpp): the physical footprint (what Activity Monitor shows, GPU memory included
// on Apple silicon), 8 GB (half of a 16 GB Mac) unless the player says otherwise.
#include "platform/memguard.h"

#include <mach/mach.h>

#include <cstdlib>

namespace nx::plat {

uint64_t memory_footprint() {
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) != KERN_SUCCESS) return 0;
    return info.phys_footprint;
}

double memory_limit_gb(const char* env) {
    const double gb = env ? std::atof(env) : 0.0;
    return gb > 0 ? gb : 8.0;
}

}  // namespace nx::plat
