#include <cstdlib>
// Android input: game controllers and touch.
#include <aaudio/AAudio.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android/window.h>
#include <android_native_app_glue.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <jni.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkan/vulkan.h>

#include <nx/runtime.h>

#include "core/kernel.h"
#include "platform/platform.h"
#include "platform/platform_android.h"
#include "core/config.h"
#include "input/touch_fingers.h"
#include "ui/ui.h"

namespace nx::plat {

// ---- input: game controllers + touch --------------------------------------------------------------------------
// Touch: the drawn layout and its fingers (touch_fingers.h). Without a drawn layout: left half = virtual stick; right
// half = four buttons in a diamond around the thumb (Y up-left, X up-right, B down-left, A down-right), top corners
// L / R, top centre +.

namespace {
std::mutex g_in;
PadState g_pad_buttons;  // controller state
TouchFingers g_touch;
bool g_gamepad = false;  // the last input came from a controller: the drawn touch controls hide
bool g_pad_connected = false;  // a controller is connected (platform_android.cpp polls the system's input devices)
std::string g_pad_name, g_pad_kind;  // the first one's (controller_name, controller_kind)
std::atomic<uint64_t> g_ui_taps{0};     // ui_taps
std::atomic<bool> g_ui_finger{false};  // ui_finger_down

// Settings > Controls > Confirm / cancel buttons (input.layout), as on the other hosts (platform_sdl.cpp): "console"
// keeps the game's A on the right face button, "xbox" puts it on the bottom one. Read again when the config changes.
bool xbox_layout() {
    static uint64_t gen = ~0ull;
    static bool xbox = false;
    if (uint64_t g = config_generation(); g != gen) {
        gen = g;
        xbox = config_get("input.layout", "console") == "xbox";
    }
    return xbox;
}

// Settings > Controls > Swap X and Y (input.swap_xy). Android names the face buttons by position as Xbox labels them,
// BUTTON_X the left one and BUTTON_Y the top one, but that holds only where the system has a key layout for the
// controller or its driver reports them the Xbox way. Linux's own codes call the top button BTN_X (BTN_NORTH) and the
// left one BTN_Y (BTN_WEST), and Android's generic key layout turns those into BUTTON_X and BUTTON_Y: on a controller
// whose driver follows them and that Android has no layout for, X and Y arrive swapped while A and B are right. Which
// controllers do differs between phones and Android versions, so the player chooses; the desktop hosts have SDL's
// controller database for this.
bool swap_xy() {
    static uint64_t gen = ~0ull;
    static bool swap = false;
    if (uint64_t g = config_generation(); g != gen) {
        gen = g;
        swap = config_get_bool("input.swap_xy", false);
    }
    return swap;
}

uint64_t key_to_button(int32_t k) {
    switch (k) {
        // Android names the face buttons by position, as Xbox labels them: BUTTON_A is the bottom one, BUTTON_B the
        // right one. Console layout: bottom = Nintendo B, right = Nintendo A; Xbox layout: the other way round.
        // BUTTON_X (left) is Nintendo Y and BUTTON_Y (top) Nintendo X with either layout, as on the desktop
        // (platform_sdl.cpp: the Xbox layout moves A and B only); swap_xy above for controllers that say otherwise.
        case AKEYCODE_BUTTON_A: return xbox_layout() ? kA : kB;
        case AKEYCODE_BUTTON_B: return xbox_layout() ? kB : kA;
        case AKEYCODE_BUTTON_X: return swap_xy() ? kX : kY;
        case AKEYCODE_BUTTON_Y: return swap_xy() ? kY : kX;
        case AKEYCODE_BUTTON_L1: return kL;
        case AKEYCODE_BUTTON_R1: return kR;
        case AKEYCODE_BUTTON_L2: return kZL;
        case AKEYCODE_BUTTON_R2: return kZR;
        case AKEYCODE_BUTTON_START: return kPlus;
        case AKEYCODE_BUTTON_SELECT: return kMinus;
        case AKEYCODE_BUTTON_THUMBL: return kStickL;
        case AKEYCODE_BUTTON_THUMBR: return kStickR;
        case AKEYCODE_DPAD_LEFT: return kLeft;
        case AKEYCODE_DPAD_UP: return kUp;
        case AKEYCODE_DPAD_RIGHT: return kRight;
        case AKEYCODE_DPAD_DOWN: return kDown;
        case AKEYCODE_BACK: return kMinus;
        default: return 0;
    }
}

uint64_t touch_button(float x, float y) {
    float nx_ = x / g_touch.w, ny = y / g_touch.h;
    if (ny < 0.2f) return nx_ < 0.6f ? (nx_ < 0.45f ? kL : kPlus) : (nx_ > 0.85f ? kR : kZR);
    bool up = ny < 0.6f, right = nx_ > 0.8f;
    if (up) return right ? kX : kY;
    return right ? kA : kB;
}

}  // namespace

int32_t on_input(android_app*, AInputEvent* e) {
    std::lock_guard lk(g_in);
    int32_t type = AInputEvent_getType(e);
    int32_t src = AInputEvent_getSource(e);
    if (type == AINPUT_EVENT_TYPE_KEY) {
        // The layout changed (the settings screen) while A or B was held: its release now names the other button.
        static bool layout_was = xbox_layout(), swap_was = swap_xy();
        if (xbox_layout() != layout_was) layout_was = !layout_was, g_pad_buttons.buttons &= ~(kA | kB);
        if (swap_xy() != swap_was) swap_was = !swap_was, g_pad_buttons.buttons &= ~(kX | kY);
        uint64_t b = key_to_button(AKeyEvent_getKeyCode(e));
        if (!b) return 0;
        g_gamepad = true;
        rumble_device(AInputEvent_getDeviceId(e));
        if (AKeyEvent_getAction(e) == AKEY_EVENT_ACTION_DOWN)
            g_pad_buttons.buttons |= b;
        else if (AKeyEvent_getAction(e) == AKEY_EVENT_ACTION_UP)
            g_pad_buttons.buttons &= ~b;
        return 1;
    }
    if (type != AINPUT_EVENT_TYPE_MOTION) return 0;
    if ((src & AINPUT_SOURCE_JOYSTICK) == AINPUT_SOURCE_JOYSTICK) {
        g_gamepad = true;
        rumble_device(AInputEvent_getDeviceId(e));
        auto axis = [&](int32_t a) {
            float v = AMotionEvent_getAxisValue(e, a, 0);
            return std::fabs(v) < 0.15f ? 0 : int32_t(std::clamp(v, -1.f, 1.f) * kStickMax);
        };
        g_pad_buttons.lx = axis(AMOTION_EVENT_AXIS_X);
        g_pad_buttons.ly = -axis(AMOTION_EVENT_AXIS_Y);
        g_pad_buttons.rx = axis(AMOTION_EVENT_AXIS_Z);
        g_pad_buttons.ry = -axis(AMOTION_EVENT_AXIS_RZ);
        float hx = AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_HAT_X, 0);
        float hy = AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_HAT_Y, 0);
        g_pad_buttons.buttons &= ~(kLeft | kRight | kUp | kDown | kZL | kZR);
        if (hx < -0.5f) g_pad_buttons.buttons |= kLeft;
        if (hx > 0.5f) g_pad_buttons.buttons |= kRight;
        if (hy < -0.5f) g_pad_buttons.buttons |= kUp;
        if (hy > 0.5f) g_pad_buttons.buttons |= kDown;
        if (AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_LTRIGGER, 0) > 0.4f ||
            AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_BRAKE, 0) > 0.4f)
            g_pad_buttons.buttons |= kZL;
        if (AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_RTRIGGER, 0) > 0.4f ||
            AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_GAS, 0) > 0.4f)
            g_pad_buttons.buttons |= kZR;
        return 1;
    }
    if ((src & AINPUT_SOURCE_TOUCHSCREEN) != AINPUT_SOURCE_TOUCHSCREEN) return 0;
    {  // The settings screen, while open, takes the first finger as its mouse (whatever the on-screen controls).
        int32_t kind0 = AMotionEvent_getAction(e) & AMOTION_EVENT_ACTION_MASK;
        bool up = kind0 == AMOTION_EVENT_ACTION_UP || kind0 == AMOTION_EVENT_ACTION_CANCEL;
        if (nx::ui::ui_touch(AMotionEvent_getX(e, 0), AMotionEvent_getY(e, 0), !up)) {
            g_touch.drop();
            if (up) g_ui_taps.fetch_add(1, std::memory_order_relaxed);
            g_ui_finger.store(!up, std::memory_order_relaxed);
            return 1;
        }
    }
    if (!touch_enabled()) {  // NX_TOUCH_SHOW=0, or turned off in the settings
        g_touch.drop();
        return 0;
    }
    int32_t action = AMotionEvent_getAction(e);
    int32_t kind = action & AMOTION_EVENT_ACTION_MASK;
    size_t index = size_t((action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
    if (ANativeWindow* w = android_window()) {
        g_touch.w = float(ANativeWindow_getWidth(w));
        g_touch.h = float(ANativeWindow_getHeight(w));
    }
    if (kind == AMOTION_EVENT_ACTION_DOWN || kind == AMOTION_EVENT_ACTION_POINTER_DOWN) {
        float x = AMotionEvent_getX(e, index), y = AMotionEvent_getY(e, index);
        g_gamepad = false;
        rumble_device(-1);
        // The first finger of a gesture: no other is down. A touch left from one whose end was not seen here (the
        // controls turned off meanwhile) would otherwise keep its button held, or share the new finger's id.
        if (kind == AMOTION_EVENT_ACTION_DOWN) g_touch.clear();
        const uint64_t id = uint64_t(AMotionEvent_getPointerId(e, index));
        if (!g_touch.down(id, x, y)) {
            const bool left = x < g_touch.w * 0.5f;
            g_touch.held.push_back({id, x, y, x, y, left, left ? 0 : touch_button(x, y)});
        }
    } else if (kind == AMOTION_EVENT_ACTION_UP || kind == AMOTION_EVENT_ACTION_POINTER_UP ||
               kind == AMOTION_EVENT_ACTION_CANCEL) {
        // Cancelled: the system took the gesture (a swipe from the edge) or, from Android 13 on, one finger of it (a
        // palm: MotionEvent.FLAG_CANCELED, not in the NDK's headers).
        constexpr int32_t kFlagCanceled = 0x20;
        const bool cancelled = kind == AMOTION_EVENT_ACTION_CANCEL || (AMotionEvent_getFlags(e) & kFlagCanceled);
        g_touch.up(uint64_t(AMotionEvent_getPointerId(e, index)), AMotionEvent_getX(e, index), AMotionEvent_getY(e, index),
                   cancelled);
        if (kind == AMOTION_EVENT_ACTION_UP || kind == AMOTION_EVENT_ACTION_CANCEL) g_touch.clear();
    } else if (kind == AMOTION_EVENT_ACTION_MOVE) {
        for (size_t k = 0; k < AMotionEvent_getPointerCount(e); k++)
            g_touch.move(uint64_t(AMotionEvent_getPointerId(e, k)), AMotionEvent_getX(e, k), AMotionEvent_getY(e, k));
    }
    return 1;
}

uint64_t ui_taps() { return g_ui_taps.load(std::memory_order_relaxed); }
bool ui_finger_down() { return g_ui_finger.load(std::memory_order_relaxed); }

bool headless() {  // NX_HEADLESS (platform.h)
    static const bool on = std::getenv("NX_HEADLESS") != nullptr;
    return on;
}

bool read_player_pad(int, PadState&) { return false; }  // player 1 only on this host

void read_pad(PadState& p) {
    std::lock_guard lk(g_in);
    p.buttons |= g_pad_buttons.buttons;
    if (g_pad_buttons.lx || g_pad_buttons.ly) {
        p.lx = g_pad_buttons.lx;
        p.ly = g_pad_buttons.ly;
    }
    p.rx = g_pad_buttons.rx;
    p.ry = g_pad_buttons.ry;
    g_touch.pad(p);
    input_script(p);  // NX_INPUT_SCRIPT (config.txt): scripted runs on the phone, as on the Mac
    // The gear opens and closes the settings screen; it is not a pad button.
    static bool gear_held = false;
    bool gear = p.buttons & kSettingsButton;
    if (gear && !gear_held) nx::ui::ui_toggle();
    gear_held = gear;
    p.buttons &= ~kSettingsButton;
    // The settings screen takes the controller while it is open (and watches for its Minus + Plus combo).
    bool ui = nx::ui::ui_pad(p.buttons, p.lx, p.ly);
    p.buttons = nx::ui::ui_filter_game_buttons(p.buttons, ui);
    // A finger may be down with no event to come: the settings opened with the controller, or it rests.
    if (ui) p = PadState{}, g_touch.drop();
}

// Their ends may go elsewhere or nowhere: held, they would stay so when the player comes back.
void input_lost() {
    std::lock_guard lk(g_in);
    g_touch.drop();
    g_pad_buttons = PadState{};  // its sticks too
}

namespace {
// What kind of controller, for the button icons and the settings screen's hints (controller_kind): by its maker's USB
// id, else by its name; "generic" for the rest, which glyphs.cpp shows with Xbox icons, as on the desktop.
std::string kind_of(const GamepadInfo& pad) {
    std::string n = pad.name;
    for (char& c : n) c = char(std::tolower(static_cast<unsigned char>(c)));
    auto has = [&](const char* w) { return n.find(w) != std::string::npos; };
    if (has("dualsense") || has("ps5")) return "playstation5";  // a DualSense names itself; Sony's id is shared
    switch (pad.vendor) {
        case 0x045e: return "xbox";         // Microsoft
        case 0x054c: return "playstation";  // Sony
        case 0x057e: return "switch";       // Nintendo
    }
    if (has("xbox")) return "xbox";
    if (has("dualshock") || has("playstation") || has("ps4") || n == "wireless controller")
        return "playstation";
    if (has("pro controller") || has("joy-con") || has("nintendo") || has("switch")) return "switch";
    return "generic";
}

}  // namespace

// The controllers connected: one hides the touch controls at once (as on its first input); none brings them back.
void set_gamepads(std::vector<GamepadInfo> pads) {
    std::lock_guard lk(g_in);
    static std::string seen;  // the controllers logged last: each change once
    std::string ids;
    for (const GamepadInfo& p : pads)
        ids += std::to_string(p.id) + ":" + std::to_string(p.vendor) + ":" + std::to_string(p.product) + ":" + p.name + ";";
    if (ids != seen) {
        seen = ids;
        for (const GamepadInfo& p : pads)
            nx::log("input: controller \"%s\" (%04x:%04x, device %d, %s)", p.name.c_str(), p.vendor & 0xffff,
                    p.product & 0xffff, p.id, kind_of(p).c_str());
    }
    g_pad_name = pads.empty() ? std::string() : pads[0].name.empty() ? std::string("Controller") : pads[0].name;
    g_pad_kind = pads.empty() ? std::string() : kind_of(pads[0]);
    const bool connected = !pads.empty();
    if (connected == g_pad_connected) return;
    g_pad_connected = connected;
    g_gamepad = connected;
    nx::log("input: a controller %s: touch controls %s", connected ? "connected" : "disconnected",
            connected ? "hidden" : "shown");
}

std::string controller_name() {
    std::lock_guard lk(g_in);
    return g_pad_name;
}

InputDevice last_input_device() { return InputDevice::None; }  // no keyboard bindings here: the controller's icons

std::string controller_kind() {
    std::lock_guard lk(g_in);
    return g_pad_kind;
}

// Nothing while a controller is in use or for games without a drawn layout.
size_t touch_overlay(OverlayShape* out, size_t max) {
    std::lock_guard lk(g_in);
    if (ANativeWindow* w = android_window()) {  // the layout fits the screen's shape (touch_layout.cpp)
        g_touch.w = float(ANativeWindow_getWidth(w));
        g_touch.h = float(ANativeWindow_getHeight(w));
    }
    return g_gamepad || !touch_enabled() ? 0 : g_touch.overlay(out, max);
}

}  // namespace nx::plat
