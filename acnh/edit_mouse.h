// Decorating mode's mouse: the point of the floor, wall or ceiling under the pointer, as the Switch 2 Edition finds it
// (its cursor move, 0x71015de620 in its main). Only maths: acnh/edit_mouse.cpp reads the game and calls these.
#pragma once

#include <cmath>
#include <cstdint>

#include "types/game.h"
#include "types/sead.h"

namespace nx::edit_mouse {

struct Ray {
    float origin[3];
    float dir[3];
};

// From a point of the picture, -1..1 across each axis with y up, into the world. The point on the near plane is
// PerspectiveProjection's vtable slot 13 (main+37e5a34); the camera's inverse is the Switch 2's 0x7103abf914.
inline Ray screen_ray(const sead::PerspectiveProjection& p, const sead::LookAtCamera& c, float nx, float ny) {
    const float h = 2 * p.near_z * p.tan_half_fovy;
    const float v[3] = {h * p.aspect * 0.5f * (nx + 2 * p.offset[0]), h * 0.5f * (ny + 2 * p.offset[1]), -p.near_z};
    const auto& m = c.matrix;
    Ray r;
    float len = 0;
    for (int i = 0; i < 3; i++) {
        r.origin[i] = -(m[0][3] * m[0][i] + m[1][3] * m[1][i] + m[2][3] * m[2][i]);
        r.dir[i] = m[0][i] * v[0] + m[1][i] * v[1] + m[2][i] * v[2];
        len += r.dir[i] * r.dir[i];
    }
    len = std::sqrt(len);
    for (float& d : r.dir) d /= len;
    return r;
}

// Where the ray meets the plane at height y; false when it runs along it or away from it (the Switch 2's checks)
inline bool hit_plane_y(const Ray& r, float y, float& x, float& z) {
    if (std::fabs(r.dir[1]) < 1.1920929e-07f) return false;

    const float t = (y - r.origin[1]) / r.dir[1];
    if (!(t >= 0)) return false;  // also a NaN from a degenerate camera, which must not reach the game's cursor

    x = r.origin[0] + t * r.dir[0];
    z = r.origin[2] + t * r.dir[2];
    return std::isfinite(x) && std::isfinite(z);
}

// The wall the editor is on (editor+b28: 2..5, a quarter turn of the camera each, main+13ce120 sets it from the
// camera's yaw) faces this way: the Switch 2's plane normal, the camera's quadrant times 90 degrees turning (0, 0, 1)
inline void wall_normal(int32_t wall, float n[3]) {
    constexpr float normals[4][3] = {{0, 0, 1}, {1, 0, 0}, {0, 0, -1}, {-1, 0, 0}};
    for (int i = 0; i < 3; i++) n[i] = normals[(wall - 2) & 3][i];
}

// Where the ray meets the plane through p facing n; false when it runs along it or away from it
inline bool hit_plane(const Ray& r, const float n[3], const float p[3], float hit[3]) {
    const float denom = n[0] * r.dir[0] + n[1] * r.dir[1] + n[2] * r.dir[2];
    if (std::fabs(denom) <= 1.1920929e-07f) return false;

    float d = 0;
    for (int i = 0; i < 3; i++) d += n[i] * (p[i] - r.origin[i]);
    const float t = d / denom;
    if (!(t >= 0)) return false;

    for (int i = 0; i < 3; i++) hit[i] = r.origin[i] + t * r.dir[i];
    return std::isfinite(hit[0]) && std::isfinite(hit[1]) && std::isfinite(hit[2]);
}

// The point of the flat world a point of the bent one came from: the Switch 2's inverse of main+1564334's bend.
// With a full bend it undoes it exactly; a partial one is the game's own approximation, kept as it is.
inline void uncurve(const acnh::WorldCurve* c, float& y, float& z) {
    if (!c || c->blend == 0 || c->angle == 0) return;

    const float b = c->blend, r0 = 57600.0f / (c->angle * 6.2831855f), r = r0 + y;
    const float a = 1.5707964f - std::atan2(r, z);
    float cs = std::cos(a);
    if (cs == 0) cs = 0.001f;
    const float y2 = y * (1 - b) + b * (r / cs - r0);
    z = b * ((a / (c->angle * 0.017453292f)) * 160 - c->offset) + (1 - b) * z;
    y = y2;
}

// The game's cursor clamp (main+13ce4e0) pulls the room's bounds in by half the extent of the asked point joined with
// the boxes of the held item (state 4) or the selected ones (state 5), main+13eed1c's. Built for a stick's step, it
// takes a point far past the room for a wide item: the further out, the further back it puts the cursor. The Switch 2
// keeps its pointer inside the bounds the clamp has for the cursor where it is (0x71015e55a0 sets the pointer's region
// each frame, 0x71008a910c clamps to it), so its clamp never sees such a point.
inline float union_half(float p, float lo, float hi) {
    return (std::fmax(p, hi) - std::fmin(p, lo)) / 2;
}

// Those bounds on one axis, from what the clamp made of the hit: its bound moved by the hit's half extent
// (`half_hit`) back to the one of the cursor where it is (`half_now`). The hit itself when it is inside them.
inline float confine(float hit, float clamped, float half_hit, float half_now) {
    if (clamped < hit) return std::fmin(hit, clamped + half_hit - half_now);
    if (clamped > hit) return std::fmax(hit, clamped - half_hit + half_now);
    return hit;
}

// Floor (3), wall (4) and ceiling (5) items follow the pointer
inline bool mouse_drives(int32_t mode, int32_t) {
    return mode >= 3 && mode <= 5;
}

// The states that move on the grid one step at a time, placing fences and laying ground (editor+3c0: 0x10
// cFenceWait, 0x11 cFencePut, 0x13-0x15 cLandMaking Wait, Put, CleanUp) go toward the pointer along one axis only,
// the one the mouse moved more along (the Switch 2's cursor move, 0x71015df61c): `now` the cursor's x and z, `to`
// the pointer's, kept on the other axis.
inline void grid_axis(int32_t state, float dx, float dy, const float now[2], float to[2]) {
    if (state != 0x10 && state != 0x11 && (state < 0x13 || state > 0x15)) return;

    if (std::fabs(dx) <= std::fabs(dy)) to[0] = now[0];
    else to[1] = now[1];
}

// Our input policy, not the game's: how far the stick goes before it takes the cursor back from the mouse
constexpr float kStickTakeover = 0.2f;

// Whether the mouse drives the cursor this frame: from its first move until the stick is pushed
inline bool mouse_mode_next(bool on, bool moved, float stick_len) {
    if (moved) return true;

    return on && stick_len <= kStickTakeover;
}

// A point of the touch screen (hle_hid.cpp's touch_point) as screen_ray's -1..1. Its 1280x720 are the 16:9 middle
// of the picture: a wider one runs past 1280 across, a narrower one past 720 down (720 / k rows, aspect k * 16/9).
inline void pointer_ndc(int32_t px, int32_t py, float aspect, float& nx, float& ny) {
    const float half_rows = std::fmax(360.0f, 640.0f / aspect);
    nx = (px - 640) / (half_rows * aspect);
    ny = (360 - py) / half_rows;
}

// Whether the mouse's move this frame counts as the stick pushed (the editor's action 4, which grabs a held item at
// once instead of after the hold time). The Switch 2's input fill (0x710160acf0 in its main) sets the stick's
// directions from the move's direction past 0.7 once the move is 10 units or more (1.1, never, below that); any
// direction is past 0.7 on one axis (1 / sqrt(2) > 0.7), so the length decides.
inline bool stick_from_mouse(float dx, float dy) {
    return std::sqrt(dx * dx + dy * dy) >= 10.0f;
}

// Turning to the next wall by pushing the mouse past the wall's end, as the Switch 2 counts it (its edit state
// machine, editor+f30/f34): a frame pushing outward adds 1 up to 20, another takes 0.01 off, and past 10 it turns.
// Its frames are 1/30 s; `dx`, `dy` are per 1/30 s and `part` is the update's share of it.
// The Switch 2 keeps its pointer inside the wall on screen and counts pushes at that edge; here the pointer is free,
// so the push is the clamp's correction (editor+ae8, clamped minus asked: below 0 past the right end, main+13cedd8)
// with the mouse moving that way, mostly sideways.
struct EdgePush {
    float right = 0, left = 0;

