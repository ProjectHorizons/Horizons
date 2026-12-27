// The pages of what is in the game folder: mods, saves and their backups, add-ons.
#include "pages.h"
#include "rows.h"

#include "mod_manager.h"
#include "prepare_job.h"
#include "save_lock.h"
#include "save_storage.h"
#include "saves.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <thread>

#include <SDL3/SDL.h>

namespace launcher {

std::vector<nx::save_profiles::ProfileInfo> g_save_profiles;
std::string g_save_profile_active;
bool g_profiles_notice = false;

namespace {

namespace mods = nx::mod_manager;
namespace profiles = nx::save_profiles;

std::vector<mods::ModInfo> g_mods;  // in game.mods' order; the bundled ones (managed) are not shown: a setting turns them on
std::string g_mod_id;               // the mod shown (ModOne)
std::string g_save_id;              // the save shown (SaveOne)
std::vector<std::string> g_backups;
nx::save_storage::Replaced g_replaced;  // the copies kept in user/replaced/

// saves.h's detection, on a thread of its own: mounted network drives can be slow
struct SaveScan {
    std::mutex lock;
    bool scanning = false, scanned = false;
    std::vector<nx::saves::Found> found;
} g_save_scan;

const float kButton = 260;  // design px: the buttons under a list

// The buttons under a list, side by side: 1 or 2 when one is pressed.
int two_buttons(const char* first, const char* second) {
    space(18);
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float w = std::min(std::max({S(kButton), button_width(first), button_width(second)}),
                             (ImGui::GetContentRegionAvail().x - gap) * 0.5f);
    const bool one = button(first, kOk, true, w);
    ImGui::SameLine();
    return button(second, kWhite, true, w) ? 2 : one ? 1 : 0;
}

// ---- mods -----------------------------------------------------------------------------------------------------

const std::string& mod_name(const mods::ModInfo& m) { return m.name.empty() ? m.id : m.name; }

mods::ModInfo* find_mod(const std::string& id) {
    const auto it = std::find_if(g_mods.begin(), g_mods.end(), [&](const auto& m) { return m.id == id; });
    return it == g_mods.end() ? nullptr : &*it;
}

void set_mod(const std::string& id, bool on) {
    std::string err;
    if (mods::set_enabled(g_build.data, id, on, &err)) {
        load_game_ini();
        if (g_page == Page::ModOne) refresh_mods();
        else if (mods::ModInfo* m = find_mod(id)) m->enabled = on;  // sorted when the page opens again: no row moves under the pointer
    } else {
        g_banner = trf("launcher.mods.toggle_failed", err);
    }
}

void switch_mod(const mods::ModInfo& m) {
    const std::string id = m.id;
    if (m.enabled || !m.has_luau) return set_mod(id, !m.enabled);
    ask({trf("launcher.mods.turn_on_ask", mod_name(m)), tr("launcher.mods.script_warn"), tr("launcher.mods.turn_on"),
         [id] { set_mod(id, true); }});
}

// The places in game.mods between the mod and its neighbour in the list, past the bundled ones between them.
int move_steps(const mods::ModInfo& mod, int way) {
    const int at = int(find_mod(mod.id) - g_mods.data());
    for (int k = at + way; mod.enabled && k >= 0 && k < int(g_mods.size()) && g_mods[size_t(k)].enabled; k += way)
        if (!g_mods[size_t(k)].managed) return k - at;
    return 0;
}

void move_mod(const std::string& id, int steps) {
    std::string err;
    for (int k = 0; k < std::abs(steps) && err.empty(); k++) mods::move_enabled(g_build.data, id, steps < 0 ? -1 : 1, &err);
    if (!err.empty()) g_banner = trf("launcher.mods.toggle_failed", err);
    load_game_ini();
    refresh_mods();
}

void save_game_settings() {
    if (!g_game_ini.save()) toast(tr("launcher.settings.save_failed"));
}

// A script's settings, as the game's own screen shows them (runtime/src/ui/settings.cpp page_mods)
void mod_setting(const mods::ModSetting& s) {
    if (s.kind == "heading") return section_line(s.name.c_str());
    ImGui::PushID(s.key.c_str());
    const char* info = s.info.empty() ? nullptr : s.info.c_str();
    const std::string now = g_game_ini.get(s.key, s.initial);
    if (s.kind == "toggle") {
        bool on = std::strtod(now.c_str(), nullptr) != 0;
        if (on_off_row(s.name.c_str(), info, &on)) g_game_ini.set(s.key, on ? "1" : "0"), save_game_settings();
    } else if (s.kind == "number") {
        // Counts steps, and shows the value they make
        const auto text_of = [](double value) {
            char text[32];
            std::snprintf(text, sizeof text, "%.10g", value);
            return std::string(text);
        };
        setting_line(s.name.c_str(), info, [&](float w, float h, bool) {
            const int last = int(std::lround((s.max - s.min) / s.step));
            int step = std::clamp(int(std::lround((std::strtod(now.c_str(), nullptr) - s.min) / s.step)), 0, last);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (h - ImGui::GetFrameHeight()) * 0.5f);
            if (nx::ui::hz_slider("##v", step, 0, last, [&](int k) { return text_of(s.min + k * s.step); }, w, true, g_scale))
                g_game_ini.set(s.key, text_of(std::min(s.min + step * s.step, s.max)));
            nav_item();
            if (ImGui::IsItemDeactivatedAfterEdit()) save_game_settings();
            return ImGui::IsItemFocused();
        });
    } else {
        Choices choices;
        for (const std::string& option : s.options) choices.emplace_back(option, option);
        choice_row(s.name.c_str(), info, now, choices,
                   [&](const std::string& v) { g_game_ini.set(s.key, v), save_game_settings(); });
    }
    ImGui::PopID();
}

// Its name, when nothing in the mod says one: the folder's.
void rename_row(const mods::ModInfo& mod) {
    static std::string of;
    static char name[128];
    if (of != mod.id) of = mod.id, std::snprintf(name, sizeof name, "%s", mod.id.c_str());
    bool renamed = false;
    setting_line(tr("launcher.mods.rename"), nullptr, [&](float w, float, bool) {
        ImGui::SetNextItemWidth(w);
        ImGui::InputText("##name", name, sizeof name);
        nav_item();
        renamed = ImGui::IsItemDeactivatedAfterEdit();
        return ImGui::IsItemFocused();
    });
    if (!renamed) return;
    std::string err, to;
    if (mods::rename_mod(g_build.data, mod.id, name, &to, &err)) {
        g_mod_id = to;
        load_game_ini();
        refresh_mods();
    } else {
        g_banner = trf("launcher.mods.rename_failed", err);
    }
}

void delete_mod(const std::string& id) {
    std::string err;
    if (mods::delete_mod(g_build.data, id, &err)) {
        load_game_ini();
        toast(tr("launcher.mods.deleted"));
        open_page(Page::Mods);
    } else {
        g_banner = trf("launcher.mods.delete_failed", err);
    }
}

}  // namespace

