// In every update the game asks each cell of the ground whether it holds furniture, and nearly none does: those are
// passed over here, and the same furniture is found. NX_FURNITURE_CELLS=0: the game's way.
#include <cstdint>
#include <cstdlib>

#include <nx/guest.h>
#include <nx/runtime.h>

#include "furniture_cells.h"
#include "mods/mods.h"

namespace nx {

namespace {

constexpr uint64_t kItemAt = 0x195010c;  // (map, layer, cell): the item there
constexpr uint64_t kSearchReads = 0x13a31e0;  // where the search has the first layer's item from it
constexpr uint64_t kGoOver = 0x11e6150;  // (layer, action, area): the action on the item of each cell
constexpr uint64_t kAddWeight = 0x13a1428;  // the action (itself, item) that weighs furniture; anything else weighs 0
constexpr uint64_t kCopyLayer = 0x11e4b00;  // (layer, cells): false when the sizes differ
constexpr uint64_t kAsked[] = {0x194f798, 0x267e294, 0x267d6c4, kAddWeight};  // what they ask of a cell, besides
constexpr uint64_t kFieldItemMgr = 0x509d040;
constexpr uint64_t kItemTables = 0x52274a0;
constexpr uint64_t kNoItem = 0x5486008;

uint64_t g_main;

// Null while there are no tables, or when a mod may want to see every cell
const bcsv::KeyedTable* item_rows() {
    for (uint64_t asked : kAsked)
        if (has_detour(g_main + asked)) return nullptr;
    const auto* tables = *as<const acnh::ItemTables*>(g_main + kItemTables);
    return tables ? tables->items : nullptr;
}

void item_at(CPU& c, uint64_t address, Fn original, int) {
    const bool searches = c.x[30] == g_main + kSearchReads;
    const auto* rows = searches ? item_rows() : nullptr;
    if (!rows) return call_past_detour(c, address, original);

    static thread_local acnh::FieldItem skipped;
    auto& search = *as<acnh::FurnitureSearch>(c.x[2] - offsetof(acnh::FurnitureSearch, at));
    const auto* item = acnh::next_furniture(search, **as<const acnh::FieldItemMgr*>(g_main + kFieldItemMgr), *rows,
                                            *as<acnh::FieldItem>(g_main + kNoItem), skipped);
    c.x[0] = reinterpret_cast<uint64_t>(item ? item : &skipped);
}

void go_over(CPU& c, uint64_t address, Fn original, int) {
    const uint64_t action = c.x[1];
    const bool weighs = **as<const uint64_t*>(action) == g_main + kAddWeight;
    const auto* rows = weighs ? item_rows() : nullptr;
    if (!rows) return call_past_detour(c, address, original);

    auto& layer = *as<acnh::FieldItemLayer>(c.x[0]);
    const acnh::GridArea area = *as<acnh::GridArea>(c.x[2]);
    const auto ask = [&](uint64_t fn, void* self, void* argument = nullptr) {
        c.x[0] = reinterpret_cast<uint64_t>(self), c.x[1] = reinterpret_cast<uint64_t>(argument);
        call(c, fn);
        return c.x[0];
    };
    if (!(ask(layer.save[2], &layer.save) & 1) || !ask(layer.save[0], &layer.save)) return;
    if (!(ask(g_main + kCopyLayer, &layer, &layer.copy) & 1)) return;
    acnh::each_furniture(layer, area, *rows, *as<acnh::FieldItem>(g_main + kNoItem), [&](acnh::FieldItem item) {
        ask(g_main + kAddWeight, as<void>(action), &item);
    });
}

}  // namespace

void furniture_cells_install(uint64_t main) {  // game.cpp, 3.0.3 only
    if (const char* e = std::getenv("NX_FURNITURE_CELLS"); e && *e == '0') return;
    g_main = main;
    if (!set_detour(main + kItemAt, item_at, 0) || !set_detour(main + kGoOver, go_over, 0))
        log("acnh: the search for furniture stays the game's");
}

}  // namespace nx
