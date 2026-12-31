// The fingers on the drawn controls (touch_layout.h), for the hosts that have a touch screen: Android
// (platform_android_input.cpp) and iOS (platform_ios_touch.cpp) say what each finger did. Its buttons and right stick
// first; then the left half is the virtual stick (relative to where the finger went down), and the rest the game's own
// touch screen (ACNH), which a tap on the stick's half reaches too.
//
// Not locked: the host calls it under its own input lock.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "input/touch_layout.h"
#include "platform/platform.h"

namespace nx::plat {

struct TouchFinger {
    uint64_t id;
    float x0, y0, x, y;    // where it went down and where it is (pixels)
    bool left = false;     // the stick
    uint64_t button = 0;   // a drawn button, kTouchRightStick: the right stick
    bool run = false;      // the stick: holding the run button (pad)
    uint64_t past_ns = 0;  // the stick: when it went past the run distance, 0 while inside it
    float reach = 1;       // the right stick: a full push (pixels)
    bool screen = false;   // the game's touch screen
    uint64_t down_ns = 0;  // when it went down, and how far from there it has been (pixels)
    float moved = 0;
};

struct TouchFingers {
    std::vector<TouchFinger> held;
    float w = 1, h = 1;  // the screen (pixels)

    bool down(uint64_t id, float x, float y);  // false: there are no drawn controls
    void move(uint64_t id, float x, float y);
    void up(uint64_t id, float x, float y, bool cancelled);
    // Touches whose end was not seen: the game's screen drops its own. Taps that ended still reach it.
    void clear();
    // Nothing more from the touches until new ones (the settings opened, the controls went off, the app lost the
    // focus): not even what the game has not seen yet.
    void drop();

    void pad(PadState& p);  // their part of player 1's pad
    // The drawn layout's buttons (brighter while pressed) and the stick under the thumb
    size_t overlay(OverlayShape* out, size_t max) const;
};

}  // namespace nx::plat
