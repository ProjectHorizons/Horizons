// iOS touch controls: the drawn layout and its fingers (touch_fingers.h, as on Android) from SDL's finger events. The
// controls hide while a controller is in use and come back at the next touch. The settings screen, while open, takes
// the first finger as its mouse. SDL's mouse events made from touches are off (main): a finger on a drawn button must
// not also touch the game's screen.
//
// ios_touch_event and ios_touch_pad run on the main thread (the event loop, sample_input); touch_overlay on the
// presenter's.
#include <SDL3/SDL.h>

#include <mutex>

#include <nx/runtime.h>

#include "input/touch_fingers.h"
#include "platform/platform.h"
#include "platform/platform_sdl.h"
#include "ui/ui.h"

namespace nx::plat {

namespace {
std::mutex g_in;
TouchFingers g_touch;
bool g_gamepad = false;     // the last input came from a controller: the drawn controls hide
bool g_ui_finger = false;   // the settings screen has the first finger
SDL_FingerID g_ui_id = 0;

void update_size() {
    uint32_t w = 0, h = 0;
    window_size(w, h);
    if (w && h) g_touch.w = float(w), g_touch.h = float(h);
}

}  // namespace

void ios_touch_event(const SDL_Event& e) {
    std::lock_guard lk(g_in);
    switch (e.type) {
    case SDL_EVENT_GAMEPAD_ADDED:
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (!g_gamepad) nx::log("input: a controller is in use: touch controls hidden");
        g_gamepad = true;
        return;
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
        g_touch.drop();
        g_ui_finger = false;
        return;
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED:
        break;
    default:
        return;
    }
    update_size();
    const SDL_TouchFingerEvent& f = e.tfinger;
    const float x = f.x * g_touch.w, y = f.y * g_touch.h;
    const bool down = e.type == SDL_EVENT_FINGER_DOWN, up = e.type == SDL_EVENT_FINGER_UP,
               cancelled = e.type == SDL_EVENT_FINGER_CANCELED;

    // The settings screen: the first finger is its mouse while it is open.
    if (g_ui_finger && f.fingerID == g_ui_id) {
        nx::ui::ui_touch(x, y, !(up || cancelled));
        if (up || cancelled) g_ui_finger = false;
        return;
    }
    if (down && g_touch.held.empty() && nx::ui::ui_touch(x, y, true)) {
        g_touch.drop();
        g_ui_finger = true, g_ui_id = f.fingerID;
        return;
    }
    if (!touch_enabled()) {
        g_touch.drop();
        return;
    }

    if (down) {
        if (g_gamepad) nx::log("input: touch: touch controls shown");
        g_gamepad = false;
        g_touch.down(f.fingerID, x, y);
    } else if (e.type == SDL_EVENT_FINGER_MOTION) {
        g_touch.move(f.fingerID, x, y);
    } else {
        g_touch.up(f.fingerID, x, y, cancelled);
    }
}

// The touches' part of player 1's pad, before the settings screen sees it (sample_input).
void ios_touch_pad(PadState& p) {
    std::lock_guard lk(g_in);
    g_touch.pad(p);
    // The gear opens and closes the settings screen; it is not a pad button.
    static bool gear_held = false;
    const bool gear = p.buttons & kSettingsButton;
    if (gear && !gear_held) {
        nx::ui::ui_toggle();
        g_touch.drop();
    }
    gear_held = gear;
    p.buttons &= ~kSettingsButton;
}

// Nothing while a controller is in use.
size_t touch_overlay(OverlayShape* out, size_t max) {
    std::lock_guard lk(g_in);
    update_size();
    return g_gamepad || !touch_enabled() || nx::ui::ui_visible() ? 0 : g_touch.overlay(out, max);
}

}  // namespace nx::plat
