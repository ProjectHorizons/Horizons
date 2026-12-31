// When the Android memory guard ends the game (memguard_android.cpp; tests/platform/memguard_rule_test.cpp).
#pragma once

#include <cstdint>

namespace nx::plat {

struct SystemMemory {
    uint64_t total = 0, available = 0, swap_total = 0, swap_free = 0;  // /proc/meminfo, one unit for all four
};

// The phone itself is nearly out: under 10% of its RAM available and under 10% of its swap free, from where Android's
// low-memory killer takes swap for used up (ro.lmk.swap_free_low_percentage on low-memory phones). Unread: true.
inline bool memory_short(const SystemMemory& m) {
    return m.available * 10 <= m.total && m.swap_free * 10 <= m.swap_total;
}

// `footprint`: resident and swapped memory, so a leak the phone swaps out still counts. The game's own use may pass
// the default limit (loading an island on a 3.5 GB phone does) while the phone has room; a limit set by hand is final.
inline bool memory_guard_stops(uint64_t footprint, uint64_t limit, bool set_by_hand, const SystemMemory& m) {
    return footprint > limit && (set_by_hand || memory_short(m));
}

}  // namespace nx::plat
