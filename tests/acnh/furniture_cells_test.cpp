// next_furniture and each_furniture find what the game's own loops do, the first in their order.
#include <cstdio>
#include <memory>
#include <random>
#include <vector>

#include "furniture_cells.h"

using namespace acnh;

namespace {

constexpr int kWidth = 24, kDepth = 20;
constexpr uint16_t kNone = 0xfffe, kFirstId = 100;

struct World {
    std::vector<FieldItem> items = std::vector<FieldItem>(kWidth * kDepth);
    std::vector<const uint8_t*> rows = std::vector<const uint8_t*>(50);
    FieldItemLayer layer{};
    FieldItems field{};
    FieldItemMgr mgr{};
    bcsv::KeyedTable table{};
    std::unique_ptr<OutdoorFurnitureManager> manager = std::make_unique<OutdoorFurnitureManager>();
    FieldItem none{kNone, 0, 0, 0};
};

struct Found {
    int32_t x, z;
    const FieldItem* item;
    bool operator==(const Found&) const = default;
};

bool in(const GridArea& a, int32_t x, int32_t z) {
    return x >= a.min.x && x <= a.max.x && z >= a.min.z && z <= a.max.z;
}

bool looks_at(const OutdoorFurnitureManager& m, int32_t x, int32_t z) {
    const GridArea& v = m.view.area;
    if (in(v, x, z)) {
        const float cut = m.view.slope * float(z - v.min.z);  // small here: no saturation to follow
        const int n = m.view.slope == 0 || cut != cut ? 0 : int(cut);
        if (n < 1 || (x >= v.min.x + n && x <= v.max.x - n)) return true;
    }
    return m.around_off != 1 && in(m.around, x, z);
}

// Cell by cell; with `ahead` its question about one goes through next_furniture
std::vector<Found> search(const World& w, bool ahead) {
    std::vector<Found> found;
    const auto& cells = w.manager->cells;
    FurnitureSearch s{&cells.min, &cells.max, {nullptr, cells.max.x, cells.max.z}, nullptr, 0};
    FieldItem skipped;
    while (s.at.x != cells.max.x || s.at.z != cells.min.z - 1) {
        if (looks_at(*w.manager, s.at.x, s.at.z)) {
            const FieldItem* item = &w.none;
            if (ahead) {
                item = next_furniture(s, w.mgr, w.table, w.none, skipped);
                if (!item) item = &skipped;
            } else if (s.at.x >= 0 && s.at.x < kWidth && s.at.z >= 0 && s.at.z < kDepth) {
                item = &w.items[s.at.x * kDepth + s.at.z];
            }
            const int row = item->id - kFirstId;
            if (item->flags & 3 || (row >= 0 && row < int(w.rows.size()) && w.rows[row]))
                found.push_back({s.at.x, s.at.z, item});
        }
        if (s.at.x > s.min->x) s.at.x--;
        else s.at.x = s.max->x, s.at.z--;
    }
    return found;
}

// What the weighing adds up over an area: here the ids, which are 0 where it finds no furniture
uint64_t weigh(const World& w, const GridArea& area, bool ours) {
    uint64_t sum = 0;
    const auto weight = [&](FieldItem item) {
        const int row = item.id - kFirstId;
        return item.flags & 3 || (row >= 0 && row < int(w.rows.size()) && w.rows[row]) ? item.id + 1000 * item.flags : 0;
    };
    if (ours) {
        each_furniture(w.layer, area, w.table, w.none, [&](FieldItem item) { sum += weight(item); });
        return sum;
    }
    const auto inside = [](int at, int size) { return at < 0 ? 0 : at < size - 1 ? at : size - 1; };
    const int from_x = inside(area.min.x - w.layer.origin_x, kWidth), to_x = inside(area.max.x - w.layer.origin_x, kWidth);
    const int from_z = inside(area.min.z - w.layer.origin_z, kDepth), to_z = inside(area.max.z - w.layer.origin_z, kDepth);
    const auto& h = w.layer.hidden;
    for (int z = from_z; z <= to_z; z++)
        for (int x = from_x; x <= to_x; x++) {
            const int bit = int(h.width) * z + x;
            const bool hidden = h.bits && x < int(h.width) && z < int(h.depth) && bit < h.count &&
                                (h.bits[bit >> 5] >> (bit & 31) & 1);
            sum += weight(hidden ? w.none : w.items[x * kDepth + z]);
        }
    return sum;
}

}  // namespace

int main() {
    std::mt19937 random(1);
    auto pick = [&](int from, int to) { return from + int(random() % unsigned(to - from + 1)); };
    static const uint8_t row = 0;
    size_t total = 0;
    for (int round = 0; round < 5000; round++) {
        World w;
        const int one_in = pick(1, 40);
        for (auto& i : w.items) {
            i.id = pick(1, one_in) == 1 ? uint16_t(pick(kFirstId - 5, kFirstId + 60)) : kNone;
            i.flags = pick(1, 50) == 1 ? uint8_t(pick(0, 255)) : 0;
        }
        for (auto& r : w.rows) r = pick(0, 2) ? &row : nullptr;
        w.table.rows_by_key = {uint32_t(w.rows.size()), w.rows.data()};
        w.table.min_key = kFirstId;
        w.layer.in_use = uint32_t(pick(0, 2));
        w.layer.buffers[w.layer.in_use == 1] = {{}, kWidth, kDepth, uint32_t(w.items.size()), w.items.data(), {}};
        w.field.area.max = {nullptr, kWidth - 1, kDepth - 1};
        w.field.ptr_60[0] = &row;
        w.field.layers[0].layer = &w.layer;
        w.mgr.field = &w.field;

        auto area = [&](GridArea& a) {
            a.min.x = pick(-4, kWidth), a.min.z = pick(-4, kDepth);
            a.max.x = a.min.x + pick(0, kWidth), a.max.z = a.min.z + pick(0, kDepth);
        };
        area(w.manager->cells), area(w.manager->view.area), area(w.manager->around);
        w.manager->view.slope = pick(0, 3) ? float(pick(-20, 40)) / 16 : 0;
        w.manager->around_off = pick(0, 1);

        GridArea room;
        area(room);
        w.layer.origin_x = pick(-2, 2), w.layer.origin_z = pick(-2, 2);
        w.layer.copy = {{}, kWidth, kDepth, uint32_t(w.items.size()), w.items.data(), {}};
        std::vector<uint32_t> bits((kWidth * kDepth + 31) / 32);
        for (auto& b : bits) b = pick(0, 1) ? random() : 0;
        w.layer.hidden = {pick(0, 1) ? bits.data() : nullptr, pick(0, kWidth * kDepth), {}, uint32_t(pick(0, kWidth)),
                          uint32_t(pick(0, kDepth))};

        const auto game = search(w, false);
        const uint64_t weight = weigh(w, room, false);
        total += game.size() + (weight != 0);
        if (search(w, true) == game && weigh(w, room, true) == weight) continue;
        std::printf("FAIL: round %d\n", round);
        return 1;
    }
    std::printf("the same %zu items\n", total);
    return total ? 0 : 1;
}
