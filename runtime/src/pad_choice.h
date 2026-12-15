// Which controller holds each player on Windows (platform_sdl.cpp). No SDL calls here: tests/pad_choice_test.cpp.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace nx::plat {

// Controllers join as on Linux and macOS: the first to press a button becomes player 1, the next player 2, and each
// keeps its player while it stays connected. The press that joins is kept from the game until it is released.
//
// - Buttons already down when a controller connects do not count until they are pressed again.
// - One that gives no input (a receiver, an interface of the controller that stays silent) never joins.
// - Two that react to the same press, within kTogether of each other, are copies of one controller (the real one and
//   DS4Windows' virtual one, say): a press that one which holds a player, or one earlier in SDL's list, made too does
//   not join. A press of its own still does, so two players pressing at once lose only that press.
template <int kPlayers>
class PadSlots {
public:
    struct Pad {
        uint32_t id = 0;
        uint64_t buttons = 0;  // without the triggers: some rest half way
    };

    // Each sample: the open controllers in SDL's order.
    void update(const std::vector<Pad>& pads, uint64_t now_ms) {
        std::vector<Known> known;
        for (const Pad& p : pads) {
            const auto old = std::find_if(known_.begin(), known_.end(), [&](const Known& k) { return k.id == p.id; });
            Known k = old != known_.end() ? *old : Known{p.id, p.buttons};
            if (p.buttons & ~k.down) {
                k.pressed = now_ms, k.any = true;
                if (slot(p.id) < 0 && !k.waits) k.waits = true, k.since = now_ms;
            }
            k.down = p.buttons;
            known.push_back(k);
        }
        known_ = std::move(known);
        for (int s = 0; s < kPlayers; s++)
            if (slots_[s] && find(slots_[s]) == known_.end()) slots_[s] = 0, joining_[s] = false;
        for (auto k = known_.begin(); k != known_.end(); ++k) {
            if (!k->waits || now_ms - k->since <= kTogether) continue;
            k->waits = false;
            bool copy = false;
            for (auto o = known_.begin(); o != known_.end(); ++o)
                copy |= o != k && o->any && (slot(o->id) >= 0 || o < k) && o->pressed + kTogether >= k->since &&
                        o->pressed <= k->since + kTogether;
            const int s = slot(0);  // the first free player
            if (copy || s < 0) continue;
            slots_[s] = k->id, joining_[s] = true;
        }
        for (int s = 0; s < kPlayers; s++)
            if (joining_[s] && !find(slots_[s])->down) joining_[s] = false;
    }

    uint32_t player(int s) const { return slots_[s]; }  // the id holding player s + 1, 0: none
    bool withheld(int s) const { return joining_[s]; }   // the press that joined is still down
    int slot(uint32_t id) const {                       // the player id holds, -1: none
        const auto it = std::find(slots_, slots_ + kPlayers, id);
        return it != slots_ + kPlayers ? int(it - slots_) : -1;
    }

private:
    static constexpr uint64_t kTogether = 50;  // ms
    struct Known {
        uint32_t id = 0;
        uint64_t down = 0, pressed = 0;  // what is down, when something was last pressed
        bool any = false;                // something was pressed
        bool waits = false;              // a press at `since` that may join, once kTogether shows it is no copy's
        uint64_t since = 0;
    };

    typename std::vector<Known>::iterator find(uint32_t id) {
        return std::find_if(known_.begin(), known_.end(), [&](const Known& k) { return k.id == id; });
    }

    std::vector<Known> known_;
    uint32_t slots_[kPlayers] = {};
    bool joining_[kPlayers] = {};
};

}  // namespace nx::plat