void refresh_mods() {
    g_mods.clear();
    if (*g_build_problem != 0) return;
    g_mods = mods::list_mods(g_build.data);
}

void import_mod_file(const std::string& path) {
    std::string err, id;
    bool had_exefs = false;
    if (!mods::import_mod(g_build.data, path, &id, &had_exefs, &err)) {
        g_banner = trf("launcher.mods.import_failed", err);
        return;
    }
    g_banner.clear();
    load_game_ini();
    refresh_mods();
    const mods::ModInfo* m = find_mod(id);
    toast(trf(had_exefs ? "launcher.mods.import_ok_exefs"
              : m && m->has_luau ? "launcher.mods.import_ok_script" : "launcher.mods.import_ok", m ? mod_name(*m) : id));
}

void page_mods() {
    page_title(tr("launcher.mods.title"));
    std::vector<mods::ModInfo> list = g_mods;  // a switch can change it while it is walked
    std::erase_if(list, [](const mods::ModInfo& m) { return m.managed; });
    if (list.empty()) words(tr("launcher.mods.empty"));
    const float room = S(82), sw = S(60);
    for (const mods::ModInfo& m : list) {
        ImGui::PushID(m.id.c_str());
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImDrawListSplitter split;  // the bar of the switch, under the row
        split.Split(dl, 2);
        split.SetCurrentChannel(dl, 1);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        if (row(mod_name(m).c_str(), nullptr, true, m.failed.empty() ? kInk : kDanger, nullptr, room)) {
            g_mod_id = m.id;
            open_page(Page::ModOne);
        }
        const ImVec2 next = ImGui::GetCursorScreenPos();
        const float h = next.y - at.y - ImGui::GetStyle().ItemSpacing.y - S(2);
        const ImVec2 p(at.x + w - sw, at.y);
        ImGui::SetCursorScreenPos(p);
        if (nav_card("##on", ImVec2(sw, h))) switch_mod(m);
        hover_anim();  // the pointing hand
        nx::ui::hz_switch(dl, p, ImVec2(p.x + sw, p.y + h), m.enabled, g_scale);
        if (nx::ui::hz_nav_driving() ? nav_focused() : ImGui::IsItemHovered()) {
            split.SetCurrentChannel(dl, 0);
            const float inset = S(26.67f);
            nx::ui::hz_focus_bar(dl, ImVec2(at.x - inset, at.y + S(2)), ImVec2(at.x + w + inset, at.y + h - S(2)), g_scale);
        }
        split.Merge(dl);
        ImGui::SetCursorScreenPos(ImVec2(at.x, next.y - ImGui::GetStyle().ItemSpacing.y));
        ImGui::Dummy(ImVec2(0, 0));
        ImGui::PopID();
    }
    // A folder and a file need a dialog each.
    const int pressed = two_buttons(tr("launcher.mods.import"), tr("launcher.mods.import_folder"));
    if (pressed) pick(pressed == 1 ? kPickModImportZip : kPickModImportFolder);
}

