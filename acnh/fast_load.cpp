// Loads run the game's frames as fast as they come while the loading screen covers the picture. Much of a load is
// counted in frames, not in work: 120 to wait out the title's scene (System_Title's WaitFrame), 45 for the boot's
// backup check, some 36 to leave each scene, a poll a frame of every step in between. The same frames run in the same
// order, only without the wait for the next 1/30 s. The wipes keep their speed, and the loading screen is still shown
// 30 times a second, its icon at its own pace (the layouts' step, native60.cpp).
#include <cstdint>
#include <string>

#include <nx/guest.h>

#include "game_call.h"
#include "hle_ldn.h"
#include "mods.h"

namespace nx {

namespace nvn {
void screen_covered(bool covered);  // nvn_queue.cpp
}

namespace {

uint64_t g_main = 0;

// Not in a session: the network counts 33 ms for each update until its clock is set (main+1b87374), and its tasks run
// once per update.
bool online() {
    const auto* net = net_singleton(g_main);
    return (net && net->connected()) || ldn_net_up();
}

// A load behind the closed wipe. The events of a running scene close the same one, to talk and wait behind it (the
// phone's, Player_SmaphoNavigation); only the daily update and the title load in their own events, until they open it.
bool loading() {
    static bool opened = false;  // since the scene began
    const auto* mgr = scene_mgr(g_main);
    const auto* fader = scene_fader(g_main);
    if (!mgr || !fader || !fader->seq) return false;
    const bool closed = fader->seq->state == acnh::FaderSeq::kClosed;
    if (mgr->state != acnh::SceneMgr::kRunning) {
        opened = false;
        return closed;
    }
    opened |= !closed;
    if (opened) return false;
    const std::string stage = stage_name(g_main);
    return stage == "GrowUp" || stage == "Title";
}

void frame(CPU&) { nvn::screen_covered(loading() && !online()); }

}  // namespace

void fast_load_install(uint64_t main) {  // game.cpp, on 3.0.3
    g_main = main;
    add_frame_callback(frame);
}

}  // namespace nx
