// Decorating mode with the mouse, as the Switch 2 Edition has it with a Joy-Con 2 on its side: floor, wall and
// ceiling items follow the pointer, and the left button is A (pick up, put down, and drag while it is held). The
// Switch 2's cursor move puts the cursor under the pointer before the move's clamp, and its input fill reads the
// mouse's buttons and motion as A and the stick; here detours on the clamp (main+13ce4e0) and the fill (main+13f6c90)
// give the same target and the same actions. Detours, not instruction hooks: main needs no recompiling. The maths is
// edit_mouse.h's.
#include <cmath>
#include <cstdlib>

#include <nx/fps.h>
#include <nx/runtime.h>

#include "acnh_types.h"
#include "edit_mouse.h"
#include "mods/mods.h"

namespace nx {

bool mouse_point(int32_t& x, int32_t& y, uint64_t& moves, bool& down);  // hle_hid.cpp
void hid_hold_until(uint64_t buttons, uint64_t last_frame);             // hle_hid.cpp
bool mouse_right_down();                                                // hle_hid.cpp

using acnh::InteriorEdit;
using namespace edit_mouse;

namespace {

constexpr uint64_t kLayerRenderer = 0x59e9268;     // agl::lyr::Renderer::sInstance (main+)
constexpr uint64_t kProjectionVtable = 0x4a65608;  // sead::PerspectiveProjection's vptr (main+)
constexpr uint64_t kWorldCurveOwner = 0x5131900;   // main+1564334 reads the bend from [[main+5131900]+0x78]

// The game's functions (main+)
constexpr uint64_t kStringHash = 0x5bd550;            // MurmurHash3_x86_32(text, seed)
constexpr uint64_t kWallCameraSettled = 0x13cc2ec;    // false while the camera turns to the next wall
constexpr uint64_t kWallOrigin = 0x143ecc4;           // RoomWall_GetOrigin(out, wall, stage hash)
constexpr uint64_t kWallWorldToLocal = 0x143e900;     // RoomWall_WorldToLocal(point, wall, stage hash)
constexpr uint64_t kItemBounds = 0x13eed1c;           // FtrEditItem_GetBounds(item, box, surface)

MouseMode g_mode;
EdgePush g_edge;

// Calls guest code at main+offset (or an address) with these arguments on a copy of the context, as pointer.cpp's
// guest() does, and keeps v0..v2 too (a Vec3 comes back in s0..s2). The copy's stack starts 0x200 below the caller's;
// the 0x100 bytes above it (scratch()) are free for an argument in memory.
uint64_t guest(CPU& c, uint64_t target, uint64_t a0, uint64_t a1 = 0, uint64_t a2 = 0, float* v = nullptr) {
    CPU saved = c;
    c.x[0] = a0, c.x[1] = a1, c.x[2] = a2;
    c.x[31] = (saved.x[31] - 0x200) & ~0xfull;
    call(c, target < kModuleBase ? kModuleBase + target : target);
    const uint64_t r = c.x[0];
    if (v)
        for (int i = 0; i < 3; i++) v[i] = c.v[i].f32[0];
    c = saved;
    return r;
}
float* scratch(const CPU& c) { return as<float>((c.x[31] - 0x100) & ~0xfull); }

// The hash of the stage the walls belong to, as the editor finds it
uint32_t stage_hash(CPU& c) {
    using acnh::SceneMgr, acnh::Stage;
    uint64_t stage = Stage::kDefault;
    const auto* scenes = *as<SceneMgr*>(kModuleBase + SceneMgr::kInstance);
    if (scenes && scenes->scene) {
        const auto* names = *as<const uint64_t**>(kModuleBase + SceneMgr::kNames);
        const uint64_t name = guest(c, (*names)[3], uint64_t(names), scenes->scene_key);
        if (name && uint32_t(guest(c, kStringHash, *as<uint64_t>(name), 0)) == SceneMgr::kStage) stage = Stage::kCurrent;
    }
    return as<Stage>(kModuleBase + stage)->hash;
}

// Each frame of the interior editor (its state machine's update, main+13c3520; x0 the editor), before it runs
void edit_frame(CPU& c) {
    const auto* e = as<InteriorEdit>(c.x[0]);
    if (!e || e->mode < 3 || e->mode > 5) {
        // the fill and the clamp of this update may already be in a mode it enters: not with the last session's state
        g_mode.on = false, g_edge = {};
        return;
    }

    int32_t x = 0, y = 0;
    uint64_t moves = 0;
    bool down = false;
    const bool seen = mouse_point(x, y, moves, down);
    const bool right = mouse_right_down();
    const uint64_t f = g_frame.load();
    // The right button is R, as the Switch 2's input fill makes it (0x710160acf0: the game's R, 0x4000): R selects
    // several items. A press of either takes the cursor; only the left one is A.
    const bool press = g_mode.update(seen, x, y, moves, down || right, std::hypot(e->stick[0], e->stick[1]), f);
    const uint64_t held = (press && down ? 1 /* A */ : 0) | (press && right ? 0x80 /* R */ : 0);
    if (held) hid_hold_until(held, f + 1);
    if (e->mode != 4 || !g_mode.on) g_edge = {};

    // NX_TRACE_EDIT=1: in floor, wall and ceiling mode, each change of the editor's mode and state, the mouse's
    // buttons and who drives the cursor
    static const bool trace = std::getenv("NX_TRACE_EDIT") != nullptr;
    static int32_t last_mode = -1, last_state = -1;
    static uint64_t last_held = 0;
    static bool last_on = false;
    if (trace && (e->mode != last_mode || e->state != last_state || held != last_held || g_mode.on != last_on))
        log("acnh: edit frame %llu mode %d state %#x buttons %#llx mouse %d", (unsigned long long)f, e->mode, e->state,
            (unsigned long long)held, g_mode.on);
    last_mode = e->mode, last_state = e->state, last_held = held, last_on = g_mode.on;
}

// After the editor's input fill (main+13f6c90, called only from main+13c496c; x0 the editor's input), before its states
// run: a move of the mouse is the stick pushed, as in the Switch 2's fill, so a held item is grabbed as soon as the
// mouse moves instead of after the hold time (main+13d1c14 grabs on action 4 or the hold).
// On a wall, pushing the mouse on past its end turns to the next wall, as the stick does: main+13d1c14 turns on
// action 0x10 (right) or 0x11 (left) while the clamp holds the cursor and the stick rests.
void edit_input(InteriorEdit* e) {
    if (e->mode < 3 || e->mode > 5 || !g_mode.on) return;

    const float per_30hz = float(fps::k()), dx = float(g_mode.dx) * per_30hz, dy = float(g_mode.dy) * per_30hz;
    uint32_t actions = stick_from_mouse(dx, dy) ? 1u << 4 : 0;
    if (e->mode == 4) {
        const int turn = g_edge.update(e->clamp_correction[0], dx, dy, fps::step(1));
        if (turn) actions |= turn > 0 ? 1u << 0x10 : 1u << 0x11;
    }
    e->action_bits[0] |= actions;
    e->action_bits2[0] |= actions;
}

// The cursor at the pointer's point, on one axis only while placing fences or laying ground
void put_cursor(InteriorEdit* e, float x, float z) {
    const float now[2] = {e->cursor[0], e->cursor[2]};
    float to[2] = {x, z};
    grid_axis(e->state, float(g_mode.dx), float(g_mode.dy), now, to);
    e->cursor[0] = to[0];
    e->cursor[2] = to[1];
}

// The cursor move's clamp (main+13ce4e0 called from main+13ce4b8 in main+13ce120; x0 the editor): the point under
// the pointer, on the floor (y 0) or the ceiling (y 40, the Switch 2's), replaces the stick's move.
bool edit_cursor(CPU& c) {
    auto* e = as<InteriorEdit>(c.x[0]);
    if (!g_mode.on || !e || !mouse_drives(e->mode, e->state)) return false;

    const auto* renderer = *as<agl::lyr::Renderer*>(kModuleBase + kLayerRenderer);
    if (!renderer || renderer->layer_capacity < 1 || !renderer->layers || !renderer->layers[0]) return false;

    // The layer's camera and projection as main+15644a4 picks them
    const agl::lyr::Layer& l = *renderer->layers[0];
    const sead::LookAtCamera* cam = l.camera;
    const sead::PerspectiveProjection* proj = l.projection;
    if ((l.flags & 0x21) && (l.flags & 2) && l.view) cam = &l.view->camera, proj = l.view->projection;
    if (!cam || !proj || uint64_t(proj->base.vtable) != kModuleBase + kProjectionVtable) return false;

    float nx, ny;
    pointer_ndc(g_mode.x, g_mode.y, proj->aspect, nx, ny);
    const Ray r = screen_ray(*proj, *cam, nx, ny);
    const auto* bend_owner = *as<acnh::WorldCurveOwner*>(kModuleBase + kWorldCurveOwner);
    const acnh::WorldCurve* bend = bend_owner ? bend_owner->curve : nullptr;
    if (e->mode != 4) {
        float hx, hz, hy = e->mode == 5 ? 40.0f : 0.0f;
        if (!hit_plane_y(r, hy, hx, hz)) return false;

        uncurve(bend, hy, hz);
        put_cursor(e, hx, hz);
        return true;
    }

    // The wall, as the Switch 2 does it: the plane of the wall the camera faces, through the wall's origin, and the
    // hit in the wall's own terms (along it, 0, down from the ceiling). While the camera turns to the next wall the
    // game keeps the cursor.
    if (e->surface < 2 || e->surface > 5 || !(guest(c, kWallCameraSettled, 0) & 1)) return false;

    const uint32_t stage = stage_hash(c);
    float* mem = scratch(c);
    guest(c, kWallOrigin, uint64_t(mem), uint32_t(e->surface), stage);
    const float origin[3] = {mem[0], mem[1], mem[2]};
    float n[3], hit[3], local[3];
    wall_normal(e->surface, n);
    if (!hit_plane(r, n, origin, hit)) return false;

    uncurve(bend, hit[1], hit[2]);
    mem[0] = hit[0], mem[1] = hit[1], mem[2] = hit[2];
    guest(c, kWallWorldToLocal, uint64_t(mem), uint32_t(e->surface), stage, local);
    if (!std::isfinite(local[0]) || !std::isfinite(local[2])) return false;

    put_cursor(e, local[0], local[2]);
    return true;
}

constexpr uint64_t kEditorUpdate = 0x13c3520, kInputFill = 0x13f6c90, kCursorClamp = 0x13ce4e0;
constexpr uint64_t kCursorMoveClampReturn = 0x13ce4bc;  // the clamp's other caller, main+13db2a0, is left alone

void editor_update(CPU& c, uint64_t address, Fn original, int) {
    edit_frame(c);
    call_past_detour(c, address, original);
}

void input_fill(CPU& c, uint64_t address, Fn original, int) {
    auto* e = as<InteriorEdit>(c.x[0] - offsetof(InteriorEdit, input));
    call_past_detour(c, address, original);
    edit_input(e);
}

// The boxes the clamp joins to the cursor's point (main+13ce640..13ce764): the held item's, or each selected one's
void clamp_boxes(CPU& c, InteriorEdit* e, float lo[3], float hi[3]) {
    for (int i = 0; i < 3; i++) lo[i] = 3.4028235e38f, hi[i] = -3.4028235e38f;
    auto add = [&](uint64_t item) {
        float* box = scratch(c);
        for (int i = 0; i < 3; i++) box[i] = 3.4028235e38f, box[3 + i] = -3.4028235e38f;
        guest(c, kItemBounds, item, uint64_t(box), uint64_t(&e->surface));
        for (int i = 0; i < 3; i++) lo[i] = std::fmin(lo[i], box[i]), hi[i] = std::fmax(hi[i], box[3 + i]);
    };
    if (e->state == 4) add(uint64_t(e->held_item));
    if (e->state != 5) return;

    const uint64_t head = uint64_t(&e->selected_prev) - e->selected_node;
    for (uint64_t item = e->selected_next - e->selected_node; item != head;
         item = *as<uint64_t>(item + e->selected_node + 8) - e->selected_node)
        add(item);
}

// The cursor move's clamp. With the point under the pointer asked, the hit is kept inside the bounds the clamp has
// for the cursor where it is, as the Switch 2 keeps its pointer (union_half): those come out of the clamp's answer
// for the hit itself, and only a hit past them is clamped again from that bound. The correction stays what the
// clamp took off the hit, which main+13d29e8 and main+13cbe28 need to turn to the next wall.
void cursor_clamp(CPU& c, uint64_t address, Fn original, int) {
    auto* e = as<InteriorEdit>(c.x[0]);
    const float now[2] = {e->cursor[0], e->cursor[2]};
    if (c.x[30] != kModuleBase + kCursorMoveClampReturn || !edit_cursor(c)) {
        call_past_detour(c, address, original);
        return;
    }

    const uint64_t editor = c.x[0];
    const float hit[2] = {e->cursor[0], e->cursor[2]};
    const int32_t frames = e->clamp_frames;
    call_past_detour(c, address, original);
    if (e->cursor[0] == hit[0] && e->cursor[2] == hit[1]) return;

    float lo[3], hi[3], to[2];
    clamp_boxes(c, e, lo, hi);
    bool again = false;
    for (int i = 0; i < 2; i++) {
        const int k = i * 2;
        to[i] = confine(hit[i], e->cursor[k], union_half(hit[i], lo[k], hi[k]), union_half(now[i], lo[k], hi[k]));
        again = again || (to[i] != hit[i] && to[i] != e->cursor[k]);
    }
    if (!again) return;

    e->cursor[0] = to[0], e->cursor[2] = to[1], e->clamp_frames = frames;
    c.x[0] = editor;
    call_past_detour(c, address, original);
    e->clamp_correction[0] = e->cursor[0] - hit[0];
    e->clamp_correction[2] = e->cursor[2] - hit[1];
}

}  // namespace

void edit_mouse_install(uint64_t main) {  // game.cpp, 3.0.3 only
    const struct { uint64_t offset; DetourFn fn; } detours[] = {
        {kEditorUpdate, editor_update}, {kInputFill, input_fill}, {kCursorClamp, cursor_clamp}};
    for (const auto& d : detours)
        if (!set_detour(main + d.offset, d.fn, 0))
            log("edit_mouse: no function at main+%llx", (unsigned long long)d.offset);
}

}  // namespace nx
