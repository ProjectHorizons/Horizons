// NX_TRACE_LOAD=1: where a load's time goes. Each change of the stage in play, the scene manager's state or the screen
// wipe's is logged with the time of day, how long the last one lasted, its frames and its longest frame.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>

#include <nx/guest.h>
#include <nx/runtime.h>

#include "game_call.h"
#include "mods.h"
#include "platform.h"

namespace nx {

namespace {

uint64_t g_main = 0;

std::string now_state() {
    const auto* mgr = scene_mgr(g_main);
    const auto* fader = scene_fader(g_main);
    const acnh::FaderSeq* seq = fader ? fader->seq : nullptr;
    char b[160];
    std::snprintf(b, sizeof b, "%s scene %d req %d, fader keep %d seq %d kind %d/%d hold %d", stage_name(g_main).c_str(),
                  mgr ? mgr->state : -1, mgr ? mgr->request : -1, fader ? fader->keep : -1, seq ? seq->state : -1,
                  seq ? seq->close_kind : -1, seq ? seq->open_kind : -1, seq ? seq->hold : -1);
    return b;
}

void frame(CPU&) {
    static std::string last_state;
    static uint64_t from = plat::monotonic_ns(), last = from, longest = 0, first_frame = g_frame;
    const uint64_t now = plat::monotonic_ns();
    longest = std::max(longest, now - last), last = now;
    std::string s = now_state();
    if (s == last_state) return;
    const auto wall = std::chrono::system_clock::now().time_since_epoch();
    log("load: t %.3f frame %llu: %5.0f ms, %4llu frames, longest %3.0f ms | now %s",
        std::chrono::duration<double>(wall).count(), (unsigned long long)g_frame.load(), double(now - from) / 1e6,
        (unsigned long long)(g_frame - first_frame), double(longest) / 1e6, s.c_str());
    last_state = std::move(s), from = now, longest = 0, first_frame = g_frame;
}

}  // namespace

void load_trace_install(uint64_t main) {  // game.cpp, on 3.0.3
    if (!std::getenv("NX_TRACE_LOAD")) return;
    g_main = main;
    add_frame_callback(frame);
}

}  // namespace nx
