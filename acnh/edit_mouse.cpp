// Decorating mode with the mouse, as the Switch 2 Edition has it with a Joy-Con 2 on its side: floor and ceiling
// items follow the pointer, and the left button is A (pick up, put down, and drag while it is held). The Switch 2
// sends its mouse's button as an npad button and its cursor move puts the cursor under the pointer before the move's
// clamp; here the clamp's call (main+13ce4b8) gets the same target. The maths is edit_mouse.h's.
#include <cmath>

#include <nx/runtime.h>

#include "acnh_types.h"
#include "edit_mouse.h"

namespace nx {

bool touch_held(int32_t& x, int32_t& y);                     // hle_hid.cpp
bool mouse_point(int32_t& x, int32_t& y, uint64_t& moves);  // hle_hid.cpp
void hid_hold_until(uint64_t buttons, uint64_t last_frame);  // hle_hid.cpp

using acnh::InteriorEdit;
using namespace edit_mouse;

namespace {

constexpr uint64_t kLayerRenderer = 0x59e9268;     // agl::lyr::Renderer::sInstance (main+)
constexpr uint64_t kProjectionVtable = 0x4a65608;  // sead::PerspectiveProjection's vptr (main+)
constexpr uint64_t kWorldCurveOwner = 0x5131900;   // main+1564334 reads the bend from [[main+5131900]+0x78]

bool g_on = false;  // the mouse drives the cursor
uint64_t g_moves = 0;

// Each frame of the interior editor (its state machine's update, main+13c3520; x0 the editor)
void edit_frame(CPU& c) {
    const auto* e = as<InteriorEdit>(c.x[0]);
    if (!e || e->mode < 3 || e->mode > 5) return;

    int32_t x, y;
    uint64_t moves = 0;
    const bool seen = mouse_point(x, y, moves);
    const bool held = touch_held(x, y);
    const bool moved = seen && moves != g_moves;
    g_moves = moves;
    g_on = mouse_mode_next(g_on, moved || held, std::hypot(e->stick[0], e->stick[1]));
    if (g_on && held) hid_hold_until(1 /* A */, g_frame.load() + 1);
}

// The cursor move's call to its clamp (main+13ce4b8, from main+13ce120; x19 the editor): the point under the
// pointer, on the floor (y 0) or the ceiling (y 40, the Switch 2's), replaces the stick's move.
void edit_cursor(CPU& c) {
    auto* e = as<InteriorEdit>(c.x[19]);
    if (!g_on || !e || !mouse_drives(e->mode, e->state)) return;

    const auto* renderer = *as<agl::lyr::Renderer*>(kModuleBase + kLayerRenderer);
    if (!renderer || renderer->layer_capacity < 1 || !renderer->layers || !renderer->layers[0]) return;

    // The layer's camera and projection as main+15644a4 picks them
    const agl::lyr::Layer& l = *renderer->layers[0];
    const sead::LookAtCamera* cam = l.camera;
    const sead::PerspectiveProjection* proj = l.projection;
    if ((l.flags & 0x21) && (l.flags & 2) && l.view) cam = &l.view->camera, proj = l.view->projection;
    if (!cam || !proj || uint64_t(proj->base.vtable) != kModuleBase + kProjectionVtable) return;

    int32_t px, py;
    uint64_t moves;
    if (!mouse_point(px, py, moves)) return;

    // The touch screen's 720 rows are the picture's height, at any width (nvn_ultrawide.cpp widens the aspect only)
    float hx, hz;
    const Ray r = screen_ray(*proj, *cam, (px - 640) / (360 * proj->aspect), (360 - py) / 360.0f);
    if (!hit_plane_y(r, e->mode == 5 ? 40.0f : 0.0f, hx, hz)) return;

    float hy = e->mode == 5 ? 40.0f : 0.0f;
    const auto* owner = *as<acnh::WorldCurveOwner*>(kModuleBase + kWorldCurveOwner);
    uncurve(owner ? owner->curve : nullptr, hy, hz);
    e->cursor[0] = hx;
    e->cursor[2] = hz;
}

}  // namespace

NX_HOOK(0x13c3520, edit_frame);
NX_HOOK(0x13ce4b8, edit_cursor);

}  // namespace nx
