// ACNH 3.0.3 at 60, 90 or 120 updates a second (video.frame_rate). The game steps everything by a
// fixed amount per update, made for 30: here each drawn frame runs as many updates as real time owes at the rate
// (procCalc_, below), and what the game does once per update is scaled where it is applied (nx/fps.h): the systems
// whose step lives in one place get step / k, and the ones that must keep the console's pace (villager thinking,
// sound, the network) run on one update of each 1/30 s. The offsets are 3.0.3's (acnh/hooks.txt).
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

#include <nx/fps.h>
#include <nx/guest.h>
#include <nx/runtime.h>

#include "acnh_types.h"
#include "core/config.h"
#include "mods/mods.h"
#include "nvn/api/nvn.h"
#include "platform/platform.h"
#include "update_pace.h"

namespace nx {

namespace {

// 3.0.3's
constexpr uint64_t kUiSystem = 0x59eaba8;            // UiSystem::sInstance
constexpr uint64_t kEffectLinks = 0x59ec208;         // the effects' XLinkSystem
constexpr uint64_t kParamRegistry = 0x4ab2f58;       // the pointer to the parameter sets by id
constexpr uint64_t kDefaultTuning = 0x53f1368;       // the player's default parameter set, built in place
constexpr uint64_t kDefaultTuningGuard = 0x53f4258;  // ... and its static guard
constexpr uint64_t kPlayAnimationEvents = 0x16277f0;  // (HumanBody::animation_events, user)
constexpr uint64_t kPlayNamedRequests = 0x16343f0;    // HumanXLinkRequests_Play(HumanBody::named_requests, user)
constexpr uint64_t kPlaySoundByName = 0x373ed30;      // (user, name, hold), its handles at x8
constexpr uint64_t kVillagerUpdateReturn = 0x1d59e68;  // after the villager update's call to its state machine
constexpr uint64_t kPlayerFirstState = 0x228f188;      // the update of a player's state 0, cHide
constexpr uint64_t kFramework = 0x59ec718;             // the pointer to the game's framework
constexpr uint64_t kUpdateCount = 0x4ab2118;           // the pointer to where the update count's object is held
constexpr uint64_t kVillagerSoundVtable = 0x4a530a0;   // a villager's sound object
constexpr uint64_t kLayerDraw = 0x386d4d0;             // agl::lyr's draw job for one layer
constexpr uint64_t kLayoutLayerVtable = 0x4a7e208;     // the game's layout (UI) layers' class (made at main+3b2120c)

// video.frame_rate as updates per 1/30 s, read again when a setting changes. With VSync a display shows at most one
// frame per refresh: a rate above it ran its frames' extra updates for nothing (120 on a 60 Hz display drew 60 frames
// of 2 updates, each update recording its rendering), so the rate stays at or below the refresh (3% slack, as the
// pacing's, nvn_vk.cpp).
HeldRate g_held;

// The refreshes a frame lasts, as the game set it: 2, and 1 while it runs a console item's game, one emulated frame an
// update
uint32_t present_interval() {
    const auto* framework = *as<acnh::GameFramework*>(kModuleBase + kFramework);
    return framework ? framework->present_interval : 2;
}

uint32_t wanted_k() {
    static uint64_t generation = 0;
    static uint32_t asked = 1;
    if (uint64_t g = config_generation(); g != generation) {
        generation = g;
        const int rate = config_get_int("video.frame_rate", 30);
        asked = uint32_t(std::clamp(rate / 30, 1, 4));  // 30, 60, 90 or 120
        g_held.restart();  // a setting may have made the frames cheaper
    }
    if (plat::window_minimized()) return 1;  // nothing is shown
    if (present_interval() == 1) return 1;
    uint32_t k = asked;
    if (const int hz = nvn::vsync_display_hz(); hz > 0)
        while (k > 1 && 30.0 * k > hz * 1.03) k--;
    return k;
}

// The steps of the UI and of the effects' linked delays, which the game only sets as it makes their systems: 1/k. The
// sounds' own XLink system runs in the gated sound job.
void set_steps(uint32_t k) {
    if (auto* ui = *as<acnh::UiSystem*>(kModuleBase + kUiSystem)) ui->step = 1.0f / float(k);
    if (auto* effects = *as<acnh::XLinkSystem*>(kModuleBase + kEffectLinks)) effects->step = 1.0f / float(k);
}

// The NookPhone home's hold repeat (its cursor between apps): the phone is made before the first update sets the rate,
// so the count rule there (main+2e5c8bc) only ever saw 30 fps. Kept at the rate each frame, while it still holds 6 at
// some rate (the phone is made once; a pair that no longer does is left alone).
constexpr int32_t kPhoneRepeat = 6;
uint64_t g_phone_repeat = 0;
void phone_repeat_made(CPU& c) { g_phone_repeat = c.x[8]; }  // after stur x9, [x8, #0x5c] (main+2e5c8c0)

void keep_phone_repeat(uint32_t k) {
    if (!g_phone_repeat) return;
    auto* r = as<acnh::PageRepeat>(g_phone_repeat);
    const int32_t was = r->counts[0];
    if (!r->on || r->counts[1] != was || was < kPhoneRepeat || was > 4 * kPhoneRepeat || was % kPhoneRepeat) return;
    r->counts[0] = r->counts[1] = kPhoneRepeat * int32_t(k);
}

// The player's tuning values that are amounts per update (the ramps toward a walk or run speed, the stick's smoothing,
// the speed steps of swimming and diving, read by their states, main+236bea0, 236db00, 236b77c, 236cf20, 236c6d8 and
// 236ea80, and by the walk start 23178e0): from their 30 Hz values, again when the rate changes or the set is loaded
// anew. The game reads them live.
// The frame counts in the set are scaled where they are compared (hooks.txt), as are the angle chases' rates.
struct Tuned {
    const char* name;
    float (*rule)(float);
};
float tuned_frames(float v) {  // a count: an integer in the same field
    return std::bit_cast<float>(int32_t(fps::frames(std::bit_cast<int32_t>(v))));
}
bool same_bits(float a, float b) { return std::bit_cast<uint32_t>(a) == std::bit_cast<uint32_t>(b); }
constexpr Tuned kTuned[] = {
    {"mWalkRunSpeedChaseStep", fps::step}, {"mDashSpeedChaseStep", fps::step}, {"mBrakeSpeedChaseStep", fps::step},
    {"mStickSpeedChangeValue", fps::step}, {"mStickSpeedAddCalcRate", fps::chase},
    {"mStickSpeedAddCalcMax", fps::step},  {"mStickSpeedAddCalcMin", fps::step},
    {"mSwimMoveFastSpeedChaseValue", fps::step}, {"mSwimMoveSlowSpeedChaseValue", fps::step},
    {"mSwimMoveZeroSpeedChaseValue", fps::step}, {"mSwimWaitFastSpeedChaseValue", fps::step},
    {"mSwimWaitSlowSpeedChaseValue", fps::step}, {"mSwimWaitZeroSpeedChaseValue", fps::step},
    {"mDiveMoveFastSpeedChaseValue", fps::step}, {"mDiveMoveSlowSpeedChaseValue", fps::step},
    {"mDiveMoveZeroSpeedChaseValue", fps::step}, {"mDiveWaitFastSpeedChaseValue", fps::step},
    {"mDiveWaitSlowSpeedChaseValue", fps::step}, {"mDiveWaitZeroSpeedChaseValue", fps::step},
    {"mDiveInOutSpeedChaseValue", fps::step},
    // the warp pipe's (main+23e9a40, 23ec4d0)
    {"mPipeEnterRequestCameraFrame", tuned_frames}, {"mPipeEnterScaleDownStartFrame", tuned_frames},
    {"mPipeEnterFallStartFrame", tuned_frames},     {"mPipeEnterFadeOutStartFrame", tuned_frames},
    {"mPipeExitPipeSEStartFrame", tuned_frames},    {"mPipeExitRiseStartFrame", tuned_frames},
    {"mPipeExitScaleUpStartFrame", tuned_frames},   {"mPipeExitPopCameraFrame", tuned_frames},
    {"mPipeEnterScaleDownSpeed", fps::step},        {"mPipeEnterFallSpeedY", fps::step},
    {"mPipeExitRiseSpeedY", fps::step},             {"mPipeExitScaleUpSpeed", fps::step},
};
constexpr size_t kTunedCount = std::size(kTuned);

agl::utl::ParamSet* player_tuning() {
    const auto* reg = **as<acnh::ParamRegistry**>(kModuleBase + kParamRegistry);
    if (reg && reg->entries[1].set) return reg->entries[1].set;
    const bool made = *as<uint8_t>(kModuleBase + kDefaultTuningGuard) & 1;
    return made ? as<agl::utl::ParamSet>(kModuleBase + kDefaultTuning) : nullptr;
}

void scale_player_tuning(uint32_t k) {
    static agl::utl::ParamSet* set = nullptr;
    static agl::utl::Param* at[kTunedCount] = {};
    static float base[kTunedCount], applied[kTunedCount];
    static uint32_t done = 0;  // the k the values are scaled for, 0 for none
    if (agl::utl::ParamSet* now = player_tuning(); now != set) {  // its values are listed as it is made
        // The default set outlives the switch and may be read again: its own values back. A set left is not written.
        if (set == as<agl::utl::ParamSet>(kModuleBase + kDefaultTuning))
            for (size_t i = 0; i < kTunedCount; i++)
                if (at[i]) at[i]->value = base[i];
        set = now, done = 0;
        for (size_t i = 0; i < kTunedCount; i++) {
            at[i] = nullptr;
            for (agl::utl::Param* p = set ? set->first : nullptr; p && !at[i]; p = p->next)
                if (p->name && std::strcmp(p->name, kTuned[i].name) == 0) at[i] = p, base[i] = applied[i] = p->value;
        }
    }
    for (size_t i = 0; i < kTunedCount; i++)
        if (at[i] && !same_bits(at[i]->value, applied[i])) base[i] = applied[i] = at[i]->value, done = 0;  // loaded again
    if (done == k) return;
    for (size_t i = 0; i < kTunedCount; i++)
        if (at[i]) applied[i] = at[i]->value = kTuned[i].rule(base[i]);
    done = k;
}

// NX_FPS_LOG=1: every 600 drawn frames, how many updates they ran and what one update cost (time passed, and the game
// thread's CPU time of it: the rest it waited for its jobs, the kernel or the replay)
struct Stats {
    uint64_t frames = 0, updates = 0, timed = 0, timed_ns = 0, timed_cpu_ns = 0, by_n[UpdateClock::kMostUpdates + 1] = {};
    void frame(int n) {
        static const bool on = std::getenv("NX_FPS_LOG") != nullptr;
        if (!on) return;
        frames++, updates += n, by_n[n]++;
        if (frames % 600) return;
        log("fps: %d updates/s, 600 frames ran %llu updates (0: %llu, 1: %llu, 2: %llu), %.2f ms each, "
            "%.2f on the CPU",
            fps::rate(), (unsigned long long)updates, (unsigned long long)by_n[0], (unsigned long long)by_n[1],
            (unsigned long long)by_n[2],
            timed ? double(timed_ns) / double(timed) / 1e6 : 0.0, timed ? double(timed_cpu_ns) / double(timed) / 1e6 : 0.0);
        *this = {};
    }
} g_stats;

// The island map (FieldUnitMapDrawer, main+145d560) is drawn into its texture a few units at a time: each update adds
// the units changed in it, drawn from what that update calculated for them (a unit drawn an update later adds
// nothing). The game records its rendering anew each update and the drawn frame submits the last update's only, so
// what an earlier update added never reached the texture (the map in stripes, one band of rows per update lost). An
// update that adds to the map therefore ends its frame's updates; the time still owed runs in the next frames.
std::atomic<bool> g_map_added{false};

// An update before the frame's last one is never shown: the drawn frame submits the last update's recording. Its
// layers' draw jobs (agl::lyr's, main+386d4d0, from the gsys post-calc's RenderDisplay::draw: about a quarter of an
// update on the game thread, NX_SAMPLE) are therefore left out, as on the console, which records once per drawn frame.
// The layout (UI) layers still draw: a page started in an update needs that update's layout draw (the circle wipe that
// opens a scene, started on the scene's first update, lost its black cover until the circle began to open: the new
// scene showed for about 0.25 s at 120).
// Every layer draws when the map will add to its texture in that update, which ends the frame and is shown: the units
// it picks are flagged as changed by then (map_changes, the drawer's test at main+145d5c8). The map moves to another
// layer as a scene is made (SceneMgr state 0): what is known of it holds while the scene it was seen in runs, and every
// layer draws until the map has drawn in the next one.
struct MapHost {
    uint64_t layer = 0;  // the layer whose draw job draws the map
    acnh::MapUnitList* units = nullptr;
    uint64_t scene = 0;  // g_scene when seen
};
std::mutex g_map_lock;
MapHost g_map;
std::atomic<uint64_t> g_scene{1};  // advanced on each update while a scene is made or destroyed
std::atomic<bool> g_hidden{false};  // this update is not the frame's last
std::atomic<uint32_t> g_last_k{1};  // the k of the update before this one
bool g_map_draws = false;  // the map will add in this update: it is the frame's last after all (updates), g_map_lock
thread_local uint64_t t_layer = 0;  // the layer whose draw job this thread runs, 0 outside one
thread_local bool t_layer_entered = false;

bool map_changes(const acnh::MapUnitList& list) {
    for (int32_t i = 0; i < list.count; i++) {
        const acnh::MapUnit& u = *list.units[i];
        if (!(u.flags & 0x80)) continue;
        const acnh::MapUnitResource* r = u.shape->resource;
        if (r && r->materials && !(r->materials->flags[u.shape->material] & 0x2000)) return true;
    }
    return false;
}

void scene_mgr_calc(CPU& c) {  // its first instruction
    const int32_t state = as<acnh::SceneMgr>(c.x[0])->state;
    if (state != 1 && state != 2) g_scene.fetch_add(1, std::memory_order_relaxed);
}

void map_added(CPU& c) {  // bl main+38f6c50 in the drawer's draw, x0 = its list, built; x21 = its fifth argument
    if (t_layer) {
        std::lock_guard l(g_map_lock);
        g_map = {t_layer, as<acnh::MapDrawInfo>(c.x[21])->units, g_scene.load(std::memory_order_relaxed)};
    }
    if (as<acnh::MapDrawList>(c.x[0])->count > 0) g_map_added.store(true, std::memory_order_relaxed);
}

// The map's layer when it is known (and drawn in this scene), 0 if every layer must draw
uint64_t map_layer_known() {
    return g_map.layer && g_map.scene == g_scene.load(std::memory_order_relaxed) ? g_map.layer : 0;
}

bool layer_draw(CPU& c) {  // its first instruction: x0 = the display, x1 = the layer
    if (t_layer_entered) {  // called from below
        t_layer_entered = false;
        return true;
    }
    if (g_hidden.load(std::memory_order_relaxed) && *as<uint64_t>(c.x[1]) != kModuleBase + kLayoutLayerVtable) {
        std::lock_guard l(g_map_lock);
        if (map_layer_known() && !g_map_draws && !(g_map_draws = map_changes(*g_map.units))) return false;
    }
    const uint64_t outer = t_layer;
    t_layer = c.x[1], t_layer_entered = true;
    call_past_gate(c, kModuleBase + kLayerDraw);
    t_layer = outer;
    return false;
}

// The ambient occlusion seen from above (WorldAo, main+1571c10) drawn once per 1/30 s and while a scene is made. Decided
// per drawn frame, not per update: only the last update's recording is submitted.
std::atomic<bool> g_world_ao{true};
void world_ao_frame(uint32_t n, uint32_t k) {
    static uint32_t since = 0;
    static uint64_t scene = 0;
    const uint64_t s = g_scene.load(std::memory_order_relaxed);
    since += n;
    const bool draw = since >= k || s != scene;
    if (draw) since = 0, scene = s;
    g_world_ao.store(draw, std::memory_order_relaxed);
}
bool world_ao(CPU&) { return g_world_ao.load(std::memory_order_relaxed); }

// The water's waves and the rain's rings on them take one step where they are drawn, so one per drawn frame: over all
// its updates. The textures that hold the last steps then only move on with an update that is shown.
std::atomic<uint32_t> g_frame_updates{1};  // the updates of this drawn frame, at most k
void wave_step(CPU& c) {
    c.x[8] = std::bit_cast<uint32_t>(60.0f * float(fps::k()) / float(g_frame_updates.load(std::memory_order_relaxed)));
}
void rain_rings(CPU& c) {
    c.v[0].f32[0] = fps::step(c.v[0].f32[0] * float(g_frame_updates.load(std::memory_order_relaxed)));
}
// A particle on the water turns to the current by at most so many degrees; 180 is at once
void ripple_turn(CPU& c) {
    if (c.v[9].f32[0] < 180) c.v[0].f32[0] *= float(fps::k());
}
void wave_texture(CPU& c) {
    if (g_hidden.load(std::memory_order_relaxed)) c.x[0] = as<acnh::WaterWaves>(c.x[26])->newest_texture;
}

// The pose of a look no view shows, once per 1/30 s: only one that had its pose within the last 1/30 s waits, so a new
// one is never drawn without.
bool look_pose(CPU& c) {
    static std::atomic<uint64_t> posed[2048];  // by the look's address: the address and the update of its last pose
    const uint64_t look = c.x[0], tick = fps::tick();
    auto& last = posed[(look >> 4) * 0x9E3779B97F4A7C15ull >> 53];
    if (!fps::first_tick() && !(as<acnh::ActorLook>(look)->flags & acnh::ActorLook::kSeen)) {
        const uint64_t was = last.load(std::memory_order_relaxed);
        if (was >> 24 == (look & 0xFF'FFFF'FFFF) && (tick - was & 0xFF'FFFF) < uint64_t(fps::k())) return false;
    }
    last.store(look << 24 | (tick & 0xFF'FFFF), std::memory_order_relaxed);
    return true;
}
// A head turned toward what it looks at, with each pose (main+63f400): s0 its step, x19 the look's component. A look no
// view shows has one pose per 1/30 s.
void head_turn(CPU& c) {
    const acnh::ActorLook* look = as<acnh::ActorComponent>(c.x[19])->actor->look;
    if (look && look->flags & acnh::ActorLook::kSeen) c.v[0].f32[0] = fps::step(c.v[0].f32[0]);
}

// The game's main thread, once per drawn frame, for Android's scheduler and the thermal governor.
void main_thread_frame() {
    plat::frame_thread_tick(1);
    plat::perf_hint_thread();
    // Its CPU time, not the time passed, which also counts its waits for the replay and the GPU: frames late because of
    // the GPU would look like a busy CPU and keep the big cores at their top clock, heating the phone for nothing.
    static uint64_t cpu_from = 0;
    if (const uint64_t cpu = plat::thread_cpu_ns(); cpu) {
        if (cpu_from && cpu >= cpu_from) plat::thermal_main_work(int64_t(cpu - cpu_from));
        cpu_from = cpu;
    }
}

// sead::GameFramework::procFrame_ calling procCalc_ (blr x8, x0 = the framework): the controller update and the whole
// calc tree, once per drawn frame. Here: as many times as real time owes at the rate (none: the frame is drawn
// again), each with its update number set first, so the gates below decide on the main thread before any job runs;
// the blr then calls nothing. After it procFrame_ only uses x19, so x0 and x8 may change.
void updates(CPU& c) {
    main_thread_frame();
    fps::State& s = *fps::g_state;
    static uint64_t next = 0, update_ns = 0;
    static UpdateClock clock;
    static uint32_t ran_k = 1;
    const uint64_t now = plat::monotonic_ns();
    const uint32_t asked = wanted_k();
    uint32_t k = asked;
    if (k > 1) k = g_held.frame(now, k, std::max(update_ns, uint64_t(plat::frame_replay_work_ns())));
    if (k != s.k) {
        static uint64_t said = 0;
        if (said++ < 20) log("acnh: %u game updates a second", 30 * k);
        s.k = k;
        clock.restart();
    }
    set_steps(k);
    keep_phone_repeat(k);
    scale_player_tuning(k);
    const int64_t period = 1'000'000'000 / fps::rate();
    if (k == 1 && nvn::presents_every_refresh()) {  // nothing holds the frame to its refreshes: here
        static uint64_t due = 0;
        due = std::max(due + (present_interval() == 1 ? period / 2 : period), now);
        plat::sleep_ns(int64_t(due - now));
    }
    g_frame_updates.store(1, std::memory_order_relaxed);
    if (asked == 1) {  // the console's: one update per frame, paced by the game's own present interval
        g_world_ao.store(true, std::memory_order_relaxed);
        s.tick = next++;
        g_last_k.store(std::exchange(ran_k, k), std::memory_order_relaxed);
        return;
    }
    const int n = k == 1 ? 1 : clock.frame(now, period);  // at 1 too, timed: update_ns says when to go up again
    const uint64_t fw = c.x[0], calc = c.x[8];
    if (n > 0) world_ao_frame(uint32_t(n), k);
    g_frame_updates.store(uint32_t(std::clamp(n, 1, int(k))), std::memory_order_relaxed);
    int ran = 0;
    while (ran < n) {
        s.tick = next++;
        g_last_k.store(std::exchange(ran_k, k), std::memory_order_relaxed);
        c.x[0] = fw;
        g_map_added.store(false, std::memory_order_relaxed);
        {
            std::lock_guard l(g_map_lock);
            g_map_draws = false;
        }
        g_hidden.store(ran + 1 < n, std::memory_order_relaxed);
        // The game starts an update only once the last frame's submit was replayed (it waits for that frame's
        // present, NX_TRACE_TIMELINE): the update writes the vertex and uniform data that submit reads. An extra
        // update does the same, or its data reaches the frame still being replayed (UI quads across the screen).
        if (ran > 0) nvn::wait_submits_so_far(nvn::kWaitSync);
        const uint64_t t0 = plat::monotonic_ns(), cpu0 = plat::thread_cpu_ns();
        guest_call(c, calc);
        update_ns = plat::monotonic_ns() - t0;
        g_stats.timed++, g_stats.timed_ns += update_ns, g_stats.timed_cpu_ns += plat::thread_cpu_ns() - cpu0;
        ran++;
        if (g_map_added.load(std::memory_order_relaxed) && ran < n) {  // the island map grew: the frame ends here
            clock.not_run(n - ran, period);
            break;
        }
    }
    g_hidden.store(false, std::memory_order_relaxed);
    c.x[0] = fw;
    static const uint64_t done = hle_address_or("acnh_updates_done", [](CPU&) {});
    c.x[8] = done;  // the frame's updates ran above
    g_stats.frame(ran);
}

// ---- one amount per update / k ------------------------------------------------------------------------------------

void step_s0(CPU& c) { c.v[0].f32[0] = fps::step(c.v[0].f32[0]); }

// ---- the message window: counts kept at 30 Hz -----------------------------------------------------------------------

// Its show sequence (main+1afb1c8) counts down at +0x2408 unless below -9999 (cmp w8, w9): below it on the updates
// in between, so the count goes down once per 1/30 s
void window_countdown(CPU& c) {
    if (!fps::first_tick()) c.x[8] = uint32_t(int32_t(c.x[9]) - 1);
}
// ... and then runs its current step (index in x8, the table's entry 0 does nothing): only once per 1/30 s
void window_step(CPU& c) {
    if (!fps::first_tick()) c.x[8] = 0;
}
// Typing (main+1afdd20): the pause a tag asked for counts down by 2 per update at [x8]; kept on the updates between
void typing_pause(CPU& c) {
    if (!fps::first_tick()) c.x[9] = uint32_t(*as<int32_t>(c.x[8]));
}

// ---- the fishing lure's target (main+23b46a4, while it waits for a bite; and down a waterfall) ----------------------

// It drifts by 0.2 of the water flow and is stored in fixed point, which truncates on every store: both only on the
// first update of each 1/30 s, so the target moves and rounds as at 30 (smaller steps would lose their fractions)
void lure_drift(CPU& c) {
    if (!fps::first_tick()) c.x[8] = 0;  // w8: the bits of 0.2
}
acnh::LureTarget& lure_target(CPU& c) { return as<acnh::PlayerActor>(c.x[19])->lure_target; }
void lure_keep_x(CPU& c) {
    if (!fps::first_tick()) c.x[8] = uint32_t(lure_target(c).x);
}
void lure_keep_y(CPU& c) {
    if (!fps::first_tick()) c.x[8] = uint32_t(uint16_t(lure_target(c).y));
}
void lure_keep_z(CPU& c) {
    if (!fps::first_tick()) c.x[8] = uint32_t(lure_target(c).z);
}

// ---- the river (main+1469c10) ---------------------------------------------------------------------------------------

// Ripples spawn when the global update count (shared with the environment clock) is a multiple of 10: the
// compiler's divisibility test (w9 <= w11 when it is) made against frames(10) instead
void river_ripples(CPU& c) {
    const uint32_t count = uint32_t(c.x[10]);
    c.x[9] = count % fps::frames(10) == 0 ? 0 : 0xffffffffu;
}

// ---- items the field throws or drops (FieldItemMotion) -------------------------------------------------------------

// Their steps are rules (velocity and gravity / k). With gravity taken off between position steps, k small steps end
// g(k-1)/2k away from where one 30 Hz step puts the item: the height takes that part back each update, so the item
// passes every 30 Hz point (sign: + where the old velocity moves it, - where the new one does). Nothing at 30, where
// adding 0 would still turn a -0 into +0.
void take_lag(float& height, uint64_t item, float sign) {
    if (fps::k() == 1) return;
    const float k = float(fps::k());
    height += sign * as<acnh::FieldItemMotion>(item)->gravity * (k - 1) / (2 * k * k);
}
// The same for the flights that keep their gravity elsewhere
void take_lag_of(float& height, float gravity, float sign) {
    if (fps::k() == 1) return;
    const float k = float(fps::k());
    height += sign * gravity * (k - 1) / (2 * k * k);
}
// Flights planned from where they start (planned_sum, update_pace.h), at the subtraction of what gravity adds up to:
// the player's jump into and out of a pipe, over a river, with the pole, into the water; a released animal's
void pipe_plan(CPU& c) { c.v[1].f32[0] = planned_sum(c.v[1].f32[0], c.v[2].f32[0], fps::k(), -1); }
void river_plan(CPU& c) { c.v[2].f32[0] = planned_sum(c.v[2].f32[0], c.v[0].f32[0], fps::k(), -1); }
void vault_plan(CPU& c) { c.v[3].f32[0] = planned_sum(c.v[3].f32[0], c.v[1].f32[0], fps::k(), -1); }
void dive_plan(CPU& c) {  // s15 = gravity, s14 = the fastest fall
    c.v[3].f32[0] = planned_fall(c.v[3].f32[0], c.v[12].f32[0], fps::k(), std::fabs(c.v[15].f32[0]), c.v[14].f32[0]);
}
void release_plan(CPU& c) { c.v[6].f32[0] = planned_sum(c.v[6].f32[0], c.v[4].f32[0], fps::k(), 1); }
void release_turned_plan(CPU& c) { c.v[16].f32[0] = planned_sum(c.v[16].f32[0], c.v[5].f32[0], fps::k(), 1); }

// Animations that end when their count equals their length (reached, update_pace.h)
void item_fade_count(CPU& c) {  // str s1, [x25, #0x1c], the length after it
    c.v[1].f32[0] = reached(c.v[1].f32[0], *as<float>(c.x[25] + 0x20), fps::k());
}
void pop_in_end(CPU& c) {  // fcmp s0, s1: the count, in updates, and the length in 1/30 s (a rule scales it)
    c.v[0].f32[0] = std::min(c.v[0].f32[0], c.v[1].f32[0] * float(fps::k()));
}
void indoor_flight(CPU& c) { take_lag_of(c.v[3].f32[0], *as<float>(c.x[10] + 0x40c), 1); }  // str s3 (main+1389080)
// subs w8, w8, #1, below 0 for what comes after the count: only once per 1/30 s, and still below 0 once it is over
void hold_count(CPU& c) {
    if (!fps::first_tick() && int32_t(c.x[8]) > 0) c.x[8] = uint32_t(c.x[8]) + 1;
}
// A fence put down (main+238cba4): its gravity is 0.2 per 1/30 s, and 5 before the end its flight is planned again
void fence_height(CPU& c) { take_lag_of(c.v[0].f32[0], 0.2f, -1); }  // str s0 (main+238ccbc)
void fence_plan(CPU& c) {  // cmp w8, #5 (main+238cc74), the count's only use after it
    if (!fps::first_tick()) c.x[8] = 0;
}
void door_flight(CPU& c) { take_lag_of(c.v[5].f32[0], c.v[17].f32[0], 1); }  // str s5 (main+29c57ac)
void catch_flight(CPU& c) { take_lag_of(c.v[0].f32[0], *as<float>(c.x[19] + 0x2d8), -1); }  // fcmp (main+1642978)
// Where the hooked code's registers point in the item
constexpr uint64_t kAtPosition = offsetof(acnh::FieldItemMotion, position);
constexpr uint64_t kAtHeight = kAtPosition + sizeof(float);
void fall_new_velocity(CPU& c) { take_lag(c.v[2].f32[0], c.x[19] - kAtHeight, -1); }    // str s2 (main+10c9d60)
void launch_new_velocity(CPU& c) { take_lag(c.v[0].f32[0], c.x[19] - kAtHeight, -1); }  // str s0 (main+10c9fd0)
void drop_new_velocity(CPU& c) { take_lag(c.v[0].f32[0], c.x[22] - kAtPosition, -1); }  // str s0 (main+10ca304)
void hop_old_velocity(CPU& c) { take_lag(c.v[0].f32[0], c.x[23], 1); }    // cneg before str s0 (main+10cb0bc)
void bounce_old_velocity(CPU& c) { take_lag(c.v[1].f32[0], c.x[8], 1); }  // stp s0, s1 (main+10cb110)
void landing_hop(CPU& c) { take_lag(c.v[1].f32[0], c.x[19], -1); }        // str s1 (main+10d09e0)

// ---- input ---------------------------------------------------------------------------------------------------------

// An input context's hold repeat (built as 10 then every 4, 30 Hz frames, main+2aeee64): set again each update, as
// the common context is built once and the rate may change since
void input_repeat(CPU& c) {
    auto* ctx = as<acnh::InputContext>(c.x[0]);
    ctx->repeat_delay = int32_t(fps::frames(10));
    ctx->repeat_interval = int32_t(fps::frames(4));
}

// ---- whole systems at the console's pace ----------------------------------------------------------------------------

bool on_first_tick(CPU& c) {
    if (fps::first_tick()) return true;
    c.x[0] = 0;
    return false;
}
bool on_last_tick(CPU& c) {
    if (fps::last_tick()) return true;
    c.x[0] = 0;
    return false;
}
// A Counter's step (main+165184c up, main+1651868 down): on the updates in between, its value as it is. The dive
// kick's cost of breath is a loop of steps in one update, not one per update.
constexpr uint64_t kDiveKickReturn = 0x236da1c;
bool counter_step(CPU& c) {
    if (fps::first_tick() || c.x[30] == kModuleBase + kDiveKickReturn) return true;
    c.x[0] = uint32_t(as<acnh::Counter>(c.x[0])->value);
    return false;
}
// In code a gate runs once per 1/30 s (villagers, insects): what the player shares with it (the step chase below) is
// scaled only outside it
thread_local bool t_30hz = false;
struct At30Hz {
    bool was = t_30hz;
    At30Hz() { t_30hz = true; }
    ~At30Hz() { t_30hz = was; }  // a guest longjmp too
};
// The marks a villager's animation went over in the updates its code did not run in. They last one step of the
// animation, which steps every update: at 120 that code, once per 1/30 s, saw one of 4. Each is noted as it is added,
// and put in its layer's list while that code runs. Only then: main+15e4038 plays the steps' sounds from the lists every
// update.
struct VillagerMarks {
    struct Added {
        uint64_t number, tick;
        uint32_t id;  // the event's: one made by the step (main+3ddcf30) is another by a later update
        acnh::AnimationMark mark;
    };
    std::vector<Added> added;
    uint64_t seen[3] = {};  // by each part of the villager's code: the last mark there was as it ran
    uint64_t ran = 0;       // the update it last ran in
};
std::mutex g_marks_lock;  // animations step in pool jobs
std::unordered_map<const acnh::AnimationMarks*, VillagerMarks> g_marks;  // the villagers' layers
uint64_t g_mark_number = 0;

void mark_added(CPU& c) {  // main+3dc4710's first instruction; what a villager's code itself starts is in the list
    if (t_30hz || fps::k() == 1) return;
    std::lock_guard l(g_marks_lock);
    const auto it = g_marks.find(as<acnh::AnimationMarks>(c.x[0]));
    if (it == g_marks.end()) return;
    const uint64_t tick = fps::tick(), k = uint64_t(fps::k());
    auto& added = it->second.added;
    std::erase_if(added, [&](const auto& e) { return e.tick + k < tick; });
    const auto* span = as<acnh::AnimationMark::Span>(c.x[2]);
    const auto* event = as<acnh::AnimationMark::Event>(c.x[1]);
    added.push_back({++g_mark_number, tick, event->id,
                     {event, span, c.x[3], span->weight, span->weight}});
}

// The marks put in one layer's list, taken out again after the code ran (a guest longjmp too)
struct PutMarks {
    acnh::AnimationMarks* marks;
    uint32_t first, count = 0;
    uint32_t ids[4] = {};
    const acnh::AnimationMark::Event* event = nullptr;  // the first one's

    PutMarks(acnh::AnimationMarks* m, int part) : marks(m), first(m->count) {
        const uint64_t tick = fps::tick(), k = uint64_t(fps::k());
        std::lock_guard l(g_marks_lock);
        if (g_marks.size() >= 512)  // villagers that are gone
            std::erase_if(g_marks, [&](const auto& e) { return e.second.ran + k < tick; });
        VillagerMarks& kept = g_marks[m];
        for (const auto& [number, at, id, mark] : kept.added) {
            if (number <= kept.seen[part] || at + k < tick || id >= 128 || m->ids[id / 32] >> id % 32 & 1 ||
                mark.event->id != id)
                continue;
            if (m->count >= m->capacity) break;
            if (!count++) event = mark.event;
            m->list[m->count++] = mark;
            m->ids[id / 32] |= 1u << id % 32, ids[id / 32] |= 1u << id % 32;
        }
        kept.seen[part] = g_mark_number, kept.ran = tick;
    }
    PutMarks(PutMarks&& o) noexcept
        : marks(o.marks), first(o.first), count(std::exchange(o.count, 0)), event(o.event) {
        std::copy(std::begin(o.ids), std::end(o.ids), ids);
    }
    ~PutMarks() {
        // Not there any more: the code started another animation, which emptied the list
        if (!count || marks->count < first + count || marks->list[first].event != event) return;
        std::copy(marks->list + first + count, marks->list + marks->count, marks->list + first);
        marks->count -= count;
        for (int i = 0; i < 4; i++) marks->ids[i] &= ~ids[i];
    }
};

// Actors that nothing may push (a finished snowman's head, a hidden villager) ask for it in every update. Asked at
// 30 Hz it has to last the 1/30 s, or their own neighbours push them away in between. Called after such a part of an
// actor's code, run or skipped.
constexpr uint8_t kLeftOut = 1, kStaysLeftOut = 0x80;  // ours, a bit the game has no use for
void keep_left_out(const acnh::Actor* actor) {
    if (!actor || !actor->collider || !actor->collider->shape) return;
    uint8_t& flags = actor->collider->shape->flags;
    if (fps::first_tick()) flags = flags & kLeftOut ? flags | kStaysLeftOut : flags & ~kStaysLeftOut;
    else if (flags & kStaysLeftOut) flags |= kLeftOut;
}

// A part of a villager's code on the first update of each 1/30 s, run here under t_30hz; skipped on the others
bool villager_at_30hz(CPU& c, const acnh::Actor* villager, int part) {
    if (t_30hz || fps::k() == 1) return true;
    if (!fps::first_tick()) {
        keep_left_out(villager);
        c.x[0] = 0;
        return false;
    }
    const uint64_t entry = hook_offset();
    std::vector<PutMarks> put;
    const acnh::AnimationPlayer* animation = villager->look ? villager->look->animation : nullptr;
    if (const acnh::AnimationLayers* layers = animation ? animation->layers : nullptr)
        for (uint32_t i = 0; i < layers->count; i++)
            if (const auto* layer = layers->entries[i].layer; layer && layer->marks) put.emplace_back(layer->marks, part);
    At30Hz in;
    call_past_gate(c, kModuleBase + entry);
    keep_left_out(villager);
    return false;
}
bool villager_calc(CPU& c) { return villager_at_30hz(c, as<acnh::Actor>(c.x[0]), 0); }
bool villager_calc2(CPU& c) { return villager_at_30hz(c, as<acnh::Actor>(c.x[0]), 1); }
// The state machine runner (main+3dbb268) as the villager's update calls it (main+1d59e64): the villager's own
// state machine, whose state frames and steps are 30 Hz ones. Every other caller runs it each update.
bool villager_state_machine(CPU& c) {
    if (c.x[30] != kModuleBase + kVillagerUpdateReturn) return true;
    const uint64_t component = c.x[0] - offsetof(acnh::VillagerStateComponent, machine);
    return villager_at_30hz(c, as<acnh::VillagerStateComponent>(component)->actor, 2);
}
bool is_players(const acnh::StateMachine& m) {
    return m.count && m.states[0].update[0] == kModuleBase + kPlayerFirstState;
}
// State frames, which a player's states compare for equality and which time a machine's sounds and effects, are counted
// anew on the first update at another rate: at the state machine component's update (main+66acfc, the runner inlined)
void recount_state_frames(CPU& c) {
    const uint32_t was = g_last_k.load(std::memory_order_relaxed), k = uint32_t(fps::k());
    if (was == k) return;
    auto& m = as<acnh::StateComponent>(c.x[0])->machine;
    m.frames = recounted(m.frames, was, k);
    if (!is_players(m)) return;
    uint32_t& frames = as<acnh::PlayerActor>(m.states[0].actor)->state_frames;
    frames = recounted(frames, was, k);
}

// The frame that starts and stops the sounds and effects of a state, in updates: an animation's state, a player's
void count_state_update(CPU& c) {  // add w9, w9, #1
    c.x[9] = state_count_next(uint32_t(c.x[9]), uint32_t(fps::k())) - 1;
}
void state_effect_frame(CPU& c) { c.x[8] = state_count_frame(uint32_t(c.x[8])); }
// Any machine's: those at 30 Hz (villagers, snowballs) time none of theirs, all start with the state.
void machine_effect_frame(CPU& c) {  // ret
    c.x[0] = uint32_t(c.x[0]) / uint32_t(fps::k());
}

// The step chase the game calls (main+3db4b60(x0 point, x1 target, s0 rate, s1 most, s2 least), an out-of-line copy
// of the template the recompiler scales where it is inlined, emit_fps.cpp step_chase_rules; 179 calls in the player's
// code): the rate chases and the bounds step, but a point nearer than the least step jumps to the target (the compare
// at main+3db4b9c, before the template), which is a distance. That point runs as it is; any other is past the least
// step, so its scaled least step never jumps.
bool step_chase_call(CPU& c) {
    if (t_30hz || fps::k() == 1) return true;
    const float* p = as<float>(c.x[0]);
    const float* t = as<float>(c.x[1]);
    const float dx = p[0] - t[0], dy = p[1] - t[1], dz = p[2] - t[2];
    const float d = std::sqrt(std::fma(dz, dz, std::fma(dx, dx, dy * dy)));  // as main+3db4b80..3db4b98
    if (d < c.v[2].f32[0]) return true;
    c.v[0].f32[0] = fps::chase(c.v[0].f32[0]);
    c.v[1].f32[0] = fps::step(c.v[1].f32[0]);
    c.v[2].f32[0] = fps::step(c.v[2].f32[0]);
    return true;
}
// The same template inlined in the chair, stump and bed stand-up (main+15d8dfc, 15da7c0), which villagers run too:
// the rate s18 at its first read, s7 at each bound's read. The division takes s7 from the most step (scaled at its
// compare) or from a new copy of the least step's bits in w8 (0.2, also the jump distance, so w8 stays).
void chase_rate_s18(CPU& c) {
    if (!t_30hz) c.v[18].f32[0] = fps::chase(c.v[18].f32[0]);
}
void chase_bound_s7(CPU& c) {
    if (!t_30hz) c.v[7].f32[0] = fps::step(c.v[7].f32[0]);
}
void chase_divisor_s7(CPU& c) {
    uint32_t bits;
    std::memcpy(&bits, &c.v[7].f32[0], 4);
    if (!t_30hz && bits == uint32_t(c.x[8])) c.v[7].f32[0] = fps::step(c.v[7].f32[0]);
}
// The sit-down's (15d82fc) and the stand-ups' lengths, animation frames made a count of updates, and its turn's rate
void seat_length_s4(CPU& c) {
    if (!t_30hz) c.v[4].f32[0] *= float(fps::k());
}
void seat_turn_s1(CPU& c) {
    if (!t_30hz) c.v[1].f32[0] = fps::chase(c.v[1].f32[0]);
}
// More that villagers run too: what is added per update of wet clothes and of a light's strength; the turn as one gets
// into bed (an angle chase as emit_fps.cpp's, inlined in main+15d9f34)
void added_s1(CPU& c) {
    if (!t_30hz) c.v[1].f32[0] = fps::step(c.v[1].f32[0]);
}
void bed_turn(CPU& c) {  // s1 its rate, w13 to w15 three of its bounds, w10 how far it is, w24 to be added for its snap
    if (t_30hz) return;
    c.v[1].f32[0] = fps::chase(c.v[1].f32[0]);
    for (int r : {13, 14, 15}) c.x[r] = uint32_t(int32_t(c.x[r]) / fps::k());
    c.x[10] = uint32_t(c.x[10]) - uint32_t(c.x[24]) + uint32_t(c.x[24]) / uint32_t(fps::k());
}
void bed_turn_bounds(CPU& c) {  // w10 its snap's window, w13 its least step if it (w12) is a positive one: w24 + 1
    if (t_30hz) return;
    c.x[10] = uint32_t(c.x[10]) / uint32_t(fps::k());
    if (int32_t(c.x[12]) > 0) c.x[13] = uint32_t(c.x[13]) / uint32_t(fps::k());
}
// How dark a body is in a doorway: s0 goes toward s9 by half of the way, at least 0.01 and at most 0.3, in s1
void doorway_step(CPU& c) {
    if (t_30hz || fps::k() == 1) return;
    const float way = c.v[9].f32[0] - c.v[0].f32[0];
    c.v[1].f32[0] = std::copysign(std::clamp(std::fabs(way) * fps::chase(0.5f), fps::step(0.01f), fps::step(0.3f)), way);
}
// The camera's scalar chase (main+3db4af0(x0 value, s0 target, s1 rate, s2 most, s3 least), called by it alone),
// past the compare that jumps when nearer than the least step
void camera_chase(CPU& c) {
    c.v[1].f32[0] = fps::chase(c.v[1].f32[0]);
    c.v[2].f32[0] = fps::step(c.v[2].f32[0]);
    c.v[3].f32[0] = fps::step(c.v[3].f32[0]);
}
// How far a body moved in the update (+0x2dc, main+60207c), which the player's skid and trips, the footsteps and the
// plants brushed read as a speed: per 1/30 s
void moved_per_30hz(CPU& c) { c.v[2].f32[0] *= float(fps::k()); }
// The pattern editor's cursor repeat (main+2ee4c5c..80: a wait after the n-th held update, both counts one less)
void editor_repeat(CPU& c) { c.x[0] = uint32_t(int32_t(fps::k()) * (int32_t(c.x[0]) + 2) - 2); }
// Its free pen by D-pad, held updates in w11: one step on the first, then one per update past 6
void editor_pen_step(CPU& c) {
    if (!fps::first_tick()) c.x[11] = 0;
}

// Out of a pitfall (main+2330320): each 2nd call counts the stick and the buttons that went down in it, in steps of a
// Counter. Once per 1/30 s, with all the buttons that went down since.
bool pitfall_struggle(CPU& c) {
    static struct {
        uint32_t pressed;
        uint64_t last;
    } kept[8];
    auto* player = as<acnh::PlayerActor>(c.x[0]);
    if (t_30hz || fps::k() == 1 || player->index >= std::size(kept)) return true;
    auto& [pressed, last] = kept[player->index];
    uint32_t& now = player->pressed;
    if (const uint64_t tick = fps::tick(); std::exchange(last, tick) + 1 < tick) pressed = 0;  // another pitfall
    if (!fps::first_tick()) {
        pressed |= now;
        c.x[0] = 0;
        return false;
    }
    const uint64_t entry = hook_offset();
    const uint32_t own = now;
    now |= std::exchange(pressed, 0);
    At30Hz in;
    call_past_gate(c, kModuleBase + entry);
    now = own;
    return false;
}

// Whether a player asks for an action in this update (main+246a4b8(x0 the player's index, w1 the action)): a villager's
// AI asks it, to be spoken to about a shop's item or a fitting room. At 30 Hz that missed what was asked for in the
// updates in between, so it is told of those too. Each player's, the latest first:
constexpr uint64_t kPlayerAsksFor = 0x246a4b8;
struct EarlierActions {
    const acnh::PlayerActor* player;
    uint64_t tick;
    uint64_t asked[3];  // k - 1 at 120
} g_earlier_actions[8];

// As the player's update starts: its actions are still those of the update before
void keep_actions(const acnh::PlayerActor* player) {
    auto& [of, tick, asked] = g_earlier_actions[player->index];
    const uint64_t now = fps::tick();
    if (std::exchange(of, player) != player || tick + 1 < now) std::fill(std::begin(asked), std::end(asked), 0);
    tick = now;
    std::copy_backward(std::begin(asked), std::end(asked) - 1, std::end(asked));
    asked[0] = player->input_locked ? 0 : player->pressed_actions;
}
void player_asks_for(CPU& c, uint64_t address, Fn original, int) {
    const uint32_t index = *as<uint8_t>(c.x[0]), action = uint32_t(c.x[1]);
    call_past_detour(c, address, original);
    if (!t_30hz || c.x[0] & 1 || index >= std::size(g_earlier_actions) || action >= 64) return;
    const EarlierActions& e = g_earlier_actions[index];
    if (!e.player || e.tick + 1 < fps::tick() || e.player->input_locked) return;
    for (int i = 0; i < fps::k() - 1; i++) c.x[0] |= e.asked[i] >> action & 1;
}

// What a player's blow tells the insects near it (a tree shaken, a rock hit): a flag that player's next update clears
// (main+2216fa4). The insects move once per 1/30 s, so it stays that long. x8 = the player, above 7: none is cleared.
void keep_shocks(CPU& c) {
    static auto* const shocks = as<acnh::PlayerShocks>(kModuleBase + acnh::PlayerShocks::kOffset);
    static uint8_t seen[8][5] = {};
    const uint32_t player = uint32_t(c.x[8]);
    if (fps::k() == 1 || player > 7) return;
    keep_actions(as<acnh::PlayerActor>(c.x[19]));
    for (int i = 0; i < 5; i++) {
        uint8_t& flag = shocks[player].shocks[i].set;
        uint8_t& times = seen[player][i];
        if (!flag) times = 0;
        else if (++times >= fps::k()) flag = times = 0;
    }
    c.x[8] = 8;
}

// The decorating cursor keeps the ground's height of its last 30 updates and shows the one mCursorGroundHeightDelayFrame
// ago: one per 1/30 s. With its count (w9) and most (w8) 0 the push at main+13c7ab4 (and 13c8608, 13c89a8) adds none.
void keep_ground_heights(CPU& c) {
    if (!fps::first_tick() && int32_t(c.x[9]) > 0) c.x[8] = c.x[9] = 0;
}

// K.K.'s concert camera: phases stepped by two adds each, as they are stored
uint32_t phase_step(CPU& c, int phase, uint64_t to) {
    const uint32_t was = as<acnh::LiveCameraSway>(c.x[19])->phases[phase];
    return was + uint32_t(int32_t(uint32_t(to) - was) / fps::k());
}
void live_camera_0(CPU& c) { c.x[8] = phase_step(c, 0, c.x[8]); }
void live_camera_1(CPU& c) { c.x[9] = phase_step(c, 1, c.x[9]); }
void live_camera_2(CPU& c) { c.x[9] = phase_step(c, 2, c.x[9]); }

// What the game draws once into a texture, its request cleared as it records it: not in an update that is not shown,
// whose recording is thrown away. The request then waits for the next one.
bool shown_update(CPU&) { return !g_hidden.load(std::memory_order_relaxed); }

// A number that rolls to its new value takes whole steps, a coin's sound with each: at the console's pace. The page acts
// on every update that finds it finished, so only the one that finished it may say so.
bool rolling_number(CPU& c) {
    if (fps::first_tick()) return true;
    as<acnh::RollingNumber>(c.x[0])->finished = 0;
    return false;
}
// The sound of a slider without steps (the room's brightness), asked for on each update that moves it: once per 1/30 s
bool slider_sound(CPU& c) {
    constexpr uint32_t kMoved = 1;
    static std::atomic<uint64_t> last{0};
    if (fps::k() == 1 || uint32_t(c.x[1]) != kMoved || !as<acnh::SliderBar>(c.x[0])->continuous) return true;
    const uint64_t now = fps::tick();
    if (now - last.load(std::memory_order_relaxed) < uint64_t(fps::k())) return false;
    last.store(now, std::memory_order_relaxed);
    return true;
}

}  // namespace

NX_HOOK(0x37b8ca0, updates);
NX_HOOK(0x145d650, map_added);
NX_HOOK(0x14c9550, wave_step);
NX_HOOK(0x14b9080, rain_rings);
NX_HOOK(0x14c6978, wave_texture);
NX_HOOK(0x14b9b18, ripple_turn);
NX_HOOK(0x3b3e8b0, scene_mgr_calc);
NX_GATE(kLayerDraw, layer_draw);

// Systems with one step: model group animation (fmul s8, s1, s0), particles (nn::vfx::System::Calculate's frame
// rate) and the cloud shadows (the step the function copies to s8 for their scroll, turn and sway). Character
// animation, cloth, the player's move, turn and gravity are rules (hooks.txt). The UI's is a field (set_steps).
NX_HOOK(0x38b2b44, step_s0);
NX_HOOK(0x3a09414, step_s0);
NX_HOOK(0x39b6e70, step_s0);

NX_GATE(0x3025a44, rolling_number);
NX_GATE(0x3026c70, slider_sound);
NX_HOOK(0x2aeef0c, input_repeat);
NX_HOOK(0x2e5c8c4, phone_repeat_made);

// The message window
NX_HOOK(0x1afb2d4, window_countdown);
NX_HOOK(0x1afb2f8, window_step);
NX_HOOK(0x1afe04c, step_s0);  // letters per update (normal +0x219c, B held +0x21a0 or the text's own +0x21a4)
NX_HOOK(0x1afdfc0, typing_pause);

// Villagers think at 30 Hz: their AI (NpcActor vt+0x68), awareness cooldowns (vt+0x70: +0xf5b4/+0xf5b8) and state
// machine. They walk by animation, which runs every update. vt+0x70 runs in pool jobs: the update number is set before.
NX_GATE("%NpcActor.13", villager_calc);
NX_GATE("%NpcActor.14", villager_calc2);
NX_GATE(0x3dbb268, villager_state_machine);
NX_HOOK(0x3dc4710, mark_added);
NX_GATE(0x3db4b60, step_chase_call);
NX_HOOK(0x15d9268, chase_rate_s18);
NX_HOOK(0x15d928c, chase_bound_s7);
NX_HOOK(0x15d9298, chase_bound_s7);
NX_HOOK(0x15d92a4, chase_divisor_s7);
NX_HOOK(0x15dac30, chase_rate_s18);
NX_HOOK(0x15dac54, chase_bound_s7);
NX_HOOK(0x15dac60, chase_bound_s7);
NX_HOOK(0x15dac6c, chase_divisor_s7);
NX_HOOK(0x15d85b0, seat_length_s4);
NX_HOOK(0x15d90c0, seat_length_s4);
NX_HOOK(0x15d97ac, seat_length_s4);
NX_HOOK(0x15d9bf8, seat_length_s4);
NX_HOOK(0x15da268, seat_length_s4);
NX_HOOK(0x15daa88, seat_length_s4);
NX_HOOK(0x15d8678, seat_turn_s1);
NX_HOOK(0x15d86c0, seat_turn_s1);
NX_HOOK(0x15f63f4, added_s1);
NX_HOOK(0x15f646c, added_s1);
NX_HOOK(0x15f6cfc, added_s1);
NX_HOOK(0x15e3f50, added_s1);
NX_HOOK(0x15da1b8, bed_turn);
NX_HOOK(0x15da1d8, bed_turn_bounds);
NX_HOOK(0x63f510, head_turn);
NX_HOOK(0x2216f24, keep_shocks);
NX_HOOK(0x1638a4c, doorway_step);
NX_HOOK(0x3db4b0c, camera_chase);
NX_HOOK(0x6020f4, moved_per_30hz);
NX_HOOK(0x2ee4c68, editor_repeat);
NX_HOOK(0x2ee4c70, editor_repeat);
NX_HOOK(0x2ee4c78, editor_repeat);
NX_HOOK(0x2ee4c80, editor_repeat);
NX_HOOK(0x2faf8fc, editor_pen_step);
NX_HOOK(0x2faf95c, editor_pen_step);
NX_HOOK(0x2faf9bc, editor_pen_step);
NX_HOOK(0x2fafa1c, editor_pen_step);

// Counts of 30 Hz frames: the game's Counter (insects, villagers, the player's blends, other actors), the message
// window's 20-frame waits before a quest's jingle (main+1b01ddc, started at main+1afa2e0 and main+1afa38c) and after it
// (main+1b01e6c, started at main+1b01e58), a reaction's length, the villagers' cheers at the pinata
NX_GATE(0x165184c, counter_step);
NX_GATE(0x1651868, counter_step);
NX_GATE(0x1b01ddc, on_first_tick);
NX_GATE(0x1b01e6c, on_first_tick);
NX_GATE(0x162d084, on_first_tick);
NX_GATE(0xa6bf78, on_first_tick);
NX_GATE(0x2330320, pitfall_struggle);

// Managers that count their updates and show nothing themselves: villagers (when each appears, visits and goes), the
// play report's times, the insects', their field's and the fish's spawns, the waits between the rocks of Kapp'n's boat;
// and two actors all of whose steps are 30 Hz ones
NX_GATE(0x1fb21c0, on_first_tick);
NX_GATE(0x71442c, on_first_tick);
NX_GATE(0x12ce5c0, on_first_tick);
NX_GATE("%InsectComponentFieldManage.14", on_first_tick);
NX_GATE("%FishFieldActorMgr.13", on_first_tick);
NX_GATE(0x2131350, on_first_tick);
NX_GATE("%ActorWaterFall.14", on_first_tick);
NX_GATE("%ActorWaterFall.15", on_first_tick);
NX_GATE("%ObjectPinataActor.13", on_first_tick);

// The item layers' cache (main+11ea040), rebuilt by 57 jobs an update from the items as they are: once per 1/30 s when
// its own task asks, always when a change does (main+11ea350)
constexpr uint64_t kItemLayerTaskReturn = 0x28084e8;
bool item_layer_cache(CPU& c) { return c.x[30] != kModuleBase + kItemLayerTaskReturn || on_last_tick(c); }
NX_GATE(0x11ea040, item_layer_cache);

// Insects at 30 Hz: each state of their state machine (about 40 kinds) steps its speeds, turns, heights and timers per
// update from the Param/Insect sets, so at 120 they flew 3.7 times as far per 1/30 s. An insect's update has two
// stages: calc (vtable +0x70, the base main+17147b8; the kinds' own call it) runs the state machine and, for some, the
// move; calc2 (+0x78, the base or a kind's own) the move of the others (flying ones). Both run on the first update of
// each 1/30 s, as on the console; on the updates in between the insect is shown that share of the way from the pose
// before them to the pose after (its world matrix is made from the pose every update), and each stage starts from the
// true pose again. A pose something else changed (the net) is left alone. The museum's insects and fish and the
// snowballs are run the same way (their gates are below).
namespace {

struct Pose {
    float position[3];
    uint32_t rotation[3];
};
Pose read_pose(const acnh::ActorBody& b) {
    Pose r;
    std::memcpy(r.position, b.position, sizeof(r.position));
    std::memcpy(r.rotation, b.rotation, sizeof(r.rotation));
    return r;
}
void write_pose(acnh::ActorBody& b, const Pose& v) {
    std::memcpy(b.position, v.position, sizeof(v.position));
    std::memcpy(b.rotation, v.rotation, sizeof(v.rotation));
}
bool same(const Pose& a, const Pose& b) { return std::memcmp(&a, &b, sizeof(Pose)) == 0; }
Pose part_way(const Pose& from, const Pose& to, float share) {
    if (share >= 1.0f) return to;
    Pose r;
    for (int i = 0; i < 3; i++) {
        r.position[i] = from.position[i] + (to.position[i] - from.position[i]) * share;
        const float turn = float(int32_t(to.rotation[i] - from.rotation[i])) * share;
        r.rotation[i] = from.rotation[i] + uint32_t(int64_t(turn));
    }
    return r;
}

struct Poses {
    Pose from{}, to{}, shown{};  // before and after this 1/30 s's stages, and what was written since
    uint64_t span = ~0ull;       // the 1/30 s (tick / k) they are of
    float asked = 0;             // an insect's animation: the frame its state last saw
    uint64_t asked_span = ~0ull;
};
std::mutex g_poses_lock;  // the stages may run in pool jobs
std::unordered_map<const acnh::ActorBody*, Poses> g_poses;

void show(acnh::ActorBody& body, Poses& e, float share) {
    e.shown = part_way(e.from, e.to, share);
    write_pose(body, e.shown);
}

// A stage's first instruction: on the first update the stage is run here (the gate lets the call through), then the
// body it moves shown 1/k of the way
bool pose_stage(CPU& c, acnh::ActorBody* body) {
    const uint64_t entry = hook_offset(), k = uint64_t(fps::k());
    if (t_30hz || k == 1) return true;
    const uint64_t tick = fps::tick(), span = tick / k, update = tick % k;
    if (update != 0) {
        if (body) {
            std::lock_guard l(g_poses_lock);
            auto it = g_poses.find(body);
            if (it != g_poses.end() && it->second.span == span) {
                if (same(read_pose(*body), it->second.shown)) show(*body, it->second, float(update + 1) / float(k));
                else it->second.span = ~0ull, it->second.to = it->second.shown;  // moved by something else
            }
        }
        c.x[0] = 0;
        return false;
    }
    if (body) {
        std::lock_guard l(g_poses_lock);
        if (g_poses.size() > 256)
            std::erase_if(g_poses, [&](const auto& v) { return v.second.span + 2 < span || v.second.span > span; });
        Poses& e = g_poses[body];
        Pose now = read_pose(*body);
        if (same(now, e.shown)) write_pose(*body, e.to), now = e.to;
        if (e.span != span || !same(now, e.to)) e.from = now, e.span = span;
    }
    {
        At30Hz in;
        call_past_gate(c, kModuleBase + entry);
    }
    if (body) {
        std::lock_guard l(g_poses_lock);
        Poses& e = g_poses[body];
        e.to = read_pose(*body);
        show(*body, e, 1.0f / float(k));
    }
    return false;
}

// An insect's state waits for its animation to pass a frame (main+37504a0: between Track::last_frame and now),
// asked once per 1/30 s: last_frame is then the frame it had when it was last asked, whichever of the state and the
// animation's step comes first in an update.
void keep_asked_frame(const acnh::InsectAction& insect) {
    const uint64_t k = uint64_t(fps::k()), span = fps::tick() / k, update = fps::tick() % k;
    if (k == 1 || update > 1 || !insect.body) return;
    const acnh::ActorLook* look = insect.actor ? insect.actor->look : nullptr;
    if (!look || !look->animation || !look->animation->track_count) return;
    float& last = look->animation->tracks[0].last_frame;
    std::lock_guard l(g_poses_lock);
    auto it = g_poses.find(insect.body);
    if (it == g_poses.end()) return;
    Poses& e = it->second;
    if (update == 1) e.asked = last, e.asked_span = span;
    else if (e.asked_span + 1 == span) last = e.asked;
}

bool insect_stage(CPU& c) {
    const auto* insect = as<acnh::InsectAction>(c.x[0]);
    if (!t_30hz) keep_asked_frame(*insect);
    return pose_stage(c, insect->body);
}
bool component_stage(CPU& c) { return pose_stage(c, as<acnh::ActorComponent>(c.x[0])->actor->body); }
bool actor_stage(CPU& c) { return pose_stage(c, as<acnh::Actor>(c.x[0])->body); }

// The snowball's. Its motion is a damped velocity (*= friction about 0.8, += the push), its landing, growth and states
// counts and sums per update, so it runs whole at 30 Hz: the calc (main+217b2b0), its state machine and its ground
// check, the last two shared by many actors. The ground check belongs to the move: run on part-way poses it would
// push the ball back out of a wall once per 1/30 s. The rolling follows the shown position by itself (main+2181b20).
constexpr uint64_t kSnowBallVtable = 0x497c7a0;
bool is_snowball(const acnh::Actor* a) { return a && a->vtable == kModuleBase + kSnowBallVtable; }
bool snowball_stage(CPU& c, const acnh::Actor* ball) {
    if (pose_stage(c, ball->body)) return true;
    keep_left_out(ball);
    return false;
}
bool snowball_calc(CPU& c) { return snowball_stage(c, as<acnh::Actor>(c.x[0])); }
bool snowball_part(CPU& c) {
    const acnh::Actor* actor = as<acnh::ActorComponent>(c.x[0])->actor;
    return !is_snowball(actor) || snowball_stage(c, actor);
}
// Every actor's state machine component. One gate: a hook on a gated address never runs.
bool state_component(CPU& c) {
    if (!is_snowball(as<acnh::ActorComponent>(c.x[0])->actor)) recount_state_frames(c);
    return snowball_part(c);
}

constexpr uint64_t kLeaderPosition = 0x242d9bc, kLeaderRotation = 0x242dec4;  // of the leading player, null for none

// SnowBall push (main+21910b0, from the player's walk main+2318a58 and push main+234e27c): accelerates the ball and
// returns 2 with where the player then stands behind it, which the caller moves the player to; 1 for a ball too
// small, 0 for none. Once per 1/30 s too, the player taken there in k parts. Only the leading player calls it.
bool snowball_push(CPU& c) {
    static struct {
        Pose from, to;
        float speed;
        uint32_t ball;
        uint64_t result, span = ~0ull;
    } last;
    const uint64_t entry = hook_offset(), k = uint64_t(fps::k());
    if (t_30hz || k == 1) return true;
    const uint64_t tick = fps::tick(), span = tick / k, update = tick % k;
    auto* player = as<acnh::SnowBallPush>(c.x[1]);
    auto* ball = as<uint32_t>(c.x[2]);  // null from the push state
    const auto pose = [&] { return Pose{{player->x, player->y, player->z}, {0, player->yaw, 0}}; };
    if (update == 0) {
        last.from = pose();
        // On from where the last push put the player: the ball has since nudged the player back, as it will again
        if (last.result == 2 && last.span + 1 == span) {
            last.from = last.to;
        } else if (!ball) {  // the push state leaves its own place out (zeros): asked as the push itself asks
            const auto* at = as<float>(nvn::guest_call(c, kModuleBase + kLeaderPosition, {0}));
            const auto* turn = as<uint32_t>(nvn::guest_call(c, kModuleBase + kLeaderRotation, {0}));
            if (at && turn) last.from = {{at[0], at[1], at[2]}, {0, turn[1], 0}};
        }
        {
            At30Hz in;
            call_past_gate(c, kModuleBase + entry);
        }
        last.to = pose(), last.speed = player->speed, last.result = uint32_t(c.x[0]), last.span = span;
        last.ball = ball ? *ball : 0;
    } else if (last.span != span) {  // not asked on the first update: the next one starts it
        c.x[0] = 0;
        return false;
    }
    c.x[0] = last.result;
    if (last.result != 0 && ball) *ball = last.ball;
    if (last.result == 2) {
        const Pose now = part_way(last.from, last.to, float(update + 1) / float(k));
        player->x = now.position[0], player->y = now.position[1], player->z = now.position[2];
        player->yaw = now.rotation[1], player->speed = last.speed;
    }
    return false;
}

// The push animation's "SnowBallAngularVelocity": the degrees the player turned in this update, wanted per 1/30 s
void snowball_turn(CPU& c) { c.v[0].f32[0] *= float(fps::k()); }  // ldr x20, before it is sent (main+234e5b0)

}  // namespace

NX_GATE("%InsectActionFieldAnt.14", insect_stage);
NX_GATE("%InsectActionFieldAnt.15", insect_stage);
NX_GATE("%InsectActionFieldButterfly.15", insect_stage);
NX_GATE(0x1736cd8, insect_stage);
NX_GATE("%InsectActionFieldDragonfly.15", insect_stage);
NX_GATE(0x174b778, insect_stage);
NX_GATE("%InsectActionFieldHoneybee.15", insect_stage);
NX_GATE("%InsectActionFieldLocust.15", insect_stage);
NX_GATE("%InsectActionFieldMoth.15", insect_stage);
NX_GATE("%InsectActionFieldAttacker.15", insect_stage);
NX_GATE(0x177a6ec, insect_stage);
NX_GATE(0x17299cc, insect_stage);
NX_GATE(0x1738a08, insect_stage);
NX_GATE(0x177cf24, insect_stage);
NX_GATE(0x1781d5c, insect_stage);

// Museum insects: 15 kinds, no names (vtables main+48cdb78..48cfa30); calc and calc2, the base's and the kinds' own
NX_GATE(0x178a3b4, insect_stage);
NX_GATE(0x178d7fc, insect_stage);
NX_GATE(0x179b000, insect_stage);
NX_GATE(0x178e7b0, insect_stage);
NX_GATE(0x1792a0c, insect_stage);
NX_GATE(0x179a684, insect_stage);

// Museum fish: calc runs the state machine and the move (the kinds' own call the base's); calc2 is empty in all. The
// ghosts, a school's followers, take the place their leader's calc gave them (main+12c5580) in their actor's calc.
NX_GATE("%FishActionMuseumActorBase.14", component_stage);
NX_GATE("%FishActionMuseumAntiStream.14", component_stage);
NX_GATE("%FishActionMuseumChasePlayer.14", component_stage);
NX_GATE("%FishActionMuseumFloat.14", component_stage);
NX_GATE("%FishActionMuseumKeepSwimming.14", component_stage);
NX_GATE("%FishActionMuseumLegion.14", component_stage);
NX_GATE("%FishActionMuseumPredator.14", component_stage);
NX_GATE("%FishActionMuseumRoundsSwimming.14", component_stage);
NX_GATE("%FishActionMuseumSwimAndWait.14", component_stage);
NX_GATE("%FishMuseumGhostActor.13", actor_stage);

NX_GATE("%ObjectSnowBallActor.13", snowball_calc);
NX_GATE(0x66acfc, state_component);
NX_GATE(0x837350, snowball_part);  // ground check
NX_GATE(0x21910b0, snowball_push);
NX_HOOK(0x234e5b0, snowball_turn);

// The fishing lure's target
NX_HOOK(0x23b4d58, lure_drift);
NX_HOOK(0x23b4e10, lure_keep_x);
NX_HOOK(0x23b4e2c, lure_keep_y);
NX_HOOK(0x23b4e34, lure_keep_z);
NX_HOOK(0x23b5b80, lure_drift);  // on a waterfall
NX_HOOK(0x23b5bf0, lure_keep_x);
NX_HOOK(0x23b5c0c, lure_keep_y);
NX_HOOK(0x23b5c14, lure_keep_z);

// The river: ripples every 10 frames of 30 Hz, and foam (main+1469050) and petals or mist (main+1468de0), random spawns
// per call, once per 1/30 s
NX_HOOK(0x1469c60, river_ripples);
NX_GATE(0x1469050, on_first_tick);
NX_GATE(0x1468de0, on_first_tick);

// Items the field throws or drops: the height of each motion step (the others are rules)
NX_HOOK("%FgActorMulti.13+2a0", fall_new_velocity);
NX_HOOK("%FgActorMulti.13+510", launch_new_velocity);
NX_HOOK("%FgActorMulti.13+844", drop_new_velocity);
NX_HOOK("%FgActorMulti.14+51c", hop_old_velocity);
NX_HOOK("%FgActorMulti.14+570", bounce_old_velocity);
NX_HOOK(0x10d09e0, landing_hop);
NX_HOOK(0x1389080, indoor_flight);
NX_HOOK(0x29c57ac, door_flight);
NX_HOOK(0x10c3e20, hold_count);
NX_HOOK(0x7346dc, hold_count);
NX_HOOK(0x238ccbc, fence_height);
NX_HOOK(0x238cc74, fence_plan);
NX_HOOK(0x215485c, hold_count);  // the K.K. festival's ship
// The machine a villager is led by (main+1d9dbb0): how long it stops (+0x1bc, w8) and how long it has been stuck
// (+0x1b4, w9). An event's move (main+9f44b0) runs it every update
void led_stop(CPU& c) {
    if (!t_30hz) hold_count(c);
}
void led_stuck(CPU& c) {
    if (!t_30hz && !fps::first_tick()) c.x[9] = uint32_t(c.x[9]) - 1;
}
NX_HOOK(0x1f78fe4, led_stop);
NX_HOOK(0x1f7978c, led_stuck);
NX_HOOK(0x1f7a6c4, led_stuck);
NX_HOOK(0xaf2f88, fence_plan);  // Kapp'n's song skipped: cmp w8, #0x50, from where the count goes to 100 at once
NX_HOOK(0x13c7ab4, keep_ground_heights);
NX_HOOK(0x13c8608, keep_ground_heights);
NX_HOOK(0x13c89a8, keep_ground_heights);
NX_HOOK(0x7d68c8, live_camera_0);
NX_HOOK(0x7d6954, live_camera_1);
NX_HOOK(0x7d69cc, live_camera_2);
NX_GATE(0x3a2df70, shown_update);   // a layout's one-time capture pane
NX_GATE(0x147cab0, shown_update);   // a photo's capture
NX_GATE(0x1520e54, shown_update);   // a finished handwriting
NX_GATE(0x398f720, shown_update);   // the faces of a cube map
NX_GATE(0x330da70, on_first_tick);  // the credits
NX_GATE(0x1571c10, world_ao);
NX_GATE(0x15738a4, world_ao);
NX_GATE(0x63c0b0, look_pose);
NX_HOOK(0x1642978, catch_flight);
NX_HOOK(0x23ea7c4, pipe_plan);
NX_HOOK(0x23ef0e8, pipe_plan);
NX_HOOK(0x230edec, river_plan);
NX_HOOK(0x239cadc, vault_plan);
NX_HOOK(0x236ad90, dive_plan);
NX_HOOK(0x89a888, release_plan);
NX_HOOK(0x89b8c0, release_turned_plan);
NX_HOOK("%FgActorMulti.14+164", item_fade_count);
NX_HOOK(0x13ab640, pop_in_end);
NX_HOOK(0x29ec394, pop_in_end);
NX_HOOK(0x216fb04, pop_in_end);
NX_HOOK(0x374f568, count_state_update);
NX_HOOK(0x3740474, state_effect_frame);
NX_HOOK(0x3b57540, machine_effect_frame);

// Sound runs once per 1/30 s, after its last update: the director (from AppSys::PostUICalc), the
// four producers that add a changed source to its lists (they never check for one already there: a list walked by
// an update that was skipped would loop) and each actor's game-side sound object (the island tune, villager voices).
// The rest of the per-actor sound update (main+373bc50) runs every update: its XLink user instances are stepped by
// the XLink system every update, and an instance freed on a skipped update was then still in its list (a crash).
// A voice reads only the letters typed in its own update: those of the updates in between are added to them, or the
// voice falls behind the text and stops with it.
// Updates that keep no count of their own run on every update, as on the console:
// - the one-shot player (main+369c50c, vtable main+4a49b80: the house doors' sounds) plays when its input's flag rises,
//   which the actor raises for one update: on the last update alone the door played 1 to 2 times in 5 at 120;
// - the ones that play the requests queued since their last update (a sead::RingBuffer in the sound object). A request
//   holds the address its sound's handle is written to, and that can be on the stack of the actor's sound update, which
//   calls this one before it returns: the waterfall's (main+6acc70). Played on a later update, its handle went over
//   another function's stack (a crash at main+3ae17a8). The ring also drops what does not fit: at 120, four updates'
//   requests filled the 9 of main+371d590 on the title and loading screens.
//   main+3718cb0 also has such a ring but ramps by 0.01 per call, and no request of its has a stack address: gated.
// - the ones whose input is a request or a state that can last one update: a balloon, creatures, a snowball and the
//   breaking ones, the thought bubble's letters (main+36db464: 3 blips of 17 at 120), a room's effects, crafting.
// The human's (main+36c06b0) counts its calls, so it stays on the last update, but it ends by playing what its body
// asked for in this update alone (lying down on a bed, sitting): the updates in between run that end of it.
// Two others keep a one-update restart pulse that their actor clears right after the sound update, and stay on the
// last update (the editor cursor's counts a start delay per call): the pulse of a skipped update is kept for it.
// - FtrObject (main+36b04c0): a furniture piece played again (TriggerRestart pieces, each note of an instrument), and
//   how it was switched on or off. Its third pulse, a sound for someone sitting or lying on it, plays right away;
// - the furniture editor cursor (main+36a87f0): its focus sounds played again as the editor changes state.
constexpr uint64_t kVoiceVtable = 0x4a49df8;
constexpr uint64_t kEveryUpdate[] = {
    0x369c50c,  // the one-shot player
    0x3695350, 0x36a25e0, 0x36a3f60, 0x36bbeb0, 0x36d9cc0, 0x36f1620, 0x36f40d0, 0x36f5dc0,
    0x3705420, 0x3705bb0, 0x37064c0, 0x3709510, 0x37170b0, 0x371cae0, 0x371d590, 0x36daf30, 0x370d230,
    // the ones that read a request their actor makes for one update
    0x3693568, 0x36941a8, 0x36b6f10, 0x36b9d80, 0x36c92bc, 0x36c9a30, 0x36db464, 0x36fdf90, 0x3706bf8, 0x3708648,
    0x370dbc4, 0x36bc7f0, 0x36a5a34,  // the last two: an instrument shaken again, a fish nibbling at the float
    // the ones that pass a state on as it changes
    0x3694814, 0x36962d0, 0x36984d4, 0x3698dd0, 0x369987c, 0x369bc80, 0x36a6f84, 0x36cddc4, 0x36efcd8,
};
// Updates that classes share and that call the class's own from its vtable
constexpr std::pair<uint64_t, uint64_t> kSharedUpdates[] = {{0x369037c, 0x2c0}, {0x36f7040, 0x278}, {0x36db2f0, 0x268}};
constexpr uint64_t kFtrUpdate = 0x36b04c0, kEditCursorUpdate = 0x36a87f0, kHumanUpdate = 0x36c06b0;
std::mutex g_restart_lock;
std::unordered_map<uint64_t, std::pair<uint64_t, uint64_t>> g_restarts;  // sound object: the update, pulses (bits)
std::atomic<size_t> g_restarts_kept{0};  // g_restarts.size(): the furniture's runs look nothing up while it is 0

void keep_restarts(CPU& c, uint64_t update, bool runs) {
    auto* ftr = update == kFtrUpdate ? reinterpret_cast<acnh::FtrSoundInput*>(as<acnh::SoundObjectArgs>(c.x[1])->input)
                                     : nullptr;
    auto* cursor = update == kEditCursorUpdate ? as<acnh::FtrEditCursorSound>(c.x[0]) : nullptr;
    auto* villager = *as<uint64_t>(c.x[0]) == kModuleBase + kVillagerSoundVtable
                         ? reinterpret_cast<acnh::VillagerSoundInput*>(as<acnh::SoundObjectArgs>(c.x[1])->input)
                         : nullptr;
    if ((!ftr && !cursor && !villager) || (cursor && !cursor->focus) ||
        (runs && !g_restarts_kept.load(std::memory_order_acquire)))
        return;
    const uint32_t n = cursor ? std::min<uint32_t>(cursor->focus_count, 64) : villager ? 3 : 2;
    const auto pulse = [&](uint32_t i) -> uint8_t& {
        if (villager) return i == 0 ? villager->talk_started : i == 1 ? villager->hum_tune : villager->hum_song;
        return cursor ? cursor->focus[i].restart : i ? ftr->switch_flag : ftr->restart;
    };
    constexpr uint32_t kSongShift = 32;  // the villager's song, above its pulses
    // By their age, not by the 1/30 s they came in, which another k would count differently: a talk waits for its tune
    const uint64_t now = fps::tick();
    const auto old = [&](uint64_t at) { return now - at >= 4; };
    std::lock_guard l(g_restart_lock);
    if (!runs) {
        uint64_t bits = 0;
        for (uint32_t i = 0; i < n; i++)
            if (pulse(i)) bits |= 1ull << i;
        if (!bits) return;
        if (villager && villager->hum_song) bits |= uint64_t(uint32_t(villager->song)) << kSongShift;
        if (g_restarts.size() >= 64)  // objects gone before their last update
            std::erase_if(g_restarts, [&](const auto& e) { return old(e.second.first); });
        auto& [at, kept] = g_restarts[c.x[0]];
        if (old(at)) kept = 0;
        at = now, kept |= bits;
        g_restarts_kept.store(g_restarts.size(), std::memory_order_release);
        return;
    }
    auto it = g_restarts.find(c.x[0]);
    if (it == g_restarts.end()) return;
    if (!old(it->second.first)) {
        if (villager && it->second.second & 4 && !villager->hum_song)
            villager->song = int32_t(it->second.second >> kSongShift);
        for (uint32_t i = 0; i < n; i++)
            if (it->second.second >> i & 1) pulse(i) = 1;
    }
    g_restarts.erase(it);
    g_restarts_kept.store(g_restarts.size(), std::memory_order_release);
}
std::mutex g_voice_lock;
std::unordered_map<const acnh::VoiceInput*, std::pair<uint64_t, int32_t>> g_voice_letters;  // its 1/30 s, letters

void voice_letters(acnh::VoiceInput& in) {
    const uint64_t period = fps::tick() / uint64_t(fps::k());
    std::lock_guard l(g_voice_lock);
    if (!fps::last_tick()) {
        if (!in.letters) return;
        auto& [at, letters] = g_voice_letters[&in];
        if (at != period) at = period, letters = 0;
        letters += in.letters;
        return;
    }
    const auto it = g_voice_letters.find(&in);
    if (it == g_voice_letters.end()) return;
    if (it->second.first == period) in.letters += it->second.second;
    g_voice_letters.erase(it);
}

// The end of the human's update (main+36c4490, main+36c44a4), for the updates it is skipped on
void human_one_shots(CPU& c) {
    acnh::HumanBody* body = as<acnh::HumanSound>(c.x[0])->body;
    if (!body) return;
    const uint64_t user = as<acnh::SoundObjectArgs>(c.x[1])->user;
    c.x[0] = reinterpret_cast<uint64_t>(body->animation_events), c.x[1] = user;
    guest_call(c, kModuleBase + kPlayAnimationEvents);
    c.x[0] = reinterpret_cast<uint64_t>(body->named_requests), c.x[1] = user;
    guest_call(c, kModuleBase + kPlayNamedRequests);
}

// A villager drops its named requests of the update before at 30 Hz only, with its AI: a one-shot already played would
// play again on each update until then.
void drop_played_requests(CPU& c) {
    acnh::HumanBody* body = as<acnh::HumanSound>(c.x[0])->body;
    if (!body) return;
    const int32_t now = (**as<acnh::UpdateCount**>(kModuleBase + kUpdateCount))->updates;
    for (acnh::NamedRequest& r : body->named_requests)
        if (r.in_use && !r.held && !r.stays[0] && !r.stays[1] && r.update < now) r.in_use = 0;
}

// FtrObject's sound for what someone on the piece just did (main+36b1bb4), for the updates it is skipped on
void ftr_moment(CPU& c) {
    const auto& args = *as<acnh::SoundObjectArgs>(c.x[1]);
    const char* moment = reinterpret_cast<acnh::FtrSoundInput*>(args.input)->moment;
    if (!*moment) return;
    uint64_t handles[4];
    c.x[0] = args.user, c.x[1] = reinterpret_cast<uint64_t>(moment), c.x[2] = 0;
    c.x[8] = reinterpret_cast<uint64_t>(handles);
    guest_call(c, kModuleBase + kPlaySoundByName);
}

void sound_object_update(CPU& c) {  // blr x8: the sound object's vt+0x1a0, its result unused
    static const uint64_t skip = hle_address_or("acnh_sound_object_skipped", [](CPU&) {});
    if (*as<uint64_t>(c.x[0]) == kModuleBase + kVoiceVtable && fps::k() > 1)
        if (acnh::VoiceInput* in = as<acnh::SoundObjectArgs>(c.x[1])->input) voice_letters(*in);
    uint64_t update = c.x[8] - kModuleBase;
    for (const auto& [shared, slot] : kSharedUpdates)
        if (update == shared) {
            update = *as<uint64_t>(*as<uint64_t>(c.x[0]) + slot) - kModuleBase;
            break;
        }
    const bool every = std::find(std::begin(kEveryUpdate), std::end(kEveryUpdate), update) != std::end(kEveryUpdate);
    const bool runs = fps::last_tick() || every;
    keep_restarts(c, update, runs);  // at 1 too: what is left from before k fell
    if (fps::k() > 1 && update == kHumanUpdate) drop_played_requests(c);
    if (!runs && update == kHumanUpdate) human_one_shots(c);
    if (!runs && update == kFtrUpdate) ftr_moment(c);
    if (!runs) c.x[8] = skip;
}
NX_GATE(0x292c0b0, on_last_tick);
NX_GATE(0x28cadfc, on_last_tick);
NX_GATE(0x28cfc64, on_last_tick);
NX_GATE(0x28f58f4, on_last_tick);
NX_GATE(0x28f5ca4, on_last_tick);
NX_HOOK(0x373c148, sound_object_update);
NX_GATE(0x3ae7370, on_last_tick);  // effects and sounds held by being asked for again: the askers above, once per 1/30 s
NX_GATE(0x28bdf10, on_last_tick);  // AppSys::PostGSys's last call: ages sound-effect entries, under the sound lock

// The network at the console's pace, so packets and their frame counts match a 30 fps player. Unverified: not run
// with another player yet.
NX_GATE(0x3b036bc, on_first_tick);  // EnlTask calc
NX_GATE(0x3b0291c, on_first_tick);  // EnlTask::calcAfterScene
NX_GATE(0x1b87374, on_first_tick);  // NetFramework::preSceneCalc
NX_GATE(0x1b87a90, on_first_tick);  // NetFramework::postSceneCalc

void player_actions_install(uint64_t main) {  // game.cpp, 3.0.3 only
    if (!set_detour(main + kPlayerAsksFor, player_asks_for, 0))
        log("acnh: villagers at 30 Hz miss button presses: no function at main+%llx", (unsigned long long)kPlayerAsksFor);
}

}  // namespace nx
