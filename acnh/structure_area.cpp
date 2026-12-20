// The ground a building stands on (main+298f7b0: a record of the map's building list to its area in cells), kept once
// worked out. The daily update (GrowUp, before the title and as the island loads) and the field's own load ask it for
// every cell of the map (main+1575460: is this cell the plaza's), and the game reads the building's model information
// anew each time: two thirds of the update's 1.8 s here. Which model it is can depend on the save (a building's level),
// but not its size, all the area takes from it: a building's models have the same one (their _pbc files).
//
// The same question (main+1575460) first goes through the building list for the plaza's record, a lock taken and given
// back for each record: the record it was last found in is looked at first, the list gone through when it is not there.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <tuple>

#include <nx/guest.h>
#include <nx/runtime.h>

#include "mods/mods.h"

namespace nx {

namespace {

constexpr uint64_t kStructureArea = 0x298f7b0;  // void (const Structure*, Area*)
constexpr uint64_t kStructureAt = 0x1260490;    // Structure (const list*, int index): the result at x8
constexpr uint64_t kPlazaSearch = 0x1575750;    // where main+1575460's search, from index 0 on, calls it from
constexpr uint64_t kPlazaKind = 0x5536e70;      // int32, Structure::kind of the plaza
uint64_t g_main = 0;

struct Structure {
    uint8_t _unk_0[8];
    uint8_t flags;  // bit 0: variation is not one (and main+2959c68 passes the record over)
    int32_t kind;   // 0: none
    uint8_t _unk_10[8];
    int32_t x, z;
    int32_t rotation;    // quarter turns
    uint16_t variation;  // read for kinds 0x1a and 0x1b
};
static_assert(offsetof(Structure, kind) == 0xc && offsetof(Structure, x) == 0x18 && offsetof(Structure, z) == 0x1c);
static_assert(offsetof(Structure, rotation) == 0x20 && offsetof(Structure, variation) == 0x24);

struct Cell {
    int32_t x, z;
    bool operator==(const Cell&) const = default;
};
struct Area {
    uint8_t _unk_0[0x10];
    Cell min;
    uint8_t _unk_18[8];
    Cell max;
};
static_assert(offsetof(Area, min) == 0x10 && offsetof(Area, max) == 0x20);

void structure_area(CPU& c, uint64_t address, Fn fn, int) {
    const auto* s = as<Structure>(c.x[0]);
    auto* out = as<Area>(c.x[1]);
    if (!out || !s->kind) return call_past_detour(c, address, fn);

    static std::mutex lock;
    static std::map<std::tuple<int32_t, int32_t, int32_t, int32_t, uint8_t, uint16_t>, std::pair<Cell, Cell>> known;
    const std::tuple key{s->kind, s->x, s->z, s->rotation, uint8_t(s->flags & 1), s->variation};
    {
        std::lock_guard lk(lock);
        if (auto it = known.find(key); it != known.end()) {
            out->min = it->second.first, out->max = it->second.second;
            return;
        }
    }
    // The game leaves the area as it was when the building has no model information (yet): not kept
    constexpr Cell kNone{INT32_MIN, INT32_MIN};
    const Cell min = out->min, max = out->max;
    out->min = out->max = kNone;
    call_past_detour(c, address, fn);
    if (out->min == kNone && out->max == kNone) {
        out->min = min, out->max = max;
        return;
    }
    std::lock_guard lk(lock);
    if (known.size() >= 4096) known.clear();  // a building carried around in the island designer
    known[key] = {out->min, out->max};
}

void structure_at(CPU& c, uint64_t address, Fn fn, int) {
    if (c.x[30] != g_main + kPlazaSearch) return call_past_detour(c, address, fn);
    static std::atomic<uint32_t> last{0};
    const uint64_t out = c.x[8], list = c.x[0];
    const uint32_t index = uint32_t(c.x[1]), guess = last.load(std::memory_order_relaxed);
    // main+2959c68, the search's test
    auto plaza = [&] {
        const auto* s = as<Structure>(out);
        return !(s->flags & 1) && s->kind == *as<int32_t>(g_main + kPlazaKind);
    };
    if (index == 0 && guess) {
        c.x[1] = guess;
        call_past_detour(c, address, fn);
        if (plaza()) return;
        c.x[8] = out, c.x[0] = list, c.x[1] = index, c.x[30] = g_main + kPlazaSearch;
    }
    call_past_detour(c, address, fn);
    if (plaza()) last.store(index, std::memory_order_relaxed);
}

}  // namespace

void structure_area_install(uint64_t main) {  // game.cpp, on 3.0.3
    g_main = main;
    if (!set_detour(main + kStructureAt, structure_at, 0) || !set_detour(main + kStructureArea, structure_area, 0))
        log("acnh: the buildings' list or areas can't be hooked: the daily update takes longer");
}

}  // namespace nx
