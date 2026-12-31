// The mouse wheel on the game's lists (acnh/pointer.cpp): what needs no guest code, tested by tests/acnh/wheel_test.cpp.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

#include <nx/fps.h>

#include "types/game.h"

namespace nx::wheel {

constexpr uint64_t kWait = 6;  // 30 Hz frames a notch waits for a list to take it, as a click does
constexpr float kNotch = 0.999f;  // some wheels send a notch in parts, whose sum rounds to just under 1

// Notches into rows, one at a time: a list takes one request per update
struct Wheel {
    float lines = 0;  // up is positive, as SDL has it
    uint64_t until = 0;

    // Notches still waiting keep their time: a spin no list takes must not pile up for the next one.
    void add(float notches, uint64_t frame) {
        if (lines * notches < 0) lines = 0;
        if (!step(frame)) until = frame + fps::frames(kWait);
        lines += notches;
    }

    // The row to scroll by: -1 up, 1 down, 0 none. Less than a notch (a trackpad's) waits for the rest of it.
    int step(uint64_t frame) {
        if (std::fabs(lines) < kNotch) return 0;
        if (frame > until) lines = 0;
        return lines > 0 ? -1 : lines < 0 ? 1 : 0;
    }

    void taken(uint64_t frame) {
        lines -= std::copysign(1.0f, lines);
        until = frame + fps::frames(kWait);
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
        bool turns = false;  // back from a scroll the other way: the update counts the cursor from the row now on top
        if (l.scroll_direction != List::kStill && std::fabs(l.scroll_by - l.scroll_at) > 1e-4f) {
            turns = l.scroll_direction != direction;
            if (turns) cursor = top + std::abs(l.scroll_to - cursor);
            else top = l.scroll_to;
        }
        if (dir > 0 ? top >= l.max_first_line : top <= 0) return false;

        // The mouse also puts the cursor on the rows half shown beside the view (main+375f740). On the list's first or
        // last one it has no row to go to, and the list would not scroll: it is said to come from the row before.
        const int to = std::clamp(cursor + dir, 0, (l.item_count - 1) / l.line_size);
        if (to != cursor + dir) l.focused_line = turns ? l.scroll_to + (to - dir - top) : to - dir;

        l.move_kind = List::kMovePage;
        l.move_by = std::min(to * l.line_size + l.focused_column, l.item_count - 1);
    }

    l.move_direction = direction;
    l.move_alternate = true;
    return true;
}

}  // namespace nx::wheel
