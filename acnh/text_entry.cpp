// The game's software keyboard told to the runtime each frame (plat::keyboard_text_entry): outside it, the PC keyboard's
// letters and Space press their buttons at once, instead of after the wait that keeps the first letter typed into a
// text entry from also pressing a button (runtime/src/input/pad_keys.h).
#include <cstdint>

#include <nx/guest.h>
#include <nx/runtime.h>

#include "acnh_types.h"
#include "mods/mods.h"
#include "platform/platform.h"

namespace nx {

namespace {

constexpr uint64_t kKeyboardLayoutMgr = 0x5255a60;  // SoftwareKeyboardLayoutMgr*
uint64_t g_main = 0;

void frame(CPU&) {
    const auto* mgr = *as<acnh::SoftwareKeyboardLayoutMgr*>(g_main + kKeyboardLayoutMgr);
    const acnh::SoftwareKeyboardKeys* keys = mgr && mgr->layout ? mgr->layout->keys : nullptr;
    plat::keyboard_text_entry(keys && keys->text_entry);
}

}  // namespace

void text_entry_install(uint64_t main) {  // game.cpp, on 3.0.3
    g_main = main;
    add_frame_callback(frame);
}

}  // namespace nx