void page_mod() {
    const mods::ModInfo* found = find_mod(g_mod_id);
    if (!found) return open_page(Page::Mods);
    const mods::ModInfo mod = *found;  // what is pressed below can change the list
    page_title(mod_name(mod).c_str());
    if (!mod.about.empty()) words(mod.about.c_str());
    std::string made = mod.author;
    if (!mod.version.empty()) made += (made.empty() ? "" : " · ") + mod.version;
    if (!made.empty()) text_small(made.c_str());
    if (!mod.failed.empty()) words(trf("launcher.mods.failed", mod.failed).c_str(), kDanger);
    if (mod.has_exefs) words(tr("launcher.mods.exefs_warn"));
    space(6);
    bool on = mod.enabled;
    if (on_off_row(tr("launcher.mods.on"), nullptr, &on)) switch_mod(mod);
    for (const mods::ModSetting& s : mod.settings) mod_setting(s);
    space(12);
    if (!mod.settings.empty() && row(tr("launcher.mods.reset"), nullptr, false)) {
        for (const mods::ModSetting& s : mod.settings)
            if (s.kind != "heading") g_game_ini.set(s.key, s.initial);
        save_game_settings();
    }
    if (const int up = move_steps(mod, -1); up && row(tr("launcher.mods.up"), nullptr, false, kInk, tr("launcher.mods.order.desc")))
        return move_mod(mod.id, up);
    if (const int down = move_steps(mod, 1); down && row(tr("launcher.mods.down"), nullptr, false, kInk, tr("launcher.mods.order.desc")))
        return move_mod(mod.id, down);
    if (mod.name.empty()) rename_row(mod);
    if (row(tr("launcher.mods.open"), nullptr, false)) open_folder(mods::mod_folder(g_build.data, mod.id));
    if (!mod.url.empty() && row(tr("launcher.mods.page"), nullptr, false, kInk, mod.url.c_str())) SDL_OpenURL(mod.url.c_str());
    if (row(tr("launcher.mods.delete"), nullptr, false, kDanger))
        ask({trf("launcher.delete_ask", mod_name(mod)), tr("launcher.mods.delete_confirm"), tr("launcher.mods.delete"),
             [id = mod.id] { delete_mod(id); }, true});
}

// ---- saves ----------------------------------------------------------------------------------------------------

