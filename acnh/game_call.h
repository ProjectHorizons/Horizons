// Calling into the game from a frame callback (mods.h add_frame_callback): online.cpp, switch_player.cpp, model_reload.cpp
#pragma once

#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>

#include <nx/guest.h>
#include <nx/runtime.h>

#include "acnh_types.h"

namespace nx {

// The registers back as they were after it, as mods.cpp's host_call leaves them for the instruction the game was at
inline uint64_t guest_call(CPU& c, uint64_t fn, std::initializer_list<uint64_t> args) {
    const CPU saved = c;
    int k = 0;
    for (uint64_t a : args) c.x[k++] = a;
    call(c, fn);
    const uint64_t result = c.x[0];
    std::memcpy(c.x, saved.x, sizeof c.x);
    std::memcpy(c.v, saved.v, sizeof c.v);
    c.nf = saved.nf, c.zf = saved.zf, c.cf = saved.cf, c.vf = saved.vf;
    return result;
}

// The stage in play ("MainField", "Boot", "InvalidStage", ...): a sead::SafeString at main+54cdaf8
inline std::string stage_name(uint64_t main) {
    const char* name = as<sead::SafeString>(main + 0x54cdaf8)->string_top;
    return name ? name : "";
}

// Whether no scene change is under way: a door, the airport (switch_player.cpp)
bool scene_change_free(CPU& c, uint64_t main);

}  // namespace nx
