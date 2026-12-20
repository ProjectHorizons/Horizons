// The mouse wheel on the game's lists (acnh/wheel.h): notches into rows, and the request a list gets for one row.
// Exit 0 when all pass.
#include <cstdio>
#include <cstdlib>

#include "wheel.h"

using namespace nx::wheel;
using acnh::ScrollBtnListCtrl;

static int g_failed = 0;

static void check(bool ok, const char* test, const char* what) {
    if (ok) return;
    std::printf("FAIL %s: %s\n", test, what);
    g_failed++;
}

static void notches() {
    const char* t = "notches";
    Wheel w;
    check(w.step(0) == 0, t, "a still wheel asks for nothing");

    w.add(-1, 10);
    check(w.step(10) == 1, t, "towards the player is down");
    w.taken(10);
    check(w.step(10) == 0, t, "one notch is one row");

    w.add(3, 20);
    for (int k = 0; k < 3; k++) {
        check(w.step(20 + k) == -1, t, "each notch of a fast spin is a row");
        w.taken(20 + k);
    }
    check(w.step(23) == 0, t, "and no more than that");

    for (int k = 0; k < 3; k++) w.add(-0.25f, 30 + 100 * k);
    check(w.step(230) == 0, t, "less than a notch waits");
    w.add(-0.25f, 330);
    check(w.step(330) == 1, t, "a trackpad's fractions add up, however slow");
    w.taken(330);

    w.add(-5, 400);
    w.add(1, 401);
    check(w.step(401) == -1, t, "a reversal drops what was left");
    w.taken(401);
    check(w.step(401) == 0, t, "of the old direction");

    w.add(-2, 500);
    check(w.step(500 + kWait + 1) == 0, t, "a notch no list took is dropped");
    check(w.step(500) == 0, t, "for good");

    Wheel beside;
    for (int k = 0; k < 60; k++) {  // a spin beside the list, a notch each 5 frames, that then moves onto it
        beside.add(-1, 5 * k);
        beside.step(5 * k);
    }
    int rows = 0;
    for (; beside.step(296); rows++) beside.taken(296);
    check(rows <= 2, t, "a spin no list took does not pile up");

    Wheel popup;
    popup.add(-5, 10);
    popup.taken(10);
    popup.add(-1, 900);  // the list was behind a popup, its handler not run
    rows = 0;
    for (; popup.step(900); rows++) popup.taken(900);
    check(rows == 1, t, "what a popup cut short does not come with a later notch");

    for (int parts : {3, 7, 12, 40, 60, 120}) {
        Wheel fine;
        for (int k = 0; k < parts; k++) fine.add(-1.0f / float(parts), 10);
        check(fine.step(10) == 1, t, "a notch sent in parts is a notch");
    }

    w.add(-30, 600);
    for (int k = 0; k < 30; k++) {
        check(w.step(600 + k) == 1, t, "a long spin outlasts the wait while rows are taken");
        w.taken(600 + k);
    }
}

// 5 rows shown of 10, 4 items each, the last row with 2 (38 items); the cursor on row `focused`, column `col`
static ScrollBtnListCtrl list(int first, int focused, int col) {
    ScrollBtnListCtrl l{};
    l.state = ScrollBtnListCtrl::kPlay;
    l.line_size = 4;
    l.item_count = 38;
    l.max_first_line = 5;
    l.flags = uint8_t(~ScrollBtnListCtrl::kLoops);
    l.scroll_direction = ScrollBtnListCtrl::kStill;
    l.first_line = first;
    l.focused_line = focused;
    l.focused_column = col;
    return l;
}

static bool is(const ScrollBtnListCtrl& l, int kind, int direction, int by) {
    return l.move_kind == kind && l.move_direction == direction && l.move_by == by && l.move_alternate;
}

static void requests() {
    const char* t = "requests";
    ScrollBtnListCtrl l = list(2, 4, 1);
    check(request_row(l, 1) && is(l, 3, 1, 5 * 4 + 1), t, "down: the cursor's item a row further");
    check(!request_row(l, 1), t, "a request the list has not run yet stays");

    l = list(2, 4, 1);
    check(request_row(l, -1) && is(l, 3, 0, 3 * 4 + 1), t, "up: a row back");

    l = list(0, 2, 0);
    check(!request_row(l, -1) && l.move_kind == 0, t, "nothing above the top");
    l = list(5, 7, 0);
    check(!request_row(l, 1) && l.move_kind == 0, t, "nothing below the end");

    l = list(4, 8, 3);
    check(request_row(l, 1) && is(l, 3, 1, 37), t, "a column the last row lacks becomes the last item");

    // The row half shown under the view (top + 5) and the one above it take the cursor too, from the mouse
    l = list(4, 9, 1);
    check(request_row(l, 1) && is(l, 3, 1, 9 * 4 + 1) && l.focused_line == 8, t,
          "down with the cursor on the last row: the view moves, the cursor stays on it");
    l = list(1, 0, 3);
    check(request_row(l, -1) && is(l, 3, 0, 3) && l.focused_line == 1, t, "up with it on the first: the same");
    l = list(2, 7, 1);
    check(request_row(l, 1) && is(l, 3, 1, 8 * 4 + 1) && l.focused_line == 7, t, "elsewhere it keeps its place");

    l = list(2, 4, 0);
    l.state = 3;
    check(!request_row(l, 1), t, "a paused list takes nothing");
}

static void requests_while_scrolling() {
    const char* t = "while scrolling";
    // Scrolling down from row 2 to 4, the cursor to land on row 6
    ScrollBtnListCtrl l = list(2, 6, 0);
    l.scroll_direction = 1;
    l.scroll_to = 4;
    l.scroll_at = 0.5f;
    l.scroll_by = 2;

    ScrollBtnListCtrl a = l;
    check(request_row(a, 1) && is(a, 3, 1, 7 * 4), t, "the same way: a row past where it goes");
    a = l;
    a.scroll_to = 5;
    check(!request_row(a, 1), t, "which is the end already");
    a = l;
    check(request_row(a, -1) && is(a, 3, 0, 3 * 4), t, "the other way: from the row now on top");

    a = l;
    a.focused_line = 9;
    check(request_row(a, 1) && is(a, 3, 1, 9 * 4) && a.focused_line == 8, t, "the cursor on the last row already");
    a = l;
    a.scroll_direction = 0;  // up from row 4 to 2, the cursor to land on row 7
    a.first_line = 4, a.scroll_to = 2, a.focused_line = 7;
    check(request_row(a, 1) && is(a, 3, 1, 9 * 4) && a.first_line + std::abs(a.scroll_to - a.focused_line) == 8, t,
          "and turning back there");

    a = l;
    a.scroll_at = 2;
    a.first_line = 4;
    check(request_row(a, -1) && is(a, 3, 0, 5 * 4), t, "one that has arrived is at rest");
}

static void loops() {
    const char* t = "loops";
    ScrollBtnListCtrl l = list(0, 0, 0);
    l.line_size = 1;
    l.flags = ScrollBtnListCtrl::kLoops;
    check(request_row(l, -1) && is(l, 2, 0, -1), t, "a looping list moves by its cursor, past its top too");
    l.move_kind = 0;
    check(request_row(l, 1) && is(l, 2, 1, 1), t, "and down");
}

int main() {
    notches();
    requests();
    requests_while_scrolling();
    loops();
    if (g_failed) std::printf("%d failed\n", g_failed);
    else std::printf("all passed\n");
    return g_failed ? 1 : 0;
}
