// What the replay keeps from submit to submit (runtime/src/nvn/replay/nvn_change_table.h) against a fresh look at each submit's
// mark, through random changes before, between and during submits. Exit code 0: a kept answer is always the fresh one.
#include <algorithm>
#include <cstdio>
#include <map>
#include <random>
#include <utility>
#include <vector>

#include "nvn/replay/nvn_change_table.h"

using nx::nvn::ChangeTable;

namespace {

uint64_t epoch = 1;
ChangeTable table;

// A pool slot or an object as nvn_incarnation.cpp answers for it: as of a mark where the change was recorded, the
// current one where it was not (a pool made anew) or where there was nothing at the mark.
struct Thing {
    uint64_t key = 0, now = 0;
    std::vector<std::pair<uint64_t, uint64_t>> before;  // epoch of a change, the value it replaced
    void change(uint64_t value, bool recorded) {
        if (recorded) before.push_back({++epoch, now});
        table.changed(key, epoch);
        now = value;
    }
    uint64_t at(uint64_t mark) const {
        for (auto& [e, value] : before)
            if (e > mark) return value ? value : now;
        return now;
    }
};

}  // namespace

int main() {
    std::mt19937 rng(1);
    auto below = [&](uint32_t n) { return uint32_t(rng() % n); };
    std::vector<Thing> things(300);
    for (uint32_t k = 0; k < things.size(); k++)
        things[k].key = k % 2 ? 0x7F0000100000 + k * 0x60ull : ChangeTable::slot_key(0x7F0000200000, k);
    struct Kept {
        uint64_t mark = 0, value[3] = {};
    };
    std::map<std::vector<uint32_t>, Kept> kept;  // by the three things an answer is made from
    uint64_t mark = 0, value = 0, held = 0, looked_up = 0;
    auto change = [&] { things[below(uint32_t(things.size()))].change(below(4) ? ++value : 0, below(8) != 0); };
    for (int submit = 0; submit < 20'000; submit++) {
        for (uint32_t n = below(4); n; n--) change();
        mark = std::max(mark, epoch - std::min<uint64_t>(below(6), epoch));  // the lists ended recording a while ago
        for (int k = 0; k < 60; k++) {
            if (!below(40)) change();  // the game goes on during the replay
            const uint32_t a = below(40);
            const std::vector<uint32_t> from{a, a * 3 + 50, a * 5 + 90};
            Kept fresh{mark};
            for (int j = 0; j < 3; j++) fresh.value[j] = things[from[j]].at(mark);
            Kept& old = kept[from];
            if (old.mark && std::all_of(from.begin(), from.end(), [&](uint32_t t) { return table.same_since(things[t].key, old.mark); })) {
                if (!std::equal(old.value, old.value + 3, fresh.value)) {
                    std::printf("FAIL submit %d: kept since mark %llu, now %llu\n", submit, (unsigned long long)old.mark, (unsigned long long)mark);
                    return 1;
                }
                held++;
            } else {
                old = fresh, looked_up++;
            }
        }
    }
    std::printf("%llu kept, %llu looked up\n", (unsigned long long)held, (unsigned long long)looked_up);
    return held > looked_up ? 0 : 1;
}
