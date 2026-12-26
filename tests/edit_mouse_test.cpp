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
    check(mouse_drives(3, 0) && mouse_drives(4, 0) && mouse_drives(5, 0), t, "floor, wall and ceiling");
    check(!mouse_drives(2, 0) && !mouse_drives(6, 0), t, "not other modes");
    check(mouse_drives(3, 0x10) && mouse_drives(3, 0x13) && mouse_drives(5, 0x15), t, "the grid states too");
}

static void grid_states_move_on_one_axis() {
    const char* t = "grid_states_move_on_one_axis";
    const float now[2] = {10, 20};
    float to[2] = {30, 50};
    grid_axis(0x10, 8, 3, now, to);
    check(to[0] == 30 && to[1] == 20, t, "a mostly sideways move moves x only");
    to[0] = 30, to[1] = 50;
    grid_axis(0x13, 2, -6, now, to);
    check(to[0] == 10 && to[1] == 50, t, "a mostly vertical move moves z only");
    to[0] = 30, to[1] = 50;
    grid_axis(0x15, 0, 0, now, to);
    check(to[0] == 10 && to[1] == 50, t, "no move: z, as the Switch 2's test falls");
    to[0] = 30, to[1] = 50;
    grid_axis(0x4, 8, 3, now, to);
    check(to[0] == 30 && to[1] == 50, t, "other states take both");
}

static void mouse_mode_handoff() {
    const char* t = "mouse_mode_handoff";
    check(mouse_mode_next(false, true, 0), t, "a move turns it on");
    check(!mouse_mode_next(true, false, 0.5f), t, "the stick takes over");
    check(mouse_mode_next(true, false, 0.1f), t, "a resting stick does not");
    check(!mouse_mode_next(false, false, 0), t, "stays off without a move");
}

static void nan_ray_misses() {
    float x = 0, z = 0;
    const Ray bad{{0, 50, 0}, {NAN, NAN, NAN}};
    check(!hit_plane_y(bad, 0, x, z), "nan_ray_misses", "a NaN ray hits nothing");
}

static void pointer_ndc_any_aspect() {
    const char* t = "pointer_ndc_any_aspect";
    float nx, ny;
    pointer_ndc(1280, 0, 16.0f / 9, nx, ny);
    check(near(nx, 1, 1e-5f) && near(ny, 1, 1e-5f), t, "16:9 corner");
    pointer_ndc(1280, 360, 2 * 16.0f / 9, nx, ny);  // twice as wide: touch x runs -640..1920
    check(near(nx, 0.5f, 1e-5f) && near(ny, 0, 1e-5f), t, "ultrawide");
    pointer_ndc(640, 360 - 450, 0.8f * 16 / 9, nx, ny);  // narrower: 720 / 0.8 = 900 rows
    check(near(nx, 0, 1e-5f) && near(ny, 1, 1e-5f), t, "narrow top");
    pointer_ndc(1280, 360, 0.8f * 16 / 9, nx, ny);
    check(near(nx, 1, 1e-5f), t, "narrow right");
}

// seen, x, y, moves, down, stick, frame
static void mouse_mode_keeps_last_counted_point() {
    const char* t = "mouse_mode_keeps_last_counted_point";
    MouseMode m;
    m.update(true, 0, 0, 0, false, 0, 9);  // the editor's first frame
    m.update(true, 100, 200, 1, false, 0, 10);
    check(m.on && m.x == 100 && m.y == 200, t, "a move takes over at its point");
    m.update(true, 900, 50, 1, false, 0, 11);  // followed but not counted (the settings screen has the mouse)
    check(m.on && m.x == 100 && m.y == 200, t, "an uncounted move leaves the cursor");
    check(m.dx == 0 && m.dy == 0, t, "an uncounted move is no motion (no grab, no wall turn)");
    check(m.update(true, 300, 300, 1, true, 0, 12) && m.x == 300, t, "a press takes its point and holds A");
}

static void mouse_mode_a_only_from_the_mouse() {
    MouseMode m;
    check(!m.update(false, 0, 0, 0, false, 0, 10) && !m.on, "mouse_mode_a_only_from_the_mouse", "no mouse, no A");
}

static void mouse_mode_resyncs_after_a_break() {
    const char* t = "mouse_mode_resyncs_after_a_break";
    MouseMode m;
    m.update(true, 0, 0, 0, false, 0, 9);
    m.update(true, 100, 200, 1, false, 0, 10);
    m.update(true, 500, 500, 7, false, 0, 500);  // moves made while the editor was closed
    check(!m.on && m.x == 100, t, "moves from outside the editor do not take over");
    m.update(true, 520, 500, 8, false, 0, 501);
    check(m.on && m.x == 520, t, "the next move does");
}

static void mouse_mode_tracks_frame_motion() {
    const char* t = "mouse_mode_tracks_frame_motion";
    MouseMode m;
    m.update(true, 100, 100, 0, false, 0, 9);
    check(m.dx == 0 && m.dy == 0, t, "the first frame has no motion");
    m.update(true, 112, 95, 1, false, 0, 10);
    check(m.dx == 12 && m.dy == -5, t, "a frame's motion");
    m.update(true, 112, 95, 1, true, 0, 11);
    check(m.dx == 0 && m.dy == 0, t, "a resting mouse");
    m.update(true, 400, 400, 2, false, 0, 300);
    check(m.dx == 0 && m.dy == 0, t, "no motion across a break");
}

static void stick_from_motion() {
    const char* t = "stick_from_motion";
    check(stick_from_mouse(10, 0) && stick_from_mouse(0, -10) && stick_from_mouse(7.1f, 7.1f), t, "10 units");
    check(!stick_from_mouse(9, 0) && !stick_from_mouse(6, 6) && !stick_from_mouse(0, 0), t, "under 10");
}