namespace {

std::string island_of(const profiles::ProfileInfo& p) {
    return p.has_save && !p.island_name.empty() ? p.island_name : tr("launcher.profiles.empty");
}

std::string save_folder(const std::string& id) {
    const std::string base = g_build.data + "/user/profiles/" + id, save = base + "/device_save";
    return is_dir(save) ? save : base;
}

void delete_save(const std::string& id) {
    std::string err;
    const bool gone = profiles::delete_profile(g_build.data, id, &err);
    if (gone && !g_profiles_notice) g_banner.clear();  // an older error; a notice about the islands stays
    refresh_save_profiles();
    if (!gone) {
        g_banner = trf("launcher.saves.delete_failed", err);
        return;
    }
    settings().set("launcher.save_profile", g_save_profile_active);
    settings().save();
    toast(tr("launcher.saves.deleted"));
    open_page(Page::Saves);
}

void new_save() {
    std::string err;
    const std::string id = profiles::create_empty_profile(g_build.data, &err);
    if (!id.empty()) return void(select_save_profile(id));
    refresh_save_profiles();
    g_banner = trf("launcher.profiles.switch_failed", err);
}

// A backup over the island in play (saves.h restore_backup). The game writes the save in place: not while it runs.
void restore_save_backup(const std::string& name) {
    nx::SaveLock lock;
    std::string err;
    bool changed = false;
    switch (lock.take(g_build.data, false, 500)) {
        case nx::SaveLock::Result::Busy: err = "a game or another launcher is using the saves: close it first"; break;
        case nx::SaveLock::Result::Failed: err = lock.error(); break;
        default: nx::saves::restore_backup(name, &err, &changed); break;
    }
    lock.release();  // before the list is read again, which takes it too (ensure_migrated)
    refresh_save_profiles();
    if (!err.empty()) {
        g_banner = trf("launcher.saves.restore_failed", err);
        return;
    }
    toast(tr("launcher.saves.restored"));
    g_save_id = g_save_profile_active;
    open_page(Page::SaveOne);
}

// "<island folder>/<YYYYmmdd-HHMMSS>[.auto]" (saves.h list_backups): the island's name without the hash after it, and
// the time.
std::string backup_island(const std::string& name) {
    const std::string folder = name.substr(0, name.find('/'));
    const size_t space = folder.rfind(' ');
    return space != std::string::npos && folder.size() - space == 9 ? folder.substr(0, space) : folder;
}
std::string backup_time(const std::string& name) {
    const std::string t = name.substr(name.find('/') + 1);
    if (t.size() < 15) return t;
    return t.substr(0, 4) + "-" + t.substr(4, 2) + "-" + t.substr(6, 2) + " " + t.substr(9, 2) + ":" + t.substr(11, 2);
}

void scan_saves() {
    std::lock_guard lk(g_save_scan.lock);
    if (g_save_scan.scanning) return;
    g_save_scan.scanning = true;  // again each time the page opens: a card put in, an emulator played since
    std::thread([] {
        std::vector<nx::saves::Found> found = nx::saves::detect_emulator_saves();
        std::lock_guard lk(g_save_scan.lock);
        g_save_scan.scanned = true, g_save_scan.found = std::move(found), g_save_scan.scanning = false;
    }).detach();
}

}  // namespace

// The profiles, and whose island is in play. The game folder knows (user/profiles/active.txt): launcher.save_profile
// only says what it was. Nothing here changes islands: that setting can be another game folder's, or an old one.
void refresh_save_profiles() {
    g_save_profiles.clear();
    g_save_profile_active.clear();
    if (*g_build_problem != 0) return;
    std::string err, own;
    if (!profiles::ensure_migrated(g_build.data, &err, &own)) {
        g_banner = trf("launcher.profiles.switch_failed", err);
        g_profiles_notice = true;
        return;
    }
    g_save_profiles = profiles::list_profiles(g_build.data);
    g_save_profile_active = profiles::read_active_id(g_build.data);
    if (!own.empty()) g_banner = trf("launcher.profiles.own", own), g_profiles_notice = true;
    if (!g_save_profile_active.empty() && settings().get("launcher.save_profile") != g_save_profile_active) {
        settings().set("launcher.save_profile", g_save_profile_active);
        settings().save();
    }
}

std::string island_in_play() {
    for (const profiles::ProfileInfo& p : g_save_profiles)
        if (p.id == g_save_profile_active) return island_of(p);
    return tr("launcher.profiles.empty");
}

bool select_save_profile(const std::string& id, bool start_empty) {
    if (id == g_save_profile_active) return true;
    std::string err;
    bool partial = false;
    if (!profiles::activate_profile(g_build.data, id, &err, {}, start_empty, &partial)) {
        refresh_save_profiles();  // what is in play now
        if (partial)
            ask({"", trf("launcher.saves.partial_confirm", id), tr("launcher.saves.start_new"),
                 [id] { select_save_profile(id, true); }});
        else
            g_banner = trf("launcher.profiles.switch_failed", err);
        return false;
    }
    g_profiles_notice = false;
    settings().set("launcher.save_profile", id);
    settings().save();
    g_save_profile_active = id;
    g_save_profiles = profiles::list_profiles(g_build.data);
    g_banner.clear();
    return true;
}

