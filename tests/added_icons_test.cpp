// The icons mods add (acnh/added_icons.h). Exit 0 when all pass.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "added_icons.h"

using namespace nx::added_icons;

static int g_failed = 0, g_logged = 0;

namespace nx {
void log(const char*, ...) { g_logged++; }
}  // namespace nx

static void check(bool ok, const char* what) {
    if (ok) return;
    std::printf("FAIL %s\n", what);
    g_failed++;
}

struct Row {
    std::string label, model;
};

// A table as setupRows leaves it, with only the first `known` rows in place
struct Fixture {
    std::vector<uint8_t> file, enabled;
    std::vector<const uint8_t*> rows;
    std::vector<uint16_t> positions;
    sead::DirectResource loaded{};
    bcsv::Table table{};

    Fixture(const std::vector<Row>& in, int known) {
        constexpr uint32_t kRow = 4 + 32 + 64, kColumns = 2, kRows = 0x1c + kColumns * 8;
        file.resize(kRows + in.size() * kRow);
        const bcsv::Header h = {uint32_t(in.size()), kRow, kColumns, true, 0};
        const bcsv::Column c[] = {{nx::zip::crc32("Label string32"), 4}, {nx::zip::crc32("ResName string64"), 36}};
        std::memcpy(file.data(), &h, sizeof h);
        std::memcpy(file.data() + 0x1c, c, sizeof c);
        for (uint32_t k = 0; k < in.size(); k++) {
            const uint32_t at = kRows + k * kRow;
            std::memcpy(&file[at], &at, 4);
            std::memcpy(&file[at + 4], in[k].label.data(), in[k].label.size());
            std::memcpy(&file[at + 36], in[k].model.data(), in[k].model.size());
        }
        loaded.raw_data = file.data();
        enabled.assign(in.size(), 1);
        rows.assign(in.size(), nullptr);
        positions.assign(in.size(), bcsv::kNotOrdered);
        for (int k = 0; k < known; k++) rows[k] = header().row(k), positions[k] = uint16_t(k);
        table.resource = &loaded;
        table.row_enabled = {uint32_t(in.size()), enabled.data()};
        table.ordered_rows = {uint32_t(in.size()), rows.data()};
        table.ordered_count = known;
        table.row_to_ordered = {uint32_t(in.size()), positions.data()};
    }

    const bcsv::Header& header() const { return *reinterpret_cast<const bcsv::Header*>(file.data()); }
    std::vector<Icon> add() { return index_added_rows(table, "Test", "ResName string64"); }
};

static void rows() {
    Fixture none({{"Leaf", "UnitIconLeaf"}}, 1);
    check(none.add().empty() && none.table.ordered_count == 1, "the game's own table stays as it is");

    Fixture f({{"Leaf", "UnitIconLeaf"}, {"Mine", "UnitIconMine"}, {"Other", "UnitIconLeaf"}}, 1);
    const auto icons = f.add();
    check(icons.size() == 2 && f.table.ordered_count == 3, "each added row is counted");
    check(icons[0].index == 1 && icons[1].index == 2, "after the game's own");
    check(icons[0].label == nx::zip::crc32("Mine") && std::string(icons[0].model) == "UnitIconMine", "label and model");
    check(f.rows[2] == f.header().row(2) && f.positions[2] == 2, "the table finds the row by its index");

    Fixture off({{"Leaf", "UnitIconLeaf"}, {"Mine", "UnitIconMine"}}, 1);
    off.enabled[1] = 0;
    check(off.add().empty(), "a row the game turned off stays off");

    Fixture unloaded({{"Mine", "UnitIconMine"}}, 0);
    check(unloaded.add().empty(), "a table that is not set up is left alone");
}

static void bad_rows() {
    const std::string long_name(32, 'x');
    Fixture f({{"Leaf", "UnitIconLeaf"}, {"", "A"}, {"NoModel", ""}, {"Long", long_name}, {long_name, "A"}, {"Mine", "A"},
               {"Mine", "B"}, {"Last", std::string(31, 'x')}}, 1);
    g_logged = 0;
    const auto icons = f.add();
    check(icons.size() == 2 && f.table.ordered_count == 3, "a bad row does not take the good ones with it");
    check(std::string(icons[0].model) == "A" && icons[1].index == 2, "of two rows with one label the first counts");
    check(g_logged == 5 + 1, "each row left out is logged");

    Fixture full({{"Leaf", "A"}, {"Mine", "B"}}, 1);
    full.table.ordered_rows.count = 1;
    check(full.add().empty() && full.table.ordered_count == 1, "never past the end of the game's buffer");
}

static void items() {
    Fixture icons_table({{"Leaf", "A"}, {"Mine", "B"}}, 1);
    const auto icons = icons_table.add();

    // The item table's "Label" bytes hold the CRC32 of an icon's label
    auto name = [](const char* label) {
        const uint32_t hash = nx::zip::crc32(label);
        return std::string(reinterpret_cast<const char*>(&hash), 4);
    };
    Fixture item_table({{name("Mine"), ""}, {name("Leaf"), ""}}, 2);
    const uint32_t column = nx::zip::crc32("Label string32");
    const Icon* mine = find_item_icon(icons, item_table.rows[0], column);
    check(mine && mine->index == 1, "an item that names an added icon");
    check(!find_item_icon(icons, item_table.rows[1], column), "an item with one of the game's icons is the game's to answer");
    check(!find_item_icon(icons, nullptr, column), "no item");
    check(!find_item_icon(icons, item_table.rows[0], 0x1234), "a table without the column");

    // With offset 0 this row would read as a table whose one column is the icon's
    auto bytes = [](uint32_t value) { return std::string(reinterpret_cast<const char*>(&value), 4); };
    Fixture no_offset({{name("Mine") + bytes(1) + bytes(column) + bytes(4), ""}}, 1);
    std::memset(const_cast<uint8_t*>(no_offset.rows[0]), 0, 4);
    check(!find_item_icon(icons, no_offset.rows[0], column), "a row that does not say which table it is in");
}

int main() {
    rows();
    bad_rows();
    items();
    if (!g_failed) std::printf("added_icons_test: all passed\n");
    return g_failed ? 1 : 0;
}
