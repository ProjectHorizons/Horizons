// Which controller holds each player (runtime/src/pad_choice.h). Standalone:
//   c++ -std=c++20 -Iruntime/src tests/pad_choice_test.cpp
// or through CMake (-DNX_TESTS=ON, ctest). Exit code 0: every case passed.
#include <cstdio>
#include <cstdlib>

#include "pad_choice.h"

using Slots = nx::plat::PadSlots;

namespace {

int g_failed = 0;
void expect(bool ok, const char* what, int line) {
    if (!ok) std::printf("FAIL line %d: %s\n", line, what), g_failed++;
}
#define EXPECT(x) expect((x), #x, __LINE__)

constexpr uint64_t kA = 1, kB = 2;

struct Host {
    Slots slots;
    std::vector<Slots::Pad> pads;
    uint64_t ms = 1000;

    Slots::Pad& pad(uint32_t id) {
        for (auto& p : pads)
            if (p.id == id) return p;
        std::abort();
    }
    void run(uint64_t time) {
        for (const uint64_t end = ms + time; ms < end; ms += 2) slots.update(pads, ms);
    }
    void connect(std::vector<Slots::Pad> list) {
        pads = std::move(list);
        run(10);
    }
    void tap(uint32_t id, uint64_t button = kA) {
        pad(id).buttons |= button;
        run(80);
        pad(id).buttons &= ~button;
        run(200);
    }
    // One press on two copies of a controller, the second `late` ms after the first.
    void tap_both(uint32_t first, uint32_t second, uint64_t late) {
        pad(first).buttons |= kA;
        run(late);
        pad(second).buttons |= kA;
        run(80);
        pad(first).buttons &= ~kA;
        run(late);
        pad(second).buttons &= ~kA;
        run(100);
    }
};

void joins_on_a_press() {  // one that gives no input never joins; the press that joins is withheld until released
    Host h;
    h.connect({{7}, {9}});
    h.run(500);
    EXPECT(h.slots.player(0) == 0);
    h.pad(9).buttons = kA;
    h.run(80);
    EXPECT(h.slots.player(0) == 9 && h.slots.withheld(0));
    h.pad(9).buttons = 0;
    h.run(10);
    EXPECT(!h.slots.withheld(0));
    EXPECT(h.slots.slot(7) == -1);
}

void held_when_it_connects() {  // a button down at connection joins only once pressed again
    Host h;
    h.connect({{1, kA}});
    h.run(500);
    EXPECT(h.slots.player(0) == 0);
    h.pad(1).buttons = kA | kB;
    h.run(80);
    EXPECT(h.slots.player(0) == 1);
}

void players_in_order() {  // the order of their first presses, kept while they stay connected
    Host h;
    h.connect({{1}, {2}, {3}});
    h.tap(3);
    h.tap(1);
    h.tap(3);
    h.tap(2);
    EXPECT(h.slots.player(0) == 3 && h.slots.player(1) == 1 && h.slots.player(2) == 2 && h.slots.player(3) == 0);
}

void copies() {  // the copy of one that holds a player, or of one earlier in SDL's list, does not join
    for (uint64_t late : {0, 10, 40}) {
        Host h;
        h.connect({{1}, {2}});
        h.tap_both(1, 2, late);  // both waiting: the first of the list joins
        EXPECT(h.slots.player(0) == 1 && h.slots.player(1) == 0);
        h.tap_both(2, 1, late);  // the copy's press comes first this time
        h.tap_both(1, 2, late);
        EXPECT(h.slots.player(1) == 0);
    }
    Host h;  // the copy reacts first, before the first of the list has joined
    h.connect({{1}, {2}});
    h.tap_both(2, 1, 10);
    EXPECT(h.slots.player(0) == 1 && h.slots.player(1) == 0);
    h.tap(2);  // a press of its own still joins: two players who pressed at once lose only that press
    EXPECT(h.slots.player(1) == 2);

    Host busy;  // player 1 pressing another button at the same moment is no copy's
    busy.connect({{1}, {2}});
    busy.tap(1);
    busy.pad(1).buttons = kA;
    busy.run(10);
    busy.pad(2).buttons = kB;
    busy.run(80);
    EXPECT(busy.slots.player(1) == 2);
}

void removed() {  // a player's controller gone frees its player; the others keep theirs
    Host h;
    h.connect({{1}, {2}, {3}});
    h.tap(1);
    h.tap(2);
    h.pads.erase(h.pads.begin());
    h.run(10);
    EXPECT(h.slots.player(0) == 0 && h.slots.player(1) == 2);
    h.tap(3);
    EXPECT(h.slots.player(0) == 3 && h.slots.player(1) == 2);
    h.pads.erase(h.pads.begin());  // 2 gone; 4 joins as player 2 and is gone while its press that joined is held
    h.pads.push_back({4});
    h.run(10);
    h.pad(4).buttons = kA;
    h.run(80);
    EXPECT(h.slots.player(1) == 4 && h.slots.withheld(1));
    h.pads.erase(h.pads.begin() + 1);
    h.run(10);
    EXPECT(h.slots.player(0) == 3 && h.slots.player(1) == 0 && !h.slots.withheld(1));
}

void full() {  // a fifth one waits for a free player
    Host h;
    h.connect({{1}, {2}, {3}, {4}, {5}});
    for (uint32_t id = 1; id <= 5; id++) h.tap(id);
    EXPECT(h.slots.slot(5) == -1);
    h.pads.erase(h.pads.begin() + 1);
    h.run(10);
    h.tap(5);
    EXPECT(h.slots.player(1) == 5);
}

}  // namespace

int main() {
    joins_on_a_press();
    held_when_it_connects();
    players_in_order();
    copies();
    removed();
    full();
    if (!g_failed) std::printf("pad_choice_test: ok\n");
    return g_failed != 0;
}