    // Returns 1 to turn right (the editor's action 0x10), -1 left (0x11), 0 to stay.
    int update(float correction, float dx, float dy, float part = 1) {
        const bool sideways = std::fabs(dy) < 8 || std::fabs(dy) < std::fabs(dx);
        const bool push_right = correction < 0 && dx > 1 && sideways;
        const bool push_left = correction > 0 && dx < -1 && sideways;
        auto count = [part](float& n, bool push) {
            if (push && n < 20) n += part;
            else if (!push && n > 0.01f) n -= 0.01f * part;
            if (n <= 10) return false;

            n = 0;
            return true;
        };
        const bool r = count(right, push_right), l = count(left, push_left);
        return r ? 1 : l ? -1 : 0;
    }
};

// The mouse in decorating mode, updated each frame of the editor. It takes the cursor where it moves or presses
// and keeps that point: a move the runtime follows without counting (the settings screen has the mouse) leaves it.
struct MouseMode {
    bool on = false;
    uint64_t moves = 0, frame = 0;
    int32_t x = 0, y = 0;
    int32_t dx = 0, dy = 0;  // how far the mouse went since the editor's previous frame
    int32_t last_x = 0, last_y = 0;

    // seen: the mouse has a point (x, y); moves: its counted moves so far; down: its button is down over the
    // picture. Returns whether A is held.
    bool update(bool seen, int32_t px, int32_t py, uint64_t now_moves, bool down, float stick_len, uint64_t now) {
        const bool fresh = now > frame + 2;
        if (fresh) on = false, moves = now_moves;  // the editor was closed: what the mouse did meanwhile
        frame = now;
        const bool moved = seen && now_moves != moves;
        moves = now_moves;
        dx = (moved || down) && !fresh ? px - last_x : 0;  // an uncounted move is no motion: no grab, no wall turn
        dy = (moved || down) && !fresh ? py - last_y : 0;
        if (seen) last_x = px, last_y = py;
        if (moved || down) x = px, y = py;
        on = mouse_mode_next(on, moved || down, stick_len);
        return on && down;
    }
};

}  // namespace nx::edit_mouse
