// The host Vulkan the NVN backend draws with: the headers, and the table of function pointers (vk_gen.cpp, generated
// by tools/generate/gen_vk.py) that nvn/vk/nvn_vk.cpp fills from the loader.
#pragma once

#define VK_NO_PROTOTYPES
#if defined(_WIN32)
#define VK_USE_PLATFORM_WIN32_KHR
#include <windows.h>
#elif defined(__ANDROID__)
#define VK_USE_PLATFORM_ANDROID_KHR
#endif
#include <vulkan/vulkan.h>

#include <cstring>
#include <string>

#include <nx/runtime.h>

#include "platform/platform.h"

namespace nx::vk {

using nx::CPU;

struct Entry {
    const char* name;
    PFN_vkVoidFunction* pfn;
};
extern const Entry g_entries[];
extern const size_t g_entry_count;

}  // namespace nx::vk
