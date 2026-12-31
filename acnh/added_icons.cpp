// Icons that mods add to ItemUnitIcon (on the ground) and ItemMenuIcon (in menus): the game only knows the labels
// compiled into it, so added rows get an index after its own.
#include <cstdint>
#include <iterator>
#include <vector>

#include <nx/guest.h>
#include <nx/runtime.h>

#include "acnh_types.h"
#include "added_icons.h"
#include "game_call.h"
#include "mods/mods.h"
#include "mods/nookkit.h"

namespace nx {

namespace {

constexpr uint64_t kUnitIconSetupRows = 0x199c360;
constexpr uint64_t kMenuIconSetupRows = 0x199a8a0;
constexpr uint64_t kGetUnitIconIndex = 0x19f93e8;    // u16(const acnh::ItemAccessor*)
constexpr uint64_t kGetMenuIconIndex = 0x19f43a0;    // u16(const acnh::ItemAccessor*)
constexpr uint64_t kRequestFieldModels = 0x11365e0;  // (ActorMultiResArrayLook*, s8), 0: with icons
constexpr uint64_t kRequestModel = 0x657850;         // (ActorMultiResArrayLook*, const sead::SafeString&, 1)

constexpr int kPlacesForSoil = 1;  // the game requests PltVgtSoil after the icons

struct Kind {
    const char* table;
    const char* model_column;
    uint32_t item_column;
    uint64_t setup_rows;
    uint64_t get_index;
    std::vector<added_icons::Icon> icons = {};
} g_kinds[] = {
    {"ItemUnitIcon", "ResName string64", zip::crc32("ItemUnitIcon.hshCstringRef"), kUnitIconSetupRows, kGetUnitIconIndex},
    {"ItemMenuIcon", "ResName string32", zip::crc32("ItemMenu.hshCstringRef"), kMenuIconSetupRows, kGetMenuIconIndex},
};
const Kind& g_unit = g_kinds[0];

uint64_t g_main;

void setup_rows(CPU& c, uint64_t address, Fn original, int slot) {
    Kind& kind = g_kinds[slot];
    auto* table = as<bcsv::Table>(c.x[0]);
    call_past_detour(c, address, original);
    kind.icons = added_icons::index_added_rows(*table, kind.table, kind.model_column);
}

void get_icon_index(CPU& c, uint64_t address, Fn original, int slot) {
    const Kind& kind = g_kinds[slot];
    const auto* item = as<acnh::ItemAccessor>(c.x[0]);
    if (const auto* icon = added_icons::find_item_icon(kind.icons, item->row, kind.item_column)) c.x[0] = icon->index;
    else call_past_detour(c, address, original);
}

void request_field_models(CPU& c, uint64_t address, Fn original, int) {
    auto* look = as<acnh::ActorMultiResArrayLook>(c.x[0]);
    const bool with_icons = int8_t(c.x[1]) == 0;
    call_past_detour(c, address, original);
    if (!with_icons) return;

    for (const added_icons::Icon& icon : g_unit.icons) {
        if (look->requests.count >= look->requests.capacity - kPlacesForSoil) {
            log("added icons: no room for the model %s and those after it (%d at most)", icon.model, look->requests.capacity);
            return;
        }
        const sead::SafeString name = safe_string(g_main, icon.model);
        guest_call(c, g_main + kRequestModel, {uint64_t(look), uint64_t(&name), 1});
    }
}

}  // namespace

void added_icons_install(uint64_t main) {
    if (romfs_mod_roots().empty()) return;

    g_main = main;
    bool ok = set_detour(main + kRequestFieldModels, request_field_models, 0);
    for (int slot = 0; slot < int(std::size(g_kinds)); slot++)
        ok = set_detour(main + g_kinds[slot].setup_rows, setup_rows, slot) &&
             set_detour(main + g_kinds[slot].get_index, get_icon_index, slot) && ok;
    if (!ok) log("added icons: a function of main is missing: the icons mods add may not show");
}

}  // namespace nx
