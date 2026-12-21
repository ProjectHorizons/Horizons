#include <cstddef>
#include <cstdint>
#include <string>

#include <nx/guest.h>
#include <nx/runtime.h>

#include "acnh_types.h"
#include "game_call.h"
#include "hle_ldn.h"
#include "mods.h"
#include "online_join.h"
#include "users.h"

namespace nx {

namespace {

constexpr uint64_t kAccountUsers = 0x4ba9180;      // AccountUsers*
constexpr uint64_t kOpenUser = 0x3f03410;          // nn::account::OpenUser(UserHandle*, const Uid&)
constexpr uint64_t kCloseUser = 0x3f033f0;         // nn::account::CloseUser(const UserHandle&)
constexpr uint64_t kChangeScene = 0x3db77f0;       // RequestChangeSceneByName(const sead::SafeString&, 0)
constexpr uint64_t kSafeStringVtable = 0x4ab2020;  // GOT entry: sead::SafeStringBase<char>'s vtable symbol (+0x10)
constexpr uint64_t kSceneBoot = 0x3fa02a8;         // "SceneBoot"
constexpr uint64_t kSceneMgr = 0x59ed670;          // SceneMgr*
constexpr uint64_t kSaveProc = 0x54a1b78;          // SaveProc*

struct Uid {
    uint64_t lo, hi;
};
struct UserHandle {
    uint8_t data[24];
};

struct OpenUser {
    Uid uid;
    UserHandle handle;
};
struct AccountUsers {
    OpenUser open[8];
    Uid booted;
};
static_assert(sizeof(OpenUser) == 0x28 && offsetof(AccountUsers, booted) == 0x140);

struct SceneMgr {
    uint8_t _unk_000[0x6d8];
    uint64_t* state;
};
static_assert(offsetof(SceneMgr, state) == 0x6d8);

// The game's save processor (main+273c6a8 builds it). A save request (main+273e2d0) takes `idle` (WaitLightEvent) and
// queues a "SaveProc" job on a worker thread, which writes the files and signals it again (main+273d4c4). It clears
// itself when taken: it is signalled only while no save is queued or being written.
struct SaveIdle {
    uint8_t _unk_00[0x20];
    uint8_t event;  // nn::os::LightEventType
};
static_assert(offsetof(SaveIdle, event) == 0x20);
struct SaveProc {
    uint8_t _unk_00[8];
    SaveIdle* idle;
};
static_assert(offsetof(SaveProc, idle) == 8);

// What the game's functions are handed, in guest memory
struct Args {
    Uid uid;
    UserHandle handle;
    sead::SafeString scene;
};

uint64_t g_main;
uint64_t g_try_wait, g_signal;  // nn::os::TryWaitLightEvent, SignalLightEvent

}  // namespace

bool scene_change_free(CPU& c, uint64_t main) {  // game_call.h
    auto* mgr = *as<SceneMgr*>(main + kSceneMgr);
    if (!mgr || !mgr->state) return false;
    const uint32_t state = uint32_t(guest_call(c, *as<uint64_t>(*mgr->state + 0x10), {uint64_t(mgr->state)}));
    return state == 0 || state == 3;
}

namespace {

void switch_user(CPU& c, AccountUsers* users, const std::string& stage) {
    UserInfo u;
    if (!user_take_switch(&u)) return;
    // The settings screen only offers it out of sessions, but one may have started since (a join from Discord)
    if (join_busy(online_host(), ldn_net_up()) || online_join_pending()) {
        log("switch_player: in an online or local session: not playing as %s", u.nickname.c_str());
        return;
    }

    static const uint64_t block = kernel_alloc(sizeof(Args));
    auto* args = as<Args>(block);

    // Opened before the others close: if it fails, the game keeps playing as it was
    args->uid = {u.lo, u.hi};
    if (const uint32_t r = uint32_t(guest_call(c, g_main + kOpenUser, {uint64_t(&args->handle), uint64_t(&args->uid)}))) {
        log("switch_player: OpenUser(%s) failed: %x", u.nickname.c_str(), r);
        return;
    }
    for (OpenUser& o : users->open)
        if (o.uid.lo || o.uid.hi) {
            guest_call(c, g_main + kCloseUser, {uint64_t(&o.handle)});
            o = {};
        }
    users->open[0] = {args->uid, args->handle};
    users->booted = args->uid;
    user_opened(u.lo, u.hi);

    args->scene = {as<void>(*as<uint64_t>(g_main + kSafeStringVtable) + 0x10), as<char>(g_main + kSceneBoot)};
    guest_call(c, g_main + kChangeScene, {uint64_t(&args->scene), 0});
    log("switch_player: playing as %s from %s: back to the boot scene", u.nickname.c_str(), stage.c_str());
}

void frame(CPU& c) {
    if (!user_switch_pending()) return;
    const std::string stage = stage_name(g_main);
    if (stage.empty() || stage == "Boot" || stage == "InvalidStage") return;  // the boot scene is running already
    auto* users = *as<AccountUsers*>(g_main + kAccountUsers);
    auto* save = *as<SaveProc*>(g_main + kSaveProc);
    // A scene change under way (a door, the airport) would drop the boot scene's: the switch waits for its end
    if (!users || !save || !save->idle || !scene_change_free(c, g_main)) return;
    // The boot scene reads the save the worker may be writing: the switch waits for a save under way, and holds off
    // the next one as a save request would, until the user has changed
    const uint64_t idle = uint64_t(&save->idle->event);
    if (!(guest_call(c, g_try_wait, {idle}) & 1)) return;
    switch_user(c, users, stage);
    guest_call(c, g_signal, {idle});
}

}  // namespace

void switch_player_install(uint64_t main) {  // game.cpp, on 3.0.3
    g_main = main;
    g_try_wait = find_symbol("_ZN2nn2os17TryWaitLightEventEPNS0_14LightEventTypeE");
    g_signal = find_symbol("_ZN2nn2os16SignalLightEventEPNS0_14LightEventTypeE");
    if (!g_try_wait || !g_signal) {
        log("switch_player: nn::os light events not found: playing as another player needs a new start");
        return;
    }
    add_frame_callback(frame);
}

}  // namespace nx
