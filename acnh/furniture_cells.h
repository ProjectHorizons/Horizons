// Which cells the game has to look at for furniture (furniture_cells.cpp)
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>

#include <nx/cpu.h>
#include <nx/guest.h>

#include "acnh_types.h"

namespace acnh {

// The ground's item at a cell as the game reads it, null where there is none
inline const FieldItem* ground_item(const FieldItemMgr& mgr, uint32_t map, int32_t x, int32_t z) {
    const FieldItems* field = map ? mgr.others[map < std::size(mgr.others) ? map : 0] : mgr.field;
    if (!field || !field->ptr_60[0]) return nullptr;
    const GridArea& area = field->area;
    if (x < area.min.x || x > area.max.x || z < area.min.z || z > area.max.z) return nullptr;

    const FieldItemLayer* layer = field->layers[0].layer;
    if (!layer) return nullptr;
    const auto& cells = layer->buffers[layer->in_use < std::size(layer->buffers) ? layer->in_use : 0];
    const auto& [_, from_x, from_z] = cells.origin;
    const auto last = [](int32_t from, int32_t size) { return int32_t(uint32_t(from) + uint32_t(size) - 1); };
    if (x < from_x || x > last(from_x, cells.width) || z < from_z || z > last(from_z, cells.depth)) return nullptr;
    const uint32_t index = uint32_t(x - from_x) * uint32_t(cells.depth) + uint32_t(z - from_z);
    return index < cells.count ? cells.items + int32_t(index) : nullptr;
}

// No furniture for certain: an item without a row in the table. A wrapped one is the paper's: left to the game.
inline bool no_furniture(FieldItem item, const bcsv::KeyedTable& rows) {
    if (item.flags & kItemWrapped) return false;
    const uint32_t index = uint32_t(item.id) - rows.min_key;
    return index >= rows.rows_by_key.count || !rows.rows_by_key.data[index];
}

// Whether the search looks at a cell: one in what the camera sees of the ground, narrower towards it, or in a rectangle
inline bool searched(const OutdoorFurnitureManager& m, int32_t x, int32_t z) {
    const GridArea& view = m.view.area;
    if (x >= view.min.x && x <= view.max.x && z >= view.min.z && z <= view.max.z) {
        if (m.view.slope == 0.0f) return true;
        const float cut = m.view.slope * float(int32_t(uint32_t(z) - uint32_t(view.min.z)));
        const auto n = uint32_t(nx::fcvt_sat<int32_t>(std::trunc(cut)));
        if (int32_t(n) < 1) return true;
        if (int32_t(uint32_t(view.min.x) + n) <= x && int32_t(uint32_t(view.max.x) - n) >= x) return true;
    }
    const GridArea& around = m.around;
    return m.around_off != 1 && x >= around.min.x && x <= around.max.x && z >= around.min.z && z <= around.max.z;
}

// From the cell the search is at, moves it to the first that may hold furniture and returns that one's item. Null: none
// is left, and the search is at its last cell; `skipped` is an item it finds no furniture in.
inline const FieldItem* next_furniture(FurnitureSearch& search, const FieldItemMgr& mgr, const bcsv::KeyedTable& rows,
                                       const FieldItem& none, FieldItem& skipped) {
    const auto& m = *nx::as<OutdoorFurnitureManager>(reinterpret_cast<uint64_t>(search.min) -
                                                     offsetof(OutdoorFurnitureManager, cells.min));
    const int32_t end_z = int32_t(uint32_t(m.cells.min.z) - 1);
    int32_t x = search.at.x, z = search.at.z;
    for (bool look = true;; look = searched(m, x, z)) {
        if (look) {
            const FieldItem* item = ground_item(mgr, search.map, x, z);
            if (!item) item = &none;
            const FieldItem now = *item;
            search.at.x = x, search.at.z = z;
            if (!no_furniture(now, rows)) return item;
            skipped = now;
        }
        int32_t next_x = int32_t(uint32_t(x) - 1), next_z = z;
        if (x <= m.cells.min.x) next_x = m.cells.max.x, next_z = int32_t(uint32_t(z) - 1);
        if (next_x == m.cells.max.x && next_z == end_z) break;
        x = next_x, z = next_z;
    }
    search.at.x = x, search.at.z = z;
    return nullptr;
}

// Calls `found` for the items in an area of the layer's copy that may be furniture, in no order the game has
template <typename Found>
void each_furniture(const FieldItemLayer& layer, const GridArea& area, const bcsv::KeyedTable& rows,
                    const FieldItem& none, Found found) {
    const auto& cells = layer.copy;
    const auto& hidden = layer.hidden;
    const auto inside = [](int32_t at, int32_t size) { return at < 0 ? 0 : std::min(at, size - 1); };
    const auto [x0, x1] = std::minmax({inside(area.min.x - layer.origin_x, cells.width),
                                       inside(area.max.x - layer.origin_x, cells.width)});
    const auto [z0, z1] = std::minmax({inside(area.min.z - layer.origin_z, cells.depth),
                                       inside(area.max.z - layer.origin_z, cells.depth)});
    for (int32_t x = x0; x <= x1; x++)
        for (int32_t z = z0; z <= z1; z++) {
            const uint32_t at = uint32_t(z) + uint32_t(x) * uint32_t(cells.depth);
            FieldItem item = cells.items[at < cells.count ? at : 0];
            if (hidden.bits && uint32_t(x) < hidden.width && uint32_t(z) < hidden.depth) {
                const int32_t bit = int32_t(uint32_t(x) + uint32_t(z) * hidden.width);
                if (bit >= 0 && bit < hidden.count && (hidden.bits[bit / 32] >> bit % 32 & 1)) item = none;
            }
            if (!no_furniture(item, rows)) found(item);
        }
}

}  // namespace acnh
