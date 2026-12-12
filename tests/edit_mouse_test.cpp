// Decorating mode's mouse (acnh/edit_mouse.h): the ray from the pointer, the floor it hits, the world's curve undone,
// and when the mouse drives the cursor. Exit 0 when all pass.
#include <cmath>
#include <cstdio>

#include "edit_mouse.h"

using namespace nx::edit_mouse;

static int g_failed = 0;

static void check(bool ok, const char* test, const char* what) {
    if (ok) return;
    std::printf("FAIL %s: %s\n", test, what);
    g_failed++;
}

static bool near(float a, float b, float eps) { return std::fabs(a - b) <= eps; }

// A sead::LookAtCamera's view matrix as doUpdateMatrix makes it: rows right, up, back; translation -R·pos.
static sead::LookAtCamera look_at(const float pos[3], const float at[3]) {
    sead::LookAtCamera c{};
    float back[3] = {pos[0] - at[0], pos[1] - at[1], pos[2] - at[2]};
    float n = std::sqrt(back[0] * back[0] + back[1] * back[1] + back[2] * back[2]);
    for (float& v : back) v /= n;
    const float up_hint[3] = {0, 1, 0};
    float right[3] = {up_hint[1] * back[2] - up_hint[2] * back[1], up_hint[2] * back[0] - up_hint[0] * back[2],
                      up_hint[0] * back[1] - up_hint[1] * back[0]};
    n = std::sqrt(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
    for (float& v : right) v /= n;
    const float up[3] = {back[1] * right[2] - back[2] * right[1], back[2] * right[0] - back[0] * right[2],
                         back[0] * right[1] - back[1] * right[0]};
    const float* rows[3] = {right, up, back};
    for (int r = 0; r < 3; r++) {
        for (int k = 0; k < 3; k++) c.matrix[r][k] = rows[r][k];
        c.matrix[r][3] = -(rows[r][0] * pos[0] + rows[r][1] * pos[1] + rows[r][2] * pos[2]);
    }
    for (int k = 0; k < 3; k++) c.pos[k] = pos[k], c.at[k] = at[k], c.up[k] = up_hint[k];
    return c;
}

static sead::PerspectiveProjection projection() {
    sead::PerspectiveProjection p{};
    p.near_z = 1, p.far_z = 1000, p.tan_half_fovy = 0.5f, p.aspect = 16.0f / 9.0f;
    return p;
}

// The curve 3.0.3 applies before it projects a point (main+1564334), on flat (y, z)
static void curve(const acnh::WorldCurve& c, float& y, float& z) {
    const float a = c.angle * 0.017453292f * ((z + c.offset) / 160.0f);
    const float r0 = 57600.0f / (c.angle * 6.2831855f), r = r0 + y;
    const float y2 = y * (1 - c.blend) + c.blend * (std::cos(a) * r - r0);
    z = c.blend * std::sin(a) * r + (1 - c.blend) * z;
    y = y2;
}

static void centre_ray_is_view_axis() {
    const float pos[3] = {0, 50, 100}, at[3] = {0, 0, 0};
    const Ray r = screen_ray(projection(), look_at(pos, at), 0, 0);
    const float n = std::sqrt(50.0f * 50.0f + 100.0f * 100.0f);
    const char* t = "centre_ray_is_view_axis";
    for (int k = 0; k < 3; k++) check(near(r.origin[k], pos[k], 1e-3f), t, "origin is the camera");
    check(near(r.dir[0], 0, 1e-4f) && near(r.dir[1], -50 / n, 1e-4f) && near(r.dir[2], -100 / n, 1e-4f), t,
          "direction is towards the target");
}

static void ray_hits_floor_at_target() {
    const float pos[3] = {0, 50, 100}, at[3] = {0, 0, 0};
    const Ray r = screen_ray(projection(), look_at(pos, at), 0, 0);
    float x = 9, z = 9;
    const char* t = "ray_hits_floor_at_target";
    check(hit_plane_y(r, 0, x, z), t, "hits");
    check(near(x, 0, 1e-3f) && near(z, 0, 1e-3f), t, "at the target");
}

static void parallel_and_backwards_miss() {
    float x = 0, z = 0;
    const Ray flat{{0, 50, 0}, {1, 0, 0}};
    check(!hit_plane_y(flat, 0, x, z), "parallel_and_backwards_miss", "parallel misses");
    const Ray up{{0, 50, 0}, {0, 0.5f, 0.8660254f}};
    check(!hit_plane_y(up, 0, x, z), "parallel_and_backwards_miss", "away misses");
}

static void uncurve_inverts_curve() {
    acnh::WorldCurve c{};
    c.angle = 8, c.offset = 0, c.blend = 1;
    const float points[4][2] = {{0, 0}, {0, 40}, {10, -30}, {0, 120}};
    for (const auto& p : points) {
        float y = p[0], z = p[1];
        curve(c, y, z);
        uncurve(&c, y, z);
        check(near(y, p[0], 1e-3f) && near(z, p[1], 1e-3f), "uncurve_inverts_curve", "round trip");
    }
}

static void uncurve_identity_without_curve() {
    float y = 3, z = -7;
    uncurve(nullptr, y, z);
    check(y == 3 && z == -7, "uncurve_identity_without_curve", "null curve");
    acnh::WorldCurve c{};
    c.angle = 8, c.blend = 0;
    uncurve(&c, y, z);
    check(y == 3 && z == -7, "uncurve_identity_without_curve", "blend 0");
}

static void mouse_drives_modes_and_states() {
    const char* t = "mouse_drives_modes_and_states";
    check(mouse_drives(3, 0) && mouse_drives(5, 0), t, "floor and ceiling");
    check(!mouse_drives(4, 0), t, "not the wall");
    check(!mouse_drives(3, 0x10) && !mouse_drives(3, 0x13) && !mouse_drives(5, 0x15), t, "not the grid states");
}

static void mouse_mode_handoff() {
    const char* t = "mouse_mode_handoff";
    check(mouse_mode_next(false, true, 0), t, "a move turns it on");
    check(!mouse_mode_next(true, false, 0.5f), t, "the stick takes over");
    check(mouse_mode_next(true, false, 0.1f), t, "a resting stick does not");
    check(!mouse_mode_next(false, false, 0), t, "stays off without a move");
}

int main() {
    centre_ray_is_view_axis();
    ray_hits_floor_at_target();
    parallel_and_backwards_miss();
    uncurve_inverts_curve();
    uncurve_identity_without_curve();
    mouse_drives_modes_and_states();
    mouse_mode_handoff();
    if (g_failed) std::printf("%d failed\n", g_failed);
    else std::printf("all passed\n");
    return g_failed ? 1 : 0;
}
