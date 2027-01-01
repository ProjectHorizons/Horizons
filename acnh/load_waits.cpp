// Two waits of a load that go on with nothing left to wait for:
// - the title's (System_Title's WaitFrame, 120 frames) after it asks for the furniture outdoors to be made anew: over
//   once that is done and every object is made. The game's 120 frames stay the longest it takes.
// - the scene manager's for the sound of the scene it leaves to fade out, some 1.2 s: over once the wipe covers the
//   picture, as the game itself does for its fast wipe (FaderFastIn, main+3b3edd4).
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <span>

#include <nx/guest.h>
#include <nx/runtime.h>

#include "game_call.h"
#include "mods/mods.h"

namespace nx {

namespace {

constexpr uint64_t kWaitFrame = 0xbffca0;          // EventFlowActionWaitFrame::update(this)
constexpr uint64_t kOutdoorFurniture = 0x13a48d0;  // FtrActorMgrModeOutdoor::JobPre(this)
uint64_t g_main = 0;
std::atomic<int32_t> g_scans_left{0};  // written by a job's thread

template <class T>
T* instance() {
    return *as<T*>(g_main + T::kInstance);
}

bool covered() {
    const auto* fader = instance<acnh::UiSceneFader>();
    return fader && fader->seq && fader->seq->state == acnh::FaderSeq::kClosed;
}

bool objects_made() {
    const auto* mgr = instance<acnh::ActorManager>();
    if (!mgr || !mgr->table) return false;
    return std::ranges::all_of(std::span(mgr->table->actors, mgr->table->capacity),
                               [](const acnh::Actor* a) { return !a || (a->flags & 2) || a->state == 1; });
}

void outdoor_furniture(CPU& c, uint64_t address, Fn fn, int) {
    const auto* furniture = as<acnh::OutdoorFurniture>(c.x[0]);
    call_past_detour(c, address, fn);
    g_scans_left = furniture->scans_left;
}

void wait_frame(CPU& c, uint64_t address, Fn fn, int) {
    if (covered() && stage_name(g_main) == "Title" && !g_scans_left && objects_made())
        as<acnh::EventFlowAction>(c.x[0])->state = acnh::EventFlowAction::kDone;
    else
        call_past_detour(c, address, fn);
}

void frame(CPU&) {
    const auto* scenes = instance<acnh::SceneMgr>();
    const auto* sound = instance<acnh::SoundMgr>();
    if (!scenes || scenes->state != acnh::SceneMgr::kLeaving || !sound || !sound->fader || !covered()) return;
    auto& f = *sound->fader;
    f.value = f.next = f.target = f.rate = 0;
}

}  // namespace

void load_waits_install(uint64_t main) {  // game.cpp, on 3.0.3
    g_main = main;
    add_frame_callback(frame);
    if (!set_detour(main + kOutdoorFurniture, outdoor_furniture, 0) || !set_detour(main + kWaitFrame, wait_frame, 0))
        log("acnh: the title's wait can't be hooked: it takes the game's 120 frames");
}

}  // namespace nx