static void wall_normals() {
    const char* t = "wall_normals";
    const float want[4][3] = {{0, 0, 1}, {1, 0, 0}, {0, 0, -1}, {-1, 0, 0}};
    for (int w = 2; w <= 5; w++) {
        float n[3];
        wall_normal(w, n);
        check(n[0] == want[w - 2][0] && n[1] == 0 && n[2] == want[w - 2][2], t, "a quarter turn per wall");
    }
}

static void ray_hits_wall_plane() {
    const char* t = "ray_hits_wall_plane";
    const float n[3] = {0, 0, 1}, p[3] = {3, 40, -5};
    float hit[3];
    const Ray r{{1, 10, 10}, {0, 0.6f, -0.8f}};
    check(hit_plane(r, n, p, hit) && near(hit[0], 1, 1e-4f) && near(hit[1], 21.25f, 1e-4f) && near(hit[2], -5, 1e-4f),
          t, "hits the plane");
    const Ray along{{1, 10, 10}, {1, 0, 0}};
    check(!hit_plane(along, n, p, hit), t, "a ray along it misses");
    const Ray away{{1, 10, 10}, {0, 0, 1}};
    check(!hit_plane(away, n, p, hit), t, "a ray away from it misses");
}

static void edge_push_fires_after_ten_frames() {
    const char* t = "edge_push_fires_after_ten_frames";
    EdgePush e;
    int fired = 0, at = 0;
    for (int f = 1; f <= 12 && !fired; f++) fired = e.update(-2.5f, 4, 1), at = f;
    check(fired == 1 && at == 11, t, "pushing past the right end turns right on the 11th frame");
    for (int f = 1; f <= 12 && !(fired = e.update(2.5f, -4, 0)); f++) {}
    check(fired == -1, t, "and past the left end, left");
    EdgePush fast;  // four updates a 1/30 s
    fired = at = 0;
    for (int f = 1; f <= 48 && !fired; f++) fired = fast.update(-2.5f, 4, 1, 0.25f), at = f;
    check(fired == 1 && at == 41, t, "and after as long at 120 fps");
    EdgePush quiet;
    bool any = false;
    for (int f = 0; f < 30; f++) any |= quiet.update(-2.5f, 0, 0) != 0;  // clamped but the mouse rests
    for (int f = 0; f < 30; f++) any |= quiet.update(2.5f, 4, 0) != 0;   // moving right at the left end
    for (int f = 0; f < 30; f++) any |= quiet.update(-2.5f, 4, 20) != 0;  // mostly moving down
    check(!any, t, "no turn without pushing outward");
}

// The game's cursor clamp on one axis while an item is held (main+13ce4e0): the room's bounds pulled in by half the
// extent of the asked point joined with the item's box
static float game_clamp(float asked, float room_lo, float room_hi, float box_lo, float box_hi) {
    const float h = union_half(asked, box_lo, box_hi);
    return std::fmin(std::fmax(asked, room_lo + h), room_hi - h);
}

static void confine_holds_the_item_at_the_edge() {
    const char* t = "confine_holds_the_item_at_the_edge";
    check(game_clamp(230, 0, 200, 190, 200) < 195, t, "unconfined, the item steps back as the pointer goes out");
    float item = 195;  // a 10 wide item at the room's end (0..200)
    bool held = true;
    for (float hit = 200; hit <= 230; hit += 2) {
        const float c1 = game_clamp(hit, 0, 200, item - 5, item + 5);
        const float to = confine(hit, c1, union_half(hit, item - 5, item + 5), union_half(item, item - 5, item + 5));
        item = game_clamp(to, 0, 200, item - 5, item + 5);
        held = held && item == 195;
    }
    check(held, t, "confined, it stays at the end");
}

static void confine_holds_the_low_end() {
    const char* t = "confine_holds_the_low_end";
    const float c1 = game_clamp(-20, 0, 200, 0, 10);
    check(confine(-20, c1, union_half(-20, 0, 10), union_half(5, 0, 10)) == 5, t, "the low bound is the item's half");
}

static void confine_leaves_points_inside() {
    const char* t = "confine_leaves_points_inside";
    const float c1 = game_clamp(190, 0, 200, 145, 155);  // a jump inside the room: the clamp catches up over frames
    check(c1 < 190, t, "the clamp holds a long jump back");
    check(confine(190, c1, union_half(190, 145, 155), union_half(150, 145, 155)) == 190, t, "the hit stays");
    check(confine(70, 70, 0, 0) == 70, t, "an unclamped hit stays");
}

static void union_half_without_a_box() {
    check(union_half(7, 3.4028235e38f, -3.4028235e38f) == 0, "union_half_without_a_box", "a point alone has none");
}

int main() {
    wall_normals();
    ray_hits_wall_plane();
    edge_push_fires_after_ten_frames();
    confine_holds_the_item_at_the_edge();
    confine_holds_the_low_end();
    confine_leaves_points_inside();
    union_half_without_a_box();
    mouse_mode_tracks_frame_motion();
    stick_from_motion();
    nan_ray_misses();
    pointer_ndc_any_aspect();
    mouse_mode_keeps_last_counted_point();
    mouse_mode_a_only_from_the_mouse();
    mouse_mode_resyncs_after_a_break();
    centre_ray_is_view_axis();
    ray_hits_floor_at_target();
    parallel_and_backwards_miss();
    uncurve_inverts_curve();
    uncurve_identity_without_curve();
    mouse_drives_modes_and_states();
    grid_states_move_on_one_axis();
    mouse_mode_handoff();
    if (g_failed) std::printf("%d failed\n", g_failed);
    else std::printf("all passed\n");
    return g_failed ? 1 : 0;
}
