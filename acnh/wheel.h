// The mouse wheel on the game's lists (acnh/pointer.cpp): what needs no guest code, tested by tests/wheel_test.cpp.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "types/game.h"

namespace nx::wheel {

constexpr uint64_t kWait = 6;  // frames a notch waits for a list to take it, as a click does

// Notches into rows, one at a time: a list takes one request per update
struct Wheel {
    float lines = 0;  // up is positive, as SDL has it
    uint64_t until = 0;

    void add(float notches, uint64_t frame) {
        if (lines * notches < 0) lines = 0;
        lines += notches;
        until = frame + kWait;
    }

    // The row to scroll by: -1 up, 1 down, 0 none. Less than a notch (a trackpad's) waits for the rest of it.
    int step(uint64_t frame) {
        if (std::fabs(lines) < 1) return 0;
        if (frame > until) lines = 0;
        return lines > 0 ? -1 : lines < 0 ? 1 : 0;
    }

    void taken(uint64_t frame) {
        lines -= std::copysign(1.0f, lines);
        until = frame + kWait;
    }
};

// Asks the list for a row up (-1) or down (1), the cursor keeping its place on the screen. False at an end. The request
// goes in the fields the list's own key handlers write (main+3762978, main+3762ab4); its update (main+375fd8c) runs it
// and clears them. A page move with `move_alternate` goes to the item `move_by` and scrolls as many rows as the cursor
// then moves, adding to a scroll the same way; the keys never ask for it, but the update has it. Looping lists take no
// page moves, only the cursor's, as main+2b24d7c asks.
inline bool request_row(acnh::ScrollBtnListCtrl& l, int dir) {
    using List = acnh::ScrollBtnListCtrl;
    if (l.state != List::kPlay || l.move_kind) return false;

    const int direction = dir > 0;
    if (l.flags & List::kLoops) {
        l.move_kind = List::kMoveLine;
        l.move_by = dir;
    } else {
        int top = l.first_line, cursor = l.focused_line;
        if (l.scroll_direction != List::kStill && std::fabs(l.scroll_by - l.scroll_at) > 1e-4f) {
            if (l.scroll_direction == direction) top = l.scroll_to;
            else cursor = top + std::abs(l.scroll_to - cursor);
        }
        if (dir > 0 ? top >= l.max_first_line : top <= 0) return false;

        l.move_kind = List::kMovePage;
        l.move_by = std::clamp((cursor + dir) * l.line_size + l.focused_column, 0, std::max(l.item_count - 1, 0));
    }

    l.move_direction = direction;
    l.move_alternate = true;
    return true;
}

}  // namespace nx::wheel