// Into a new profile, which becomes the island in play.
void import_new_save(const std::string& from) {
    namespace fs = std::filesystem;
    std::string err, folder = from;
    std::error_code ec;
    const std::string unpacked = g_build.data + "/user/import.unpacked";  // of a .zip
    const fs::path tmp = nx::save_storage::u8_path(unpacked);
    if (is_file(from)) {
        fs::remove_all(tmp, ec);
        folder = nx::saves::unpack_save(from, unpacked, &err) ? unpacked : "";
    }
    const std::string id = folder.empty() ? "" : profiles::import_new_profile(g_build.data, folder, &err);
    if (is_file(from)) fs::remove_all(tmp, ec);
    if (id.empty()) {
        refresh_save_profiles();
        g_banner = trf("launcher.saves.import_failed", err);
        return;
    }
    if (select_save_profile(id)) toast(tr("launcher.saves.import_ok"));
    open_page(Page::Saves);
}

void page_saves() {
    page_title(tr("launcher.home.saves"));
    if (g_save_profiles.empty()) words(tr("launcher.profiles.empty"));
    const std::vector<profiles::ProfileInfo> list = g_save_profiles;
    for (const profiles::ProfileInfo& p : list) {
        ImGui::PushID(p.id.c_str());
        if (row(island_of(p).c_str(), p.id == g_save_profile_active ? tr("launcher.saves.playing") : nullptr)) {
            g_save_id = p.id;
            open_page(Page::SaveOne);
        }
        ImGui::PopID();
    }
    switch (two_buttons(tr("launcher.profiles.new"), tr("launcher.saves.import_new"))) {
        case 1: new_save(); break;
        case 2: open_page(Page::SaveImport); break;
    }
    if (g_replaced.count) {
        space(12);
        text_small(translate("launcher.saves.replaced", {std::to_string(g_replaced.count), human_size(g_replaced.bytes)}, "").c_str());
    }
}

void page_save() {
    const auto it = std::find_if(g_save_profiles.begin(), g_save_profiles.end(), [](const auto& p) { return p.id == g_save_id; });
    if (it == g_save_profiles.end()) return open_page(Page::Saves);
    const profiles::ProfileInfo save = *it;
    page_title(island_of(save).c_str());
    if (save.has_save && !save.last_modified.empty()) words(trf("launcher.profiles.last_saved", save.last_modified).c_str());
    space(6);
    if (save.id == g_save_profile_active) {
        ImGui::BeginDisabled(!save.has_save);
        if (row(tr("saves.backup"), nullptr, false)) {
            std::string err;
            const std::string name = nx::saves::backup_now(&err);
            if (name.empty()) g_banner = err;
            else toast(trf("saves.backup.ok", backup_time(name)));
        }
        ImGui::EndDisabled();
        if (row(tr("launcher.saves.restore"))) open_page(Page::Backups);
        ImGui::BeginDisabled(!save.has_save);
        if (row(tr("saves.export"), nullptr, false)) pick(kPickSaveExport);
        ImGui::EndDisabled();
        if (row(tr("launcher.mods.open"), nullptr, false)) open_folder(save_folder(save.id));
        return;
    }
    if (button(tr("launcher.saves.play"), kOk, true, std::max(S(kButton), button_width(tr("launcher.saves.play"))))) {
        if (select_save_profile(save.id)) open_page(Page::Home);  // Play is there
        return;
    }
    space(12);
    if (row(tr("launcher.mods.open"), nullptr, false)) open_folder(save_folder(save.id));
    if (row(tr("launcher.saves.delete"), nullptr, false, kDanger))
        ask({trf("launcher.delete_ask", island_of(save)), tr("launcher.saves.delete_confirm"), tr("launcher.saves.delete"),
             [id = save.id] { delete_save(id); }, true});
}

void page_backups() {
    page_title(tr("launcher.saves.restore"));
    if (g_backups.empty()) words(tr("launcher.saves.no_backups"));
    std::string folder;
    const std::vector<std::string> list = g_backups;
    for (const std::string& b : list) {
        const std::string of = b.substr(0, b.find('/')), island = backup_island(b), time = backup_time(b);
        if (of != folder && (!folder.empty() || island != island_in_play())) section_line(island.c_str());
        folder = of;
        ImGui::PushID(b.c_str());
        if (row(time.c_str(), nullptr, false))
            ask({translate("launcher.saves.restore_ask", {island, time}, ""), tr("launcher.saves.restore_text"), tr("saves.restore"),
                 [b] { restore_save_backup(b); }});
        ImGui::PopID();
    }
}

