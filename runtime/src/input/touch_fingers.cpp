#include "input/touch_fingers.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/config.h"

namespace nx::plat {

namespace {

constexpr uint64_t kRunButton = kB;  // what the on-screen stick holds to run: ACNH's B

// A drag has been 0.05 screen heights (3 mm on a phone) or more from where it went down, also if it came back: a swipe
// that ends on a menu item is no tap. A finger that only rests, however long, is none (typing with two thumbs).
constexpr float kDrag = 0.05f;

// A finger lifted from the stick that was a tap, down a moment and still, so the stick was not pushed: it taps the
// game's screen where it went down. The keys of the game's keyboard and menu items in the stick's half answer so, in
// the order the fingers lift, also while another one rests on the game's screen (finger_tap); during its drag they do
// not. In the world a tap does nothing; while a message waits for its next page (the ▼) it turns the page, as A does.
void stick_tap(const TouchFinger& t, float w, float h) {
    constexpr uint64_t kTapNs = 300'000'000;
    constexpr float kStill = 0.02f;  // screen heights: a sixth of the stick's way, about Android's own touch slop
    if (!t.left || t.moved > kStill * h || monotonic_ns() - t.down_ns > kTapNs) return;
    const float x = t.x0 / w, y = t.y0 / h;
    if (touch_screen_at(x, y, w / h)) finger_tap(x, y);
}

void set_place(TouchFinger& t, float x, float y) {
    t.x = x, t.y = y;
    t.moved = std::max(t.moved, std::hypot(x - t.x0, y - t.y0));
}

// A button's letters ("A", "ZR", "+") in the glyphs present.frag draws: "ABXYRLZ+-"; nothing for the d-pad and gear.
uint32_t label_code(const char* t) {
    static const char kGlyphs[] = "ABXYRLZ+-";
    uint32_t code = 0;
    for (int c = 0; c < 2 && t[c]; c++) {
        const char* at = std::strchr(kGlyphs, t[c]);
        if (!at) return 0;  // a letter there is no glyph for: none rather than half a label
        code |= uint32_t(at - kGlyphs + 1) << (8 * c);
    }
    return code;
}

}  // namespace

bool TouchFingers::down(uint64_t id, float x, float y) {
    size_t drawn = 0;
    const TouchButton* layout = touch_buttons(drawn, w / h);
    if (!drawn) return false;
    TouchFinger t{id, x, y, x, y};
    t.button = touch_hit(x / w, y / h, w / h);
    t.down_ns = monotonic_ns();
    const TouchZone zone = t.button ? TouchZone::None : touch_zone(x / w, y / h, w / h);
    t.left = zone == TouchZone::Stick;
    // The game's touch screen has one finger at a time, as the PC's has one mouse: a second one there does nothing. Not
    // one that starts on a bar beside the picture: it would keep the others from the game's screen.
    const bool screen_held = std::any_of(held.begin(), held.end(), [](const TouchFinger& f) { return f.screen; });
    t.screen = zone == TouchZone::Screen && !screen_held && finger_down(x / w, y / h);
    if (t.button == kTouchRightStick) t.reach = std::max(1.0f, layout[drawn - 1].r * h);  // the last one
    if (t.button || t.left || t.screen) held.push_back(t);
    return true;
}

void TouchFingers::move(uint64_t id, float x, float y) {
    for (TouchFinger& t : held) {
        if (t.id != id) continue;
        set_place(t, x, y);
        if (t.screen) finger_move(x / w, y / h, t.moved > kDrag * h);
    }
}

void TouchFingers::up(uint64_t id, float x, float y, bool cancelled) {
    const auto it = std::find_if(held.begin(), held.end(), [&](const TouchFinger& t) { return t.id == id; });
    if (it == held.end()) return;
    TouchFinger t = *it;
    held.erase(it);
    set_place(t, x, y);
    if (t.screen && cancelled) finger_cancel();
    else if (t.screen) finger_move(x / w, y / h, t.moved > kDrag * h), finger_up();
    else if (!cancelled) stick_tap(t, w, h);
}

void TouchFingers::clear() {
    for (const TouchFinger& t : held)
        if (t.screen) finger_cancel();
    held.clear();
}

void TouchFingers::drop() {
    held.clear();
    fingers_clear();
}

void TouchFingers::pad(PadState& p) {
    if (held.empty()) return;
    const float radius = std::max(1.f, h * 0.12f);
    size_t drawn = 0;
    touch_buttons(drawn, w / h);
    // A drawn layout's stick pushed past its ring also holds the run button (ACNH: B, run), so running needs no second
    // thumb on the right side. In ACNH's menus B is also Cancel, and in its software keyboard Delete: a full push there
    // must not back out of menus or delete the name being typed. So it runs only past the ring (kRunOn) and after a
    // moment there (kRunDelayNs): a push across a menu or the keyboard is over before that. It stops back inside the
    // ring (kRunOff), not at the same line, so a thumb resting near it does not press B again and again. Never while
    // the game says its text entry is open (plat::keyboard_text_entry); input.touch_run = 0 (Settings > Controls) turns
    // it off.
    constexpr float kRunOn = 1.3f, kRunOff = 1.1f;
    constexpr uint64_t kRunDelayNs = 250'000'000;
    const bool can_run = drawn && config_get_bool("input.touch_run", true) &&
                         !(keyboard_state_known() && keyboard_typing());
    const uint64_t now = monotonic_ns();
    const auto axis = [](float v) { return int32_t(std::clamp(v, -1.f, 1.f) * kStickMax); };
    for (TouchFinger& t : held) {
        if (t.left) {
            const float dx = (t.x - t.x0) / radius, dy = (t.y - t.y0) / radius;
            p.lx = axis(dx), p.ly = axis(-dy);
            const float d = std::hypot(dx, dy);
            if (!can_run || (t.run ? d < kRunOff : d <= kRunOn)) {
                t.run = false;
                t.past_ns = 0;
            } else if (!t.run) {
                if (!t.past_ns) t.past_ns = now;
                t.run = now - t.past_ns >= kRunDelayNs;
            }
            if (t.run) p.buttons |= kRunButton;
        } else if (t.button == kTouchRightStick) {  // from where it went down, as the stick
            p.rx = axis((t.x - t.x0) / t.reach), p.ry = axis((t.y0 - t.y) / t.reach);
        } else {
            p.buttons |= t.button;
        }
    }
}

size_t TouchFingers::overlay(OverlayShape* out, size_t max) const {
    size_t n = 0, k = 0;
    const TouchButton* b = touch_buttons(n, w / h);
    if (!n) return 0;
    const float shade = touch_opacity_scale();
    const TouchFinger* stick = nullptr;
    const TouchFinger* rstick = nullptr;
    uint64_t pressed = 0;
    for (const TouchFinger& t : held) {
        if (t.left) stick = &t;
        if (t.button == kTouchRightStick) rstick = &t;
        pressed |= t.button | (t.run ? kRunButton : 0);
    }
    // A stick under the thumb: its ring (radius r, screen heights) where the thumb went down, the knob where it is.
    auto held_stick = [&](const TouchFinger& t, float r, float knob, float ring_alpha) {
        const float dx = (t.x - t.x0) / h, dy = (t.y - t.y0) / h;
        const float len = std::hypot(dx, dy), s = len > r ? r / len : 1.f;
        out[k++] = {t.x0 / w, t.y0 / h, r, std::min(1.0f, ring_alpha * shade)};
        out[k++] = {(t.x0 / h + dx * s) * h / w, t.y0 / h + dy * s, knob, std::min(1.0f, 0.45f * shade)};
    };
    for (size_t i = 0; i < n && k < max; i++) {
        if (b[i].button == kTouchRightStick) {  // a ring with its knob, not a button
            if (k + 2 > max) continue;
            if (rstick) {
                held_stick(*rstick, b[i].r, b[i].r * 0.45f, 0.14f);
            } else {
                out[k++] = {b[i].x, b[i].y, b[i].r, std::min(1.0f, 0.1f * shade)};
                out[k++] = {b[i].x, b[i].y, b[i].r * 0.45f, std::min(1.0f, 0.2f * shade)};
            }
            continue;
        }
        out[k++] = {b[i].x, b[i].y, b[i].r, std::min(1.0f, (pressed & b[i].button ? 0.5f : 0.2f) * shade),
                    label_code(touch_label(i))};
    }
    if (stick && k + 2 <= max) {
        // The ring lights up while the stick holds the run button (pad), as that button does.
        held_stick(*stick, 0.12f, 0.055f, stick->run ? 0.3f : 0.14f);
    } else if (!stick && k < max && !touch_stick_hidden()) {  // Settings > Controls > Hide the stick at rest
        float sx, sy, sr;
        touch_stick_rest(w / h, touch_mirrored(), sx, sy, sr);
        out[k++] = {sx, sy, sr, std::min(1.0f, 0.08f * shade)};  // where the stick goes
    }
    return k;
}

}  // namespace nx::plat
