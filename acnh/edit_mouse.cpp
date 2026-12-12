// Decorating mode with the mouse, as the Switch 2 Edition has it with a Joy-Con 2 on its side: floor and ceiling
// items follow the pointer, and the left button is A (pick up, put down, and drag while it is held). The Switch 2
// sends its mouse's button as an npad button and its cursor move puts the cursor under the pointer before the move's
// clamp; here the clamp's call (main+13ce4b8) gets the same target. The maths is edit_mouse.h's.
#include <cmath>
#include <cstdlib>

#include <nx/runtime.h>

#include "acnh_types.h"
#include "edit_mouse.h"

namespace nx {

bool mouse_point(int32_t& x, int32_t& y, uint64_t& moves, bool& down);  // hle_hid.cpp
void hid_hold_until(uint64_t buttons, uint64_t last_frame);             // hle_hid.cpp

using acnh::InteriorEdit;
using namespace edit_mouse;

namespace {

constexpr uint64_t kLayerRenderer = 0x59e9268;     // agl::lyr::Renderer::sInstance (main+)
constexpr uint64_t kProjectionVtable = 0x4a65608;  // sead::PerspectiveProjection's vptr (main+)
constexpr uint64_t kWorldCurveOwner = 0x5131900;   // main+1564334 reads the bend from [[main+5131900]+0x78]

MouseMode g_mode;

// Each frame of the interior editor (its state machine's update, main+13c3520; x0 the editor)
void edit_frame(CPU& c) {
    const auto* e = as<InteriorEdit>(c.x[0]);
    if (!e || e->mode < 3 || e->mode > 5) return;

    int32_t x = 0, y = 0;
    uint64_t moves = 0;
    bool down = false;
    const bool seen = mouse_point(x, y, moves, down);
    const uint64_t f = g_frame.load();
    const bool a = g_mode.update(seen, x, y, moves, down, std::hypot(e->stick[0], e->stick[1]), f);
    if (a) hid_hold_until(1 /* A */, f + 1);

    // NX_TRACE_EDIT=1: each change of the editor's mode and state, the mouse's button and who drives the cursor
    static const bool trace = std::getenv("NX_TRACE_EDIT") != nullptr;
    static int32_t last_mode = -1, last_state = -1;
    static bool last_a = false, last_on = false;
    if (trace && (e->mode != last_mode || e->state != last_state || a != last_a || g_mode.on != last_on))
        log("acnh: edit frame %llu mode %d state %#x A %d mouse %d", (unsigned long long)f, e->mode, e->state, a,
            g_mode.on);
    last_mode = e->mode, last_state = e->state, last_a = a, last_on = g_mode.on;
}

// After the editor's input fill (main+13c4970, the call to main+13f6c90 done; x25 the editor), before its states
// run: a move of the mouse is the stick pushed, as in the Switch 2's fill, so a held item is grabbed as soon as the
// mouse moves instead of after the hold time (main+13d1c14 grabs on action 4 or the hold).
void edit_input(CPU& c) {
    auto* e = as<InteriorEdit>(c.x[25]);
    if (!e || e->mode < 3 || e->mode > 5 || !g_mode.on) return;
    if (!stick_from_mouse(float(g_mode.dx), float(g_mode.dy))) return;

    constexpr uint32_t kStickAction = 1u << 4;
    e->action_bits[0] |= kStickAction;
    e->action_bits2[0] |= kStickAction;
}

// The cursor move's call to its clamp (main+13ce4b8, from main+13ce120; x19 the editor): the point under the
// pointer, on the floor (y 0) or the ceiling (y 40, the Switch 2's), replaces the stick's move.
void edit_cursor(CPU& c) {
    auto* e = as<InteriorEdit>(c.x[19]);
    if (!g_mode.on || !e || !mouse_drives(e->mode, e->state)) return;

    const auto* renderer = *as<agl::lyr::Renderer*>(kModuleBase + kLayerRenderer);
    if (!renderer || renderer->layer_capacity < 1 || !renderer->layers || !renderer->layers[0]) return;

    // The layer's camera and projection as main+15644a4 picks them
    const agl::lyr::Layer& l = *renderer->layers[0];
    const sead::LookAtCamera* cam = l.camera;
    const sead::PerspectiveProjection* proj = l.projection;
    if ((l.flags & 0x21) && (l.flags & 2) && l.view) cam = &l.view->camera, proj = l.view->projection;
    if (!cam || !proj || uint64_t(proj->base.vtable) != kModuleBase + kProjectionVtable) return;

    float nx, ny, hx, hz;
    pointer_ndc(g_mode.x, g_mode.y, proj->aspect, nx, ny);
    const Ray r = screen_ray(*proj, *cam, nx, ny);
    if (!hit_plane_y(r, e->mode == 5 ? 40.0f : 0.0f, hx, hz)) return;

    float hy = e->mode == 5 ? 40.0f : 0.0f;
    const auto* owner = *as<acnh::WorldCurveOwner*>(kModuleBase + kWorldCurveOwner);
    uncurve(owner ? owner->curve : nullptr, hy, hz);
    e->cursor[0] = hx;
    e->cursor[2] = hz;
}

}  // namespace

NX_HOOK(0x13c3520, edit_frame);
NX_HOOK(0x13c4970, edit_input);
NX_HOOK(0x13ce4b8, edit_cursor);

}  // namespace nx