void page_save_import() {
    page_title(tr("launcher.saves.import_new"));
    bool looking;
    std::vector<nx::saves::Found> found;
    {
        std::lock_guard lk(g_save_scan.lock);
        looking = g_save_scan.scanning || !g_save_scan.scanned, found = g_save_scan.found;
    }
    if (found.empty()) words(tr(looking ? "launcher.saves.import_scanning" : "launcher.saves.import_none"));
    std::string from;
    for (const nx::saves::Found& f : found) {
        ImGui::PushID(f.path.c_str());
        if (row(f.label.c_str(), nullptr, false, kInk, f.path.c_str())) from = f.path;
        ImGui::PopID();
    }
    const int pressed = two_buttons(tr("launcher.saves.import_choose"), tr("launcher.saves.import_zip"));
    if (pressed) pick(pressed == 1 ? kPickSaveImport : kPickSaveImportZip);
    if (!from.empty()) import_new_save(from);
}

// ---- add-ons --------------------------------------------------------------------------------------------------

static bool g_can_add = false;  // the folder can be prepared again here, with one more

const BuildContents& contents(bool refresh) {
    static std::string for_data;
    static BuildContents c;
    if (refresh || for_data != g_build.data) for_data = g_build.data, c = build_contents(g_build.data);
    return c;
}

void page_addons() {
    page_title(tr("launcher.addons.title"));
    const BuildContents& c = contents();
    if (c.addons.empty()) words(tr("launcher.addons.empty"));
    for (const AddOn& a : c.addons)  // Happy Home Paradise is 1000, or 1 in folders prepared by an older version (hle_fs.cpp)
        words(a.index == 1000 || a.index == 1 ? tr("launcher.addons.happy_home")
                                              : trf("launcher.addons.item", std::to_string(a.index)).c_str());
    if (!g_can_add) return;
    space(18);
    const char* add = tr("launcher.addons.add");
    if (button(add, kOk, true, std::max(S(kButton), button_width(add)))) pick(kPickAddOn);
}

void open_page(Page p) {
    switch (p) {
        case Page::Mods: case Page::ModOne: load_game_ini(), refresh_mods(); break;
        case Page::Saves: case Page::SaveOne:
            refresh_save_profiles();
            g_replaced = nx::save_storage::replaced(g_build.data);  // counted once: there can be many files
            break;
        case Page::Backups: g_backups = nx::saves::list_backups(); break;
        case Page::SaveImport: scan_saves(); break;
        case Page::AddOns:
            contents(true);
            g_can_add = !player_beside().empty() && prepare_built() && is_prepared_folder(settings().get("launcher.build"));
            break;
        default: break;
    }
    g_page = p;
}

bool test_page(const std::string& name) {
    refresh_mods();
    const auto open_mod = [](auto wanted) {
        const auto it = std::find_if(g_mods.begin(), g_mods.end(), wanted);
        if (it != g_mods.end()) g_mod_id = it->id, open_page(Page::ModOne);
        return it != g_mods.end();
    };
    if (name == "mods") return open_page(Page::Mods), true;
    if (name == "mod_info") return open_mod([](const auto& m) { return !m.about.empty(); });
    if (name == "mod_settings") return open_mod([](const auto& m) { return !m.settings.empty(); });
    if (name == "mod_consent") {
        const bool any = open_mod([](const auto& m) { return m.has_luau && !m.enabled; });
        if (any) switch_mod(*find_mod(g_mod_id)), g_page = Page::Mods;
        return any;
    }
    if (name == "saves") return open_page(Page::Saves), true;
    if (name == "saves_import") return open_page(Page::SaveImport), true;
    if (name == "backups") return open_page(Page::Backups), true;
    if (name == "save" || name == "save_other") {
        refresh_save_profiles();
        for (const profiles::ProfileInfo& p : g_save_profiles)
            if ((p.id == g_save_profile_active) == (name == "save")) g_save_id = p.id;
        return open_page(Page::SaveOne), true;
    }
    if (name == "addons") return open_page(Page::AddOns), true;
    return false;
}

}  // namespace launcher
