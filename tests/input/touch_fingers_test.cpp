// The fingers on the drawn controls (runtime/src/input/touch_fingers.cpp): what each one does to the pad and to the
// game's touch screen.
#include "input/touch_fingers.h"

#include <cstdlib>
#include <map>
#include <string>

#include "check.h"
#include "core/config.h"

namespace nx {
static std::map<std::string, std::string> g_config;
std::string config_get(const std::string& key, const std::string& fallback) {
    auto it = g_config.find(key);
    return it == g_config.end() ? fallback : it->second;
}
int config_get_int(const std::string&, int fallback) { return fallback; }
bool config_get_bool(const std::string&, bool fallback) { return fallback; }
void config_set(const std::string& key, const std::string& value) { g_config[key] = value; }

namespace plat {
static uint64_t g_now = 1;
static std::string g_screen;  // what the game's touch screen got
static bool g_typing = false;
uint64_t monotonic_ns() { return g_now; }
bool keyboard_state_known() { return true; }
bool keyboard_typing() { return g_typing; }
bool finger_down(float, float) { return g_screen += "d", true; }
void finger_move(float, float, bool drag) { g_screen += drag ? "M" : "m"; }
void finger_up() { g_screen += "u"; }
void finger_cancel() { g_screen += "c"; }
void finger_tap(float, float) { g_screen += "t"; }
void fingers_clear() { g_screen += "x"; }
}  // namespace plat
}  // namespace nx

using namespace nx::plat;

static PadState pad(TouchFingers& f) {
    PadState p;
    f.pad(p);
    return p;
}

int main() {
    constexpr float w = 1600, h = 900;
    TouchFingers f;
    f.w = w, f.h = h;

    // A drawn button is held until its finger lifts.
    CHECK(f.down(1, 0.915f * w, 0.7f * h) && pad(f).buttons == kA);
    f.up(1, 0.915f * w, 0.7f * h, false);
    CHECK(pad(f).buttons == 0 && g_screen.empty());

    // The stick: from where the finger went down, full at 0.12 heights; past its ring for a moment it runs, not while
    // the game takes text.
    f.down(2, 400, 450);
    f.move(2, 400 + 0.12f * h * 1.5f, 450);
    CHECK(pad(f).lx == kStickMax && pad(f).ly == 0 && pad(f).buttons == 0);
    g_now += 300'000'000;
    CHECK(pad(f).buttons == kB);
    g_typing = true;
    CHECK(pad(f).buttons == 0);
    g_typing = false;
    f.up(2, 400, 450, false);
    CHECK(g_screen.empty());  // pushed: no tap

    // A still tap on the stick's half reaches the game's screen; a cancelled one doesn't.
    f.down(3, 400, 450), f.up(3, 400, 450, false);
    CHECK(g_screen == "t");
    f.down(3, 400, 450), f.up(3, 400, 450, true);
    CHECK(g_screen == "t");

    // The game's screen: one finger, a drag once it went far, and its end.
    g_screen.clear();
    f.down(4, 0.6f * w, 0.4f * h), f.down(5, 0.62f * w, 0.4f * h);
    CHECK(g_screen == "d" && f.held.size() == 1);
    f.move(4, 0.6f * w, 0.41f * h), f.move(4, 0.6f * w, 0.5f * h), f.up(4, 0.6f * w, 0.5f * h, false);
    CHECK(g_screen == "dmMMu" && f.held.empty());
    g_screen.clear();
    f.down(4, 0.6f * w, 0.4f * h), f.clear();
    CHECK(g_screen == "dc" && f.held.empty());

    // Drawn: every button, the right stick's two circles or none, and the stick at rest; brighter while held.
    OverlayShape at_rest[32], held[32];
    const size_t n = f.overlay(at_rest, 32);
    f.down(6, 0.915f * w, 0.7f * h);
    CHECK(n > 15 && f.overlay(held, 32) == n && held[0].alpha > at_rest[0].alpha && held[1].alpha == at_rest[1].alpha);
    CHECK(f.overlay(held, 3) == 3);
    return failures != 0;
}
