// The launcher's pages (launcher.h), in the settings screen's style (ui/theme.h).
//
//   welcome   two ways in: prepare the game from the files extracted with an emulator, or pick a game folder prepared
//             before (a release); from a checkout, set up from the game folder or pick a build folder made before
//   prepare   the preparation's picks: the extracted ExeFS and RomFS, add-on content, the game folder and the
//             platforms; each pick checked by prepare/io's probe (prepare_job.h), its findings shown translated
//   preparing the preparation running (prepare/prepare.h): stages, progress, log, stop; the error explained; then home
//   files     step 1: the game folder's card: Browse…, Search (the usual folders, results to pick from) or a folder
//             dropped on it, checked when chosen (the pt-BR translation comes with the files: setup_acnh.py installs it)
//   install   step 2: where the build goes, and what this computer has (with the command to install the rest)
//   build     step 3: tools/setup_acnh.py running: stages, progress, log, stop; the error state; then home
//   home      later starts, with a valid build remembered: Play; rows for Rebuild (or Prepare again), the islands, mods
//             and add-ons, the desktop shortcut, Change build folder and Set up again
//   settings  the launcher's language and a few of the game's config.ini settings (the rest is in the game, F1)
//
// Layout (docs/UI_DESIGN.md): the settings screen's card, its blue header holding the tabs (Home, Settings, Online,
// Credits) or the setup's steps and the wordmark, the page under it with its own buttons at its end, and the footer's
// key guides and explanation (as F1's). Sizes are design pixels times `scale` (main.cpp); below an aspect of 1.2 the
// two-column parts stack.
#include "brand.h"
#include "config_presets.h"
#include "ui/settings_catalog.h"
#include "launcher.h"
#include "pages.h"
#include "rows.h"
#include "ldn_lan.h"
#include "ldn_room.h"
#include "rustendo.h"
#include "prepare_job.h"
#include "archive.h"
#include "phone.h"
#if defined(__ANDROID__)
#include "android.h"
#endif

#include <thread>
#include <atomic>
#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <set>

#include "imgui.h"
#include "imgui_internal.h"

#include "mod_manager.h"
#include "bug_report.h"
#include "save_lock.h"
#include "save_log.h"
#include "save_profiles.h"
#include "save_storage.h"
#include "saves.h"

#include "ui/i18n.h"
#include "ui/theme.h"


namespace launcher {

Page g_page = Page::Welcome;
Build g_build;
const char* g_build_problem = "launcher.reason.none";
Ini g_game_ini;

namespace {

// The project's Discord: help, news

// The settings tabs, as F1's (runtime/src/ui/settings_catalog.h).
constexpr Page kSettingsTabs[] = {Page::Game, Page::Video, Page::Audio, Page::Controls, Page::Online};
bool settings_tab(Page p) { return std::find(std::begin(kSettingsTabs), std::end(kSettingsTabs), p) != std::end(kSettingsTabs); }

void nav_move(int dx, int dy, int only_section = -1) {
    ImGuiContext& ctx = *ImGui::GetCurrentContext();
    auto current = std::find_if(g_nav_items.begin(), g_nav_items.end(), [&](const NavItem& item) {
        return item.id == ctx.NavId && (only_section < 0 || item.section == only_section);
    });
    if (current == g_nav_items.end()) return;
    // Settings form a vertical list even when some rows are outside the scrolling viewport.
    if (only_section < 0 && (settings_tab(g_page) || g_page == Page::Credits) && dy) {
        const int index = int(current - g_nav_items.begin());
        const int target_section = current->section == 1 ? 1 : (dy > 0 ? 1 : (current->section == 2 ? 1 : -1));
        for (int i = index + dy; i >= 0 && i < int(g_nav_items.size()); i += dy) {
            if (g_nav_items[i].section == target_section) {
                nav_focus(g_nav_items[i]);
                return;
            }
        }
        if (current->section == 1) {
            const int edge_section = dy < 0 ? 0 : 2;
            auto edge = std::find_if(g_nav_items.begin(), g_nav_items.end(),
                                     [edge_section](const NavItem& item) { return item.section == edge_section; });
            if (edge != g_nav_items.end()) nav_focus(*edge);
        }
        return;
    }
    // On the home screen Play leads to the first action; the actions are a list, and the top one (or left, from the
    // list beside the island panel) leads back to Play.
    if (g_page == Page::Home && (current->primary || current->list_row)) {
        if (current->primary && dy > 0) {
            auto first = std::find_if(g_nav_items.begin(), g_nav_items.end(), [](const NavItem& item) { return item.list_row; });
            if (first != g_nav_items.end()) nav_focus(*first);
            return;
        }
        const bool top = std::none_of(g_nav_items.begin(), g_nav_items.end(), [&](const NavItem& item) {
            return item.list_row && item.rect.Max.y <= current->rect.Min.y;
        });
        if (current->list_row && ((dy < 0 && top) || dx < 0)) {
            auto play = std::find_if(g_nav_items.begin(), g_nav_items.end(), [](const NavItem& item) { return item.primary; });
            if (play != g_nav_items.end()) nav_focus(*play);
            return;
        }
    }
    const ImVec2 from = current->rect.GetCenter();
    auto same_row = [](const ImRect& a, const ImRect& b) {
        const float overlap = std::min(a.Max.y, b.Max.y) - std::max(a.Min.y, b.Min.y);
        return overlap >= 0.5f * std::min(a.GetHeight(), b.GetHeight());
    };
    auto ahead = [&](const NavItem& item) {
        if (item.id == current->id || (only_section >= 0 && item.section != only_section)) return false;
        const ImVec2 to = item.rect.GetCenter();
        return (dx ? (to.x - from.x) * dx : (to.y - from.y) * dy) > 1.0f && same_row(current->rect, item.rect) == (dx != 0);
    };
    // Up / down: the nearest row first, then its item nearest across, so a row off to the side (the platform chips
    // under a right-aligned button) is not skipped for one straight below it further down.
    const NavItem* row = nullptr;
    if (dy) {
        const auto nearer = [&](const NavItem& item) {  // the page's own first: a row scrolled out is not past the footer
            const bool own = item.section == current->section, row_own = row && row->section == current->section;
            if (row && own != row_own) return own;
            return !row || (item.rect.GetCenter().y - row->rect.GetCenter().y) * dy < 0;
        };
        for (const NavItem& item : g_nav_items)
            if (ahead(item) && nearer(item)) row = &item;
    }
    const NavItem* best = nullptr;
    float best_score = FLT_MAX;
    for (const NavItem& item : g_nav_items) {
        if (!ahead(item) || (row && !same_row(row->rect, item.rect))) continue;
        const ImVec2 to = item.rect.GetCenter();
        const float forward = dx ? (to.x - from.x) * dx : (to.y - from.y) * dy;
        const float side = dx ? std::max(0.0f, std::max(current->rect.Min.y - item.rect.Max.y, item.rect.Min.y - current->rect.Max.y))
                              : std::max(0.0f, std::max(current->rect.Min.x - item.rect.Max.x, item.rect.Min.x - current->rect.Max.x));
        const float score = dy ? side + std::fabs(to.x - from.x) * 0.01f : forward + side * 2.0f;
        if (score < best_score) best = &item, best_score = score;
    }
    if (best) nav_focus(*best);
}
SDL_Window* g_window = nullptr;
bool g_portrait = false;
bool g_exit = false;
// Quick play (launcher.quick_play in the game folder's config.ini, which RecompLauncher sets too): the game started
// at once, once the update check has answered (pages_draw).
bool g_quick_play = false;

}  // namespace

Item g_game;
std::string g_install;
std::vector<Prereq> g_prereqs;

namespace {

// File dialogs answer on their own time (and maybe on another thread): queued here, applied in the frame.
struct Picked {
    int target;
    std::vector<std::string> paths;
};
std::mutex g_pick_lock;
std::vector<Picked> g_picked;
std::string g_pick_refused;

void play();
bool needs_preparing();
bool g_quit_after_stop = false;

Ask g_ask;  // the question shown; none without its `then`
bool asking() { return bool(g_ask.then); }

// ---- persistence ----------------------------------------------------------------------------------------------

// What the pages started with, or last saved: only the player's changes are saved (Ini::set_changed).
std::string g_shown_game, g_shown_install;
}  // namespace

void save_files() {
    Ini& s = settings();
    s.set_changed("files.game", g_game.path, g_shown_game);
    s.set_changed("launcher.install", g_install, g_shown_install);
    s.save();
}

namespace {


void set_item(Item& it, Kind kind, const std::string& path) {
    it.path = path;
    it.check = check_file(kind, path);
}

// The checks again (their texts are translated).
void recheck_files() {
    if (!g_game.path.empty()) g_game.check = check_file(Kind::Game, g_game.path);
}


// The game folder's library was built for another Project Horizons (the player would refuse it): prepared again first.
bool g_build_stale = false;

// A launcher of another version than the one that ran last (an update): its game fixes reach the game only once the
// game folder is rebuilt. Asked once in a popup, then a notice on Home until a rebuild or preparation succeeds
// (launcher.rebuild_notice, pages_init).
bool g_rebuild_popup = false, g_rebuild_notice = false;

void rebuild_notice_done() {
    if (!g_rebuild_notice) return;
    g_rebuild_popup = g_rebuild_notice = false;
    settings().set("launcher.rebuild_notice", "0");
    settings().save();
}

std::string g_build_folder;  // the last one given to set_build, valid or not

void set_build(std::string folder, bool remember) {
    g_build_folder = folder;
    g_build = Build();
    g_build_problem = find_build(folder, g_build);
    g_build_stale = *g_build_problem == 0 && !player_beside().empty() && prepare_library_stale(g_build.data);
    if (*g_build_problem == 0 && remember) {
        settings().set("launcher.build", folder);
        settings().save();
#if defined(__ANDROID__)
        save_game_folder(folder);
#endif
    }
    if (*g_build_problem == 0) {
        refresh_save_profiles();
        refresh_mods();
    }
}

// The menu language: the game folder's ui.language (F1's) once there is one, launcher.ini's before (the first pages).
std::string menu_language() {
    const std::string own = settings().get("launcher.language", "auto");
    return *g_build_problem == 0 ? g_game_ini.get("ui.language", own) : own;
}

}  // namespace

void load_game_ini() {
    g_game_ini.load(g_build.data + "/config.ini");
    if (*g_build_problem != 0) return;
    // A language chosen in the launcher before F1 shared it: the game's from now on too.
    if (const std::string own = settings().get("launcher.language", "auto");
        own != "auto" && g_game_ini.get("ui.language").empty()) {
        g_game_ini.set("ui.language", own);
        g_game_ini.save();
    }
    if (!std::getenv("NX_LAUNCHER_LANG")) nx::ui::ui_set_language(menu_language());
}

void ask(Ask a) { g_ask = std::move(a); }

namespace {

// On by default under RecompLauncher, which starts the launcher only to play (recomplauncher.json).
bool quick_play_on() { return g_game_ini.get("launcher.quick_play", updated_elsewhere() ? "1" : "0") == "1"; }

// ---- dialogs --------------------------------------------------------------------------------------------------

void SDLCALL on_picked(void* user, const char* const* list, int) {
    std::vector<std::string> paths;
    if (list)
        for (; *list; list++) paths.push_back(*list);
    picked(int(reinterpret_cast<intptr_t>(user)), std::move(paths));
}

}  // namespace

void picked(int target, std::vector<std::string> paths) {
    std::lock_guard lk(g_pick_lock);
    g_picked.push_back({target, std::move(paths)});
}

void pick_refused(const std::string& why) {
    std::lock_guard lk(g_pick_lock);
    g_pick_refused = why;
}

void pick(Target t) {
    // A mod: a .zip, or one NookKit JSON patch (mod_manager.cpp).
    static const SDL_DialogFileFilter mod[] = {{"Mod (.zip, NookKit .json)", "zip;json"}, {"*", "*"}};
    static const SDL_DialogFileFilter zip[] = {{"Zip", "zip"}, {"*", "*"}};
    static const SDL_DialogFileFilter games[] = {{"NSP, XCI, NX, NUP", "nsp;xci;nx;nup"}, {"*", "*"}};
    static const SDL_DialogFileFilter keys[] = {{"prod.keys, title.keys", "keys;txt"}, {"*", "*"}};
    // The folder of the last file chosen, else Downloads.
    static std::string last;
    last = settings().get("files.last_dir");
    if (!is_dir(last))
        if (const char* d = SDL_GetUserFolder(SDL_FOLDER_DOWNLOADS)) last = d;
    const char* where = is_dir(last) ? last.c_str() : nullptr;
    void* user = reinterpret_cast<void*>(intptr_t(t));
    if (const char* fake = std::getenv("NX_LAUNCHER_PICK"); fake) {  // tests: every dialog's answer
        const char* list[] = {fake, nullptr};
        on_picked(user, list, 0);
        return;
    }
#if defined(__ANDROID__)
    switch (t) {
        case kPickGameFiles: case kPickAddOnFiles: return android_pick(t, PickKind::GameFiles);
        case kPickPrepKeys: return android_pick(t, PickKind::Keys);
        case kPickSaveImportZip: case kPickModImportZip: return android_pick(t, PickKind::Copy);
        default: return android_pick(t, PickKind::Folder);
    }
#endif
    switch (t) {
        case kPickGame: SDL_ShowOpenFolderDialog(on_picked, user, g_window, where, false); break;
        case kPickInstall:
            SDL_ShowOpenFolderDialog(on_picked, user, g_window, is_dir(g_install) ? g_install.c_str() : nullptr, false);
            break;
        case kPickBuild: SDL_ShowOpenFolderDialog(on_picked, user, g_window, nullptr, false); break;
        case kPickAddOn:
        case kPickSaveImport:
        case kPickSaveExport: SDL_ShowOpenFolderDialog(on_picked, user, g_window, where, false); break;
        case kPickModImportFolder: SDL_ShowOpenFolderDialog(on_picked, user, g_window, where, false); break;
        case kPickSaveImportZip: SDL_ShowOpenFileDialog(on_picked, user, g_window, zip, 2, where, false); break;
        case kPickModImportZip: SDL_ShowOpenFileDialog(on_picked, user, g_window, mod, 2, where, false); break;
        case kPickGameFolder:
        case kPickPrepDlc:
        case kPickPrepOut: SDL_ShowOpenFolderDialog(on_picked, user, g_window, where, false); break;
        case kPickPrepKeys: SDL_ShowOpenFileDialog(on_picked, user, g_window, keys, 2, where, true); break;
        case kPickAddOnFiles:
        case kPickGameFiles: SDL_ShowOpenFileDialog(on_picked, user, g_window, games, 2, where, true); break;
    }
}

namespace {

}  // namespace

void use_game_folder(const std::string& path) {
    set_item(g_game, Kind::Game, path);
    settings().set("files.last_dir", parent_dir(path));
    save_files();
}

void use_build_folder(const std::string& folder) {
    Build b;
    const char* why = find_build(folder, b);
    // a release: the game's files not prepared yet (or prepared without this computer's code) are prepared here
    if (*why && !player_beside().empty() && prep_offer(folder)) return;
    if (std::strcmp(why, "launcher.err.game_unprepared") == 0 && !player_beside().empty() && prepare_built())
        why = "launcher.err.not_game";  // neither prepared nor extracted files: nothing to prepare from
    if (*why) {
        // a release (the player beside) takes game folders: the reason alone says what is wrong with this one
        g_banner = player_beside().empty() ? trf("launcher.build_invalid", tr(why)) : std::string(tr(why));
        return;
    }
    g_banner.clear();
    set_build(folder, true);
    load_game_ini();
    g_page = Page::Home;
}

namespace {

// An add-on's folder beside the game folder as it is; from NSP or XCI files, with the game's own, into the same folder.
void take_add_on(const std::vector<std::string>& paths) {
    const std::string game = g_build.data;
    if (is_dir(paths[0])) prep_open({game}, game, false, Page::AddOns), prep_take_addon(paths[0]);
    else prep_open({}, game, false, Page::AddOns), prep_take(paths);
}

void apply_picks() {
    std::vector<Picked> picked;
    {
        std::lock_guard lk(g_pick_lock);
        picked.swap(g_picked);
        if (!g_pick_refused.empty()) g_banner = std::exchange(g_pick_refused, {});
    }
    for (const Picked& p : picked) {
        if (p.paths.empty()) continue;  // cancelled
        const std::string& first = p.paths[0];
        switch (p.target) {
            case kPickInstall: g_install = first, g_prereqs = check_prerequisites(g_install); break;
            case kPickBuild: use_build_folder(first); break;
            case kPickSaveImport:
            case kPickSaveImportZip: import_new_save(first); break;
            case kPickSaveExport: {
                std::string written, err;
                toast(nx::saves::export_save(first, &written, &err) ? trf("saves.export.ok", written)
                                                                     : trf("saves.export.fail", err));
                break;
            }
            case kPickModImportFolder:
            case kPickModImportZip: import_mod_file(first); break;
            case kPickAddOn:
            case kPickAddOnFiles: take_add_on(p.paths); break;
            case kPickGameFiles:
            case kPickGameFolder:
            case kPickPrepKeys: prep_take(p.paths); break;
            case kPickPrepDlc: prep_take_addon(first); break;
            case kPickPrepOut: prep_take_out(first); break;
            case kPickGame: use_game_folder(first); break;
        }
        save_files();
#if defined(__ANDROID__)
        if (p.target == kPickSaveImportZip || p.target == kPickModImportZip) SDL_RemovePath(first.c_str());  // our copy
#endif
    }
}


// A row with a text field for `key` of the game's config.ini, saved when an edit ends. True then.
bool field_row(const char* label, const char* desc, const char* id, const char* key, char* buf, size_t n) {
    bool saved = false;
    setting_line(label, desc, [&](float w, float, bool) {
        ImGui::SetNextItemWidth(w);
        ImGui::InputText(id, buf, n);
        nav_item();
        const bool focused = ImGui::IsItemFocused();
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            g_game_ini.set(key, buf);
            if (!g_game_ini.save()) toast(tr("launcher.settings.save_failed"));
            saved = true;
        }
        return focused;
    });
    return saved;
}

void save_game_ini(const char* key, const std::string& value) {
    g_game_ini.set(key, value);
    if (!g_game_ini.save()) toast(tr("launcher.settings.save_failed"));
}

// ---- the frame: the card's header ----------------------------------------------------------------------------

// The keys the header and the footer name: the keyboard's with no controller, else the controller's own, as F1's
// (settings.cpp nav_names) from SDL's kind of the first pad. quit: none on the keyboard.
struct Keys {
    const char *ok, *back, *quit, *l, *r;
};
Keys keys(bool controller) {
    if (!controller) return {"Enter", "Esc", "", "PgUp", "PgDn"};
    int n = 0;
    SDL_GamepadType type = SDL_GAMEPAD_TYPE_UNKNOWN;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&n)) {
        if (n > 0) type = SDL_GetGamepadTypeForID(ids[0]);
        SDL_free(ids);
    }
    switch (type) {
        case SDL_GAMEPAD_TYPE_PS3: case SDL_GAMEPAD_TYPE_PS4: case SDL_GAMEPAD_TYPE_PS5:
            return {"X", "O", "Share", "L1", "R1"};
        case SDL_GAMEPAD_TYPE_XBOX360: case SDL_GAMEPAD_TYPE_XBOXONE: return {"A", "B", "View", "LB", "RB"};
        default: return {"A", "B", "\xe2\x88\x92", "L", "R"};
    }
}

// The menu language ("auto": the system's), the game's too (F1), saved and applied at once.
void set_language(const std::string& code) {
    settings().set("launcher.language", code);
    settings().save();
    if (*g_build_problem == 0) save_game_ini("ui.language", code);
    nx::ui::ui_set_language(code.c_str());
    recheck_files();
    if (!g_prereqs.empty()) g_prereqs = check_prerequisites(g_install);
}

// The setup's step the page is in, shown in the header (-1: none).
int step_of(Page p) {
    switch (p) {
        case Page::Files: case Page::Prepare: return 0;
        case Page::Install: case Page::Preparing: return 1;
        case Page::Build: return 2;
        default: return -1;
    }
}

// The pages the header's tabs open, once a game folder is remembered: Settings and Online only with a valid build.
std::vector<Page> tab_pages() {
    if (kPhone) return {Page::Home, Page::Mods, Page::Saves, Page::SettingsList};
    std::vector<Page> pages = {Page::Home};
    for (Page p : kSettingsTabs)
        if (*g_build_problem == 0 || g_page == p) pages.push_back(p);
    pages.push_back(Page::Credits);
    return pages;
}

void open_tab(Page p) {
    if (kPhone) return open_page(p);
    if (settings_tab(p)) load_game_ini();
    g_page = p;
}

// The card's header in a window of its own over it: the tabs on the main pages (L / R or PgUp / PgDn change them), the
// steps during the setup, and the wordmark where it fits.
void card_header(const nx::ui::HzRect& in, float height, bool controller) {
    ImGui::SetNextWindowPos(in.min, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(in.max.x - in.min.x, height), ImGuiCond_Always);
    ImGui::Begin("##header", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus);
    const float s = g_scale;
    const ImVec2 left(in.min.x + 24.0f * s, in.min.y + 73.3f * s);
    float right = left.x;
    const std::vector<Page> pages = tab_pages();
    const Page tab = tab_of(g_page);
    const auto at = std::find(pages.begin(), pages.end(), tab);
    const int step = step_of(g_page);
    if (at != pages.end()) {
        std::vector<int> icons;
        // F1's icons and names for the settings tabs
        auto icon = [](Page p) {
            switch (p) {
                case Page::Home: return int(nx::ui::kIconHouse);
                case Page::Game: return int(nx::ui::kIconLeaf);
                case Page::Video: return int(nx::ui::kIconScreen);
                case Page::Audio: return int(nx::ui::kIconNote);
                case Page::Controls: return int(nx::ui::kIconController);
                case Page::Online: return int(nx::ui::kIconSignal);
                default: return int(nx::ui::kIconInfo);
            }
        };
        for (Page p : pages) icons.push_back(icon(p));
        const char* name = tab == Page::Home       ? tr("launcher.home")
                           : tab == Page::Game     ? tr("tab.game")
                           : tab == Page::Video    ? tr("tab.video")
                           : tab == Page::Audio    ? tr("tab.audio")
                           : tab == Page::Controls ? tr("tab.controls")
                           : tab == Page::Online   ? tr("tab.online")
                                                      : tr("launcher.credits");
        const Keys k = keys(controller);
        const char *l = k.l, *r = k.r;
        const int n = int(pages.size()), picked = nx::ui::hz_tabs(left, n, int(at - pages.begin()), icons.data(), name,
                                                                   l, r, s, g_fonts);
        if (picked >= 0) open_tab(pages[size_t(picked)]);
        right = left.x + nx::ui::hz_tabs_width(n, l, r, s);
    } else if (step >= 0) {
        const char* setup[] = {tr("launcher.step.files"), tr("launcher.step.install"), tr("launcher.step.build")};
        const char* prep[] = {tr("launcher.step.files"), tr("launcher.prep.start")};
        const int setup_icons[] = {nx::ui::kIconFolder, nx::ui::kIconBox, nx::ui::kIconHammer};
        const int prep_icons[] = {nx::ui::kIconFolder, nx::ui::kIconHammer};
        const bool preparing = g_page == Page::Prepare || g_page == Page::Preparing;
        const int n = preparing ? 2 : 3;
        nx::ui::hz_tabs(left, n, step, preparing ? prep_icons : setup_icons, (preparing ? prep : setup)[step],
                        nullptr, nullptr, s, g_fonts);
        right = left.x + nx::ui::hz_tabs_width(n, nullptr, nullptr, s);
    }
    const float mark_w = 300.0f * s;  // "Horizons", slanted, with room around it (settings.cpp alike)
    if (in.max.x - 20.0f * s - mark_w > right + 24.0f * s)
        nx::ui::hz_wordmark(ImGui::GetWindowDrawList(), g_fonts, ImVec2(in.max.x - 20.0f * s, in.min.y + 66.7f * s),
                            "Horizons", s);
    ImGui::End();
}

}  // namespace

// The preparation has finished: a release plays its folder as it is; a checkout's setup builds the game from it.
void game_prepared(const std::string& folder) {
    g_banner.clear();
    if (player_beside().empty()) {
        use_game_folder(folder);
        g_page = Page::Files;
        return;
    }
    set_build(folder, true);
    if (*g_build_problem) {
        g_banner = trf("launcher.build_invalid", tr(g_build_problem));
        g_page = Page::Prepare;
        return;
    }
    contents(true);
    game_built(folder);
}

void game_built(std::string folder) {
    set_build(folder, true);
    load_game_ini();
    rebuild_notice_done();
    g_page = Page::Home;
    toast(tr("launcher.done.title"));
}

namespace {

// ---- done and home --------------------------------------------------------------------------------------------

// Set by play(): the launcher stays up, saying so, until the game's window is there to take its place.
double g_opening_since = -1;
bool g_shader_open = false;    // the shader cache builder runs (shader_popup)
bool g_shaders_ready = false;  // it has finished: the next play() starts the game

void play() {
    if (g_opening_since >= 0 || update_pending()) return;  // already starting, or the launcher about to restart
    if (needs_preparing()) return;                         // Home offers that in Play's place (a Discord join comes here too)
    if (const char* missing = cpu_missing_feature()) {  // the game would stop at once
        g_banner = kPhone ? std::string(tr("launcher.cpu_phone")) : trf("launcher.cpu_unsupported", missing);
        return;
    }
    std::string err;
    // The island in play, whatever profile is shown: Play never changes it. Only what a switch cut short left is
    // settled here. The player reads what happened, and presses Play again.
    static std::string told;
    std::string unsettled, own;
    const bool settled = nx::save_profiles::ensure_migrated(g_build.data, &unsettled, &own);
    if (!own.empty()) {
        refresh_save_profiles();
        g_banner = trf("launcher.profiles.own", own), g_profiles_notice = true;
        return;
    }
    if (!settled) {
        nx::log("save_profiles: %s", unsettled.c_str());
    }
    // Without its folder, the game would start a new island there. When it isn't known which island is in play (a
    // switch was cut short), it would save over one that the player may not mean.
    namespace st = nx::save_storage;
    const st::InPlay now = st::in_play(g_build.data);
    const bool never = now == st::InPlay::Aside || now == st::InPlay::Unreadable ||
                       (now == st::InPlay::Present && st::holds(st::device_dir(g_build.data)) == st::Holds::Unknown) ||
                       (!settled && nx::save_profiles::switch_pending(g_build.data));
    if (never && unsettled.empty())  // it changed since ensure_migrated
        unsettled = st::path_utf8(st::device_dir(g_build.data)) + " can't be read or isn't there";
    if (never || (!settled && unsettled != told)) {
        told = unsettled;
        g_banner = trf("launcher.profiles.unsettled", unsettled), g_profiles_notice = true;
        return;
    }
    if (settled) told.clear();
    // The shader cache first when the player asked for it (Settings); shader_popup plays when it has finished.
    if (!kPhone && !g_shaders_ready) {
        Ini ini;
        ini.load(g_build.data + "/config.ini");
        if (ini.get("video.precompile_shaders", "1") != "0") {
            if (shader_build_start(g_build, err))
                g_shader_open = true;
            else
                g_banner = trf("launcher.launch_failed", err);
            return;
        }
    }
    g_shaders_ready = false;
    if (launch_game(g_build, err, g_window))
        g_opening_since = ImGui::GetTime(), start_sound_play();
    else
        g_banner = trf("launcher.launch_failed", err);
}

// The window of the game that play() started opens over this one when its first picture is ready (it is made hidden
// till then, platform_sdl.cpp), and the launcher goes. Its boot screen is black with a small mark at the bottom right,
// so this screen fades to the same black and waits with its own mark there: the game's takes its place. Where the
// game's window cannot be seen (not Windows), after a few seconds.
// Why the game did not start (Android): its code is another version of the app's, and Home offers to prepare it again,
// or the reason itself.
[[maybe_unused]] void launch_refused(const std::string& why) {
    const bool stale = why.rfind("abi", 0) == 0 || why.find("cannot locate symbol") != std::string::npos;
    g_build_stale |= stale;
    if (!needs_preparing())
        g_banner = stale ? std::string(tr("launcher.home.prepare_again.stale")) : trf("launcher.launch_failed", why);
}

void opening_overlay() {
    if (g_opening_since < 0) return;
    double t = ImGui::GetTime() - g_opening_since;
#if defined(__ANDROID__)
    if (std::string why; launch_failed(why)) {
        g_opening_since = -1;
        return launch_refused(why);
    }
#endif
#if defined(_WIN32)
    const double kGiveUp = 90;  // the game shows its window after a minute at most
#else
    const double kGiveUp = 3;
#endif
    // Once the game's window is there the launcher's hides, and goes when its sound logo has played out.
    static bool hidden = false;
    if (!kPhone && !hidden && (game_window_shown() || t > kGiveUp)) SDL_HideWindow(g_window), hidden = true;
    // Play hides the launcher and then quits it: an update being installed finishes first (closing the window is
    // still possible until its files are being swapped, pages_close_requested)
    if (hidden && !start_sound_playing() && !update_busy()) g_exit = true;
    auto out_quart = [](double x) { return float(1 - std::pow(1 - std::clamp(x, 0.0, 1.0), 4.0)); };
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec2 size = ImGui::GetIO().DisplaySize;
    // The page dims to black (0.55 s, decelerating): the card's colours sink first, as a lamp turned down.
    float dim = out_quart(t / 0.55);
    dl->AddRectFilled(ImVec2(0, 0), size, IM_COL32(0, 0, 0, int(255 * dim)));
    // The mark: a ring turning, where the game's own will be (its centre at 92 % x 87.5 % of a 16:9 picture).
    float a = out_quart((t - 0.35) / 0.4);
    if (a <= 0) return;
    float pw = std::min(size.x, size.y * 16.0f / 9.0f), ph = pw * 9.0f / 16.0f;
    ImVec2 c((size.x - pw) * 0.5f + pw * 0.92f, (size.y - ph) * 0.5f + ph * 0.875f + (1 - a) * S(6));
    float r = ph * 0.03f, th = std::max(2.0f, r * 0.22f);
    dl->AddCircle(c, r, IM_COL32(255, 249, 232, int(40 * a)), 48, th);
    float spin = float(t * 4.2);  // radians per second: quick, so the wait feels short
    dl->PathArcTo(c, r, spin, spin + 1.9f, 32);
    dl->PathStroke(IM_COL32(118, 200, 170, int(255 * a)), 0, th);
    const char* text = tr("launcher.opening");
    float fs = font_size(g_body);
    ImVec2 ts = g_body->CalcTextSizeA(fs, FLT_MAX, 0, text);
    dl->AddText(g_body, fs, ImVec2(c.x - r - S(14) - ts.x, c.y - ts.y * 0.5f), IM_COL32(255, 249, 232, int(170 * a)), text);
}

// Home's main button, w x h: an icon and the label in the title's font.
bool big_button(const char* label, int icon, float w, float h, bool enabled) {
    const float lip = S(5);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!enabled);
    const bool clicked = nav_card("##play", ImVec2(w, h + lip), true);
    ImGui::EndDisabled();
    if (enabled) hover_anim();  // the pointing hand
    const bool selected = enabled && (pointed_at() || nav_focused() || ImGui::IsItemActive());
    if (selected) g_animating = true;  // the stripes move
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 ink = nx::ui::hz_button_face(dl, p, ImVec2(p.x + w, p.y + h + lip),
                                             !enabled   ? nx::ui::kHzButtonDisabled
                                             : selected ? nx::ui::kHzButtonSelected : nx::ui::kHzButtonNormal, g_scale);
    const float ir = std::min(h * 0.2f, S(16)), pad = S(12), room = w - ir * 2 - pad - S(48), cy = p.y + (h + lip) * 0.5f;
    float fs = font_size(g_title) * 0.9f;
    ImVec2 ts = measure(g_title, fs, label, -1);
    if (ts.x > room) fs *= room / ts.x, ts = measure(g_title, fs, label, -1);
    const float x = p.x + (w - ts.x - ir * 2 - pad) * 0.5f;
    draw_icon(dl, icon, ImVec2(x + ir, cy), ir, ink);
    dl->AddText(g_title, fs, ImVec2(x + ir * 2 + pad, cy - text_middle(g_title, fs)), ink, label);
    return clicked && enabled;
}

// A centred paper pill above the page: warning mark, msg and a button; true when it is pressed.
bool notice_pill(const std::string& msg, const char* label, bool enabled = true) {
    const float r = S(11), pad = S(12), vpad = S(6), gap = ImGui::GetStyle().ItemSpacing.x;
    const float h = button_height() + 2 * vpad;
    const float w = pad + 2 * r + gap + ImGui::CalcTextSize(msg.c_str()).x + gap + button_width(label) + pad;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const ImVec2 p(at.x + std::max(0.0f, (ImGui::GetContentRegionAvail().x - w) * 0.5f), at.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), kSand, h * 0.5f);
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), kSandDeep, h * 0.5f, 0, S(1.5f));
    status_mark(dl, ImVec2(p.x + pad + r, p.y + h * 0.5f), r, Status::Warning);
    dl->AddText(ImVec2(p.x + pad + 2 * r + gap, p.y + h * 0.5f - text_middle(ImGui::GetFont(), ImGui::GetFontSize())), kInk, msg.c_str());
    ImGui::SetCursorScreenPos(ImVec2(p.x + w - pad - button_width(label), p.y + vpad));
    const bool pressed = button(label, kOk, enabled);
    ImGui::SetCursorScreenPos(ImVec2(at.x, p.y + h));
    ImGui::Dummy(ImVec2(0, S(6)));
    return pressed;
}

// What page_home's Rebuild row does, for the rebuild notice: in a release the game folder prepared again with this
// launcher's version, in a checkout the setup run again. `start` false: only whether it can.
bool rebuild_from_home(bool start) {
    const std::string folder = g_build_folder;
    if (!player_beside().empty()) {
        if (!prepare_built() || !is_prepared_folder(folder)) return false;
        if (start) prep_open({folder}, folder, false, Page::Home), prep_start();
        return true;
    }
    if (*g_build_problem != 0 || !setup_supported() || g_build.exe.rfind(g_build.data, 0) != 0 ||
        g_build.exe.find("build") == std::string::npos)
        return false;
    if (start) start_setup(true);
    return true;
}

// The launcher was updated and the game folder not rebuilt since (g_rebuild_notice), once its popup is answered.
void rebuild_notice() {
    if (!g_rebuild_notice || g_rebuild_popup || needs_preparing() || !rebuild_from_home(false)) return;
    if (notice_pill(tr("launcher.rebuild.notice"), tr("launcher.home.prepare_yes"), !update_pending()))
        rebuild_from_home(true);
}

// A newer release on GitHub (desktop.cpp): "New update detected" and a button that installs it, or opens its page.
void update_notice() {
    const UpdateInfo u = update_info();
    if (!u.available) return;
    // In place when it can be (update_can_install), else the release page; then the restart into it.
    const UpdateProgress pr = update_progress();
    const bool busy = pr.stage != UpdateStage::Idle && pr.stage != UpdateStage::Done && pr.stage != UpdateStage::Failed;
    const bool in_place = update_can_install() || pr.stage != UpdateStage::Idle;
    std::string msg = trf("launcher.update.available", u.version);
    const char* get = tr(in_place ? "launcher.update.install" : "launcher.update.get");
    switch (pr.stage) {
        case UpdateStage::Downloading: msg = tr("launcher.update.downloading"); break;
        case UpdateStage::Checking: msg = tr("launcher.update.checking"); break;
        case UpdateStage::Unpacking:
        case UpdateStage::Installing: msg = tr("launcher.update.installing"); break;
        case UpdateStage::Done: msg = trf("launcher.update.installed", u.version), get = tr("launcher.update.restart"); break;
        case UpdateStage::Failed: msg = trf("launcher.update.failed", pr.error), get = tr("launcher.update.get"); break;
        default: break;
    }
    if (notice_pill(msg, get, !busy)) {
        if (pr.stage == UpdateStage::Done) update_restart();
        else if (pr.stage != UpdateStage::Failed && in_place) update_install_start();
        else SDL_OpenURL(u.url.c_str());
    }
}

// The game folder's code is another Project Horizons', or not this computer's: it has to be prepared again to be played.
bool needs_preparing() {
    return !player_beside().empty() && prepare_built() && is_prepared_folder(g_build_folder) &&
           (g_build_stale || std::strcmp(g_build_problem, "launcher.reason.no_game_lib") == 0 ||
            std::strcmp(g_build_problem, "launcher.reason.cpu_game_lib") == 0);
}

void ask_prepare_again() {
    ask({tr("launcher.home.prepare_ask"), tr("launcher.home.prepare_text"), tr("launcher.home.prepare_yes"),
         [] { rebuild_from_home(true); }});
}

// The emblem, whose island is in play (or `why` there is none), and the main button.
void home_hero(const char* name, const char* why, bool again) {
    const float w = ImGui::GetContentRegionAvail().x, x = ImGui::GetCursorPosX(), r = S(kPhone && !phone_upright() ? 44 : 60);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    nx::ui::theme_emblem(ImGui::GetWindowDrawList(), ImVec2(p.x + w * 0.5f, p.y + r), r * 16 / 7);  // its tile is 2r wide (14 of its 16 units)
    ImGui::Dummy(ImVec2(w, 2 * r));
    space(14);
    centered(name, g_title, 1.7f * font_size(g_body) / font_size(g_title), kInk);
    if (why) space(4), centered(why, g_body, 1.2f, kInk);
    space(14);
    const float bw = std::min(w, S(380)), bh = S(kPhone ? 76 : 72);
    ImGui::SetCursorPosX(x + std::floor((w - bw) * 0.5f));
    if (!again) {
        if (big_button(tr("launcher.play"), nx::ui::kIconPlay, bw, bh, !update_pending())) play();
    } else if (big_button(tr("launcher.home.prepare_again"), nx::ui::kIconRefresh, bw, bh, !update_pending())) {
        ask_prepare_again();
    }
}

void home_rows(bool valid, bool again) {
    const bool player = !player_beside().empty();  // a release; else a checkout, which has the setup's own ways
    if (valid && !kPhone) {  // the phone has tabs for them
        if (row(tr("launcher.mods.title"))) open_page(Page::Mods);
        ImGui::BeginDisabled(update_pending());
        if (row(tr("launcher.home.saves"))) open_page(Page::Saves);
        ImGui::EndDisabled();
        space(14);
    }
    if (valid && row(tr("launcher.addons.title"))) open_page(Page::AddOns);
    if (row(tr(player ? "launcher.home.change_game" : "launcher.home.change"), nullptr, false)) pick(kPickBuild);
    ImGui::BeginDisabled(update_pending());
    if (player && !again && rebuild_from_home(false) && row(tr("launcher.home.prepare_again"), nullptr, false)) ask_prepare_again();
    if (!player && rebuild_from_home(false) && row(tr("launcher.home.rebuild"), nullptr, false, kInk, tr("launcher.home.rebuild.desc")))
        rebuild_from_home(true);
    ImGui::EndDisabled();
    if (!player && row(tr("launcher.home.start_over"))) g_page = Page::Welcome;
    if (kPhone) return;
#if defined(__APPLE__)
    const bool desktop = row(tr("launcher.home.install_app"), nullptr, false, kInk, tr("launcher.home.install_app.desc"));
#else
    const bool desktop = row(tr("launcher.home.desktop"), nullptr, false, kInk, tr("launcher.home.desktop.desc"));
#endif
    if (row(tr("report.title"))) open_page(Page::Report);
    if (!desktop) return;
    const DesktopResult r = add_to_desktop();
    toast(r.ok ? trf("launcher.desktop.done", r.where)
          : !r.kept.empty() ? trf("launcher.desktop.taken", r.kept) : std::string(tr("launcher.desktop.failed")));
}

// The island and Play at the left, the rest as rows at the right; one under the other in a narrow window.
void page_home() {
    const bool valid = *g_build_problem == 0, again = needs_preparing();
    const std::string why = valid ? "" : trf("launcher.home.missing", tr(g_build_problem));
    // Nothing to play: the first run's choices, unless preparing the same folder again mends it
    if (!valid && !again) return page_welcome(tr("launcher.home.title_missing"), why.c_str());
    if (!g_banner.empty()) heading("", "");
    const std::string name = valid ? island_in_play() : tr("launcher.home.title_missing");
    const char* text = valid ? (again ? tr("launcher.home.prepare_again.stale") : nullptr) : why.c_str();
    if (kPhone) {
        static float hero_h = 0;  // the last frame's
        const float room = ImGui::GetContentRegionAvail().y, top = ImGui::GetCursorPosY();
        ImGui::SetCursorPosY(top + std::floor(std::max(0.0f, (room - hero_h) * 0.42f)));
        const float from = ImGui::GetCursorPosY();
        home_hero(name.c_str(), text, again);
        hero_h = ImGui::GetCursorPosY() - from;
        return;
    }
    const float w = ImGui::GetContentRegionAvail().x, inset = S(26.67f);
    if (g_portrait || w < S(820)) {
        space(8);
        home_hero(name.c_str(), text, again);
        space(14);
        ImGui::Indent(inset), home_rows(valid, again), ImGui::Unindent(inset);
        return;
    }
    static float hero_h = 0, rows_h = 0;  // the last frame's: the shorter one is centred beside the other
    const float left = std::floor(w * 0.46f), gap = S(90) - inset, y = ImGui::GetCursorPosY();
    const float room = std::max({std::min(ImGui::GetContentRegionAvail().y, S(560)), hero_h, rows_h});
    const auto side = [&](const char* id, float x, float width, float& h, auto&& draw) {
        ImGui::SetCursorPos(ImVec2(x, y + std::floor((room - h) * 0.5f)));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(inset, 0));
        ImGui::BeginChild(id, ImVec2(width, 0),
                          ImGuiChildFlags_NavFlattened | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_AutoResizeY,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        draw();
        ImGui::EndChild();
        h = ImGui::GetItemRectSize().y;
    };
    const float x = ImGui::GetCursorPosX();
    side("##hero", x, left, hero_h, [&] { home_hero(name.c_str(), text, again); });
    side("##rows", x + left + gap, w - left - gap, rows_h, [&] { home_rows(valid, again); });
}

// ---- settings: F1's pages (runtime/src/ui/settings_catalog.h), on the game folder's config.ini ----------------

using nx::ui::Setting;
using nx::ui::SettingKind;
using nx::ui::SettingsPage;

// A setting as the game reads it: a key config.ini leaves out is the preset's (config.cpp config_load).
std::string game_setting(const std::string& key, const std::string& fallback) {
    const char* p = nx::config_preset_value(g_game_ini.get("video.preset", "custom"), key);
    return g_game_ini.get(key, p ? p : fallback);
}

// The player sets `key`: it and what follows from it (setting_changes, as F1), saved at once.
int64_t island_unix_seconds();

void store_setting(const std::string& key, const std::string& value) {
    if (key == "ui.language") return set_language(value);  // the launcher's own menu too
    // A new clock speed goes on from the island's time now, as F1's (game_clock_apply_config): stopped, at that moment.
    if (key == "game.clock_speed") {
        const int64_t at = island_unix_seconds();
        g_game_ini.set("game.time_travel_offset", std::to_string(at - int64_t(std::time(nullptr))));
        g_game_ini.set("game.clock_frozen_at", value == "0" ? std::to_string(at) : "");
    }
    for (const nx::ui::SettingChange& c : nx::ui::setting_changes(key, value, game_setting)) g_game_ini.set(c.key, c.value);
    if (!g_game_ini.save()) toast(tr("launcher.settings.save_failed"));
}

// The menu language: "auto" (the system's) or one of the menus'.
}  // namespace

void language_row() {
    Choices langs = {{"auto", tr("common.auto")}};
    for (const nx::ui::UiLanguage& l : nx::ui::ui_languages()) langs.push_back({l.code, l.native_name});
    choice_row(tr("ui.language"), nullptr, menu_language(), langs, set_language);
}

namespace {


// The size of every page (pages_user_scale); main.cpp reads it every frame.
void ui_scale_row() {
    choice_row(tr("ui.scale"), tr("ui.scale.desc"), settings().get("launcher.ui_scale", "100"),
               nx::ui::theme_user_scales(), [](const std::string& v) {
                   settings().set("launcher.ui_scale", v);
                   settings().save();
               });
}


// An int setting on a slider, as F1's: saved when a drag or a step ends. Returns whether it has the focus.
bool slider_value(const std::string& key, int lo, int hi, const char* fallback, const char* fmt, float w, float h) {
    const std::string text = game_setting(key, "");
    int v = std::atoi(text.empty() ? fallback : text.c_str());
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + (h - ImGui::GetFrameHeight()) * 0.5f));
    const bool changed = nx::ui::hz_slider("##s", v, lo, hi, fmt, w, true, g_scale);
    nav_item();
    const bool focused = nav_focused();
    g_value_focused |= focused;
    if (changed) g_game_ini.set(key, std::to_string(v));
    if ((ImGui::IsItemDeactivatedAfterEdit() || (changed && !ImGui::IsItemActive())) && !g_game_ini.save())
        toast(tr("launcher.settings.save_failed"));
    return focused;
}

// A volume as F1's: a click on the speaker before it, or A on the slider, mutes it (mute_key) and keeps the value.
bool volume_value(const Setting& s, float w, float h) {
    const bool muted = nx::ui::setting_on(game_setting, s.mute_key, false);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    const bool clicked = ImGui::InvisibleButton("##mute", ImVec2(h, h));
    draw_icon(ImGui::GetWindowDrawList(), muted ? nx::ui::kIconSpeakerOff : nx::ui::kIconSpeaker,
              ImVec2(p.x + h * 0.5f, p.y + h * 0.5f), h * 0.32f, ImGui::IsItemHovered() ? kBlue : muted ? kDanger : kInk);
    ImGui::SetCursorScreenPos(ImVec2(p.x + h + gap, p.y));
    if (muted) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * 0.5f);
    const bool focused = slider_value(s.key, 0, 100, s.fallback, "%d%%", w - h - gap, h);
    if (muted) ImGui::PopStyleVar();
    if (clicked || (focused && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false) ||
                                ImGui::IsKeyPressed(ImGuiKey_Enter, false))))
        store_setting(s.mute_key, muted ? "0" : "1");
    return focused;
}

bool g_show_advanced = false;  // the Video tab's Advanced switch: this session only, as F1's

// A computer's open tab says it
void settings_title(const char* name) {
    if (kPhone) page_title(tr(name));
    else heading("", nullptr);
}

// A page of the catalogue as rows; its Special rows drawn by `special` (or left out).
void draw_settings(SettingsPage page, const std::function<void(const Setting&)>& special) {
    for (const Setting& s : nx::ui::settings_page(page)) {
        if (s.shown && !s.shown(game_setting)) continue;
        const char* desc_key = s.desc_of ? s.desc_of(game_setting) : s.desc;
        const char* label = s.label ? tr(s.label) : "";
        const char* desc = desc_key ? tr(desc_key) : nullptr;
        switch (s.kind) {
            case SettingKind::Section:
                if (std::strcmp(s.key, "online.section.room") == 0) space(26);  // its first row says it
                else if (kPhone && std::strcmp(s.key, "online.section.rustendo") == 0) break;  // online_server_rows
                else if (kPhone && std::strcmp(s.key, "launcher.section") == 0) section_line(tr(s.key), {current_version()});
                else if (std::strcmp(s.key, "tab.online") != 0) section_line(tr(s.key));  // the open tab does
                break;
            case SettingKind::Choice:
                choice_row(label, desc, game_setting(s.key, s.fallback), s.choices(game_setting),
                           [&](const std::string& v) { store_setting(s.key, v); });
                break;
            case SettingKind::Toggle: {
                bool on = nx::ui::setting_on(game_setting, s.key, *s.fallback == '1');
                if (on_off_row(label, desc, &on)) store_setting(s.key, on ? "1" : "0");
                break;
            }
            case SettingKind::Slider:
                setting_line(label, desc, [&](float w, float h, bool) {
                    return slider_value(s.key, s.lo, s.hi, s.fallback, s.fmt, w, h);
                });
                break;
            case SettingKind::Volume:
                setting_line(label, desc, [&](float w, float h, bool) { return volume_value(s, w, h); });
                break;
            case SettingKind::Advanced:
                on_off_row(label, desc, &g_show_advanced);
                if (!g_show_advanced) return;
                break;
            case SettingKind::Special: special(s); break;
        }
    }
}

// The island's time while the game is closed, as the game takes it up (game_clock.cpp game_clock_apply_config):
// a stopped clock at game.clock_frozen_at, else the computer's clock plus game.time_travel_offset.
int64_t island_unix_seconds() {
    const int64_t real = int64_t(std::time(nullptr));
    const int64_t offset = std::strtoll(g_game_ini.get("game.time_travel_offset", "0").c_str(), nullptr, 10);
    const std::string frozen = g_game_ini.get("game.clock_frozen_at");
    if (g_game_ini.get("game.clock_speed", "1") == "0" && !frozen.empty()) return std::strtoll(frozen.c_str(), nullptr, 10);
    return real + offset;
}

// The island set to `tm` (local time), as F1's date and time rows (game_clock_set_offset).
void set_island_time(std::tm tm) {
    tm.tm_isdst = -1;
    const int64_t at = int64_t(std::mktime(&tm)), real = int64_t(std::time(nullptr));
    g_game_ini.set("game.time_travel_offset", std::to_string(at - real));
    if (g_game_ini.get("game.clock_speed", "1") == "0") g_game_ini.set("game.clock_frozen_at", std::to_string(at));
    if (!g_game_ini.save()) toast(tr("launcher.settings.save_failed"));
}

std::tm island_tm() { return nx::ui::local_time(std::time_t(island_unix_seconds())); }

// One part of the island's date or time (day, month, ...): its numbers as a choice.
bool time_part(const char* id, int value, int lo, int hi, const char* fmt, float w, float h, int std::tm::*field,
               int base = 0) {
    Choices numbers;
    char text[16];
    for (int n = lo; n <= hi; n++) std::snprintf(text, sizeof text, fmt, n), numbers.push_back({std::to_string(n), text});
    ImGui::PushID(id);
    const bool focused = choice_value(std::to_string(value), numbers, w, h, false, [&](const std::string& v) {
        std::tm tm = island_tm();
        tm.*field = std::atoi(v.c_str()) - base;
        tm.tm_mday = std::min(tm.tm_mday, nx::ui::days_in_month(tm.tm_year + 1900, tm.tm_mon + 1));  // 31 March -> February
        set_island_time(tm);
    });
    ImGui::PopID();
    return focused;
}

// The launcher's own settings (launcher.ini) and its shader build before play (config.ini); F1 shows them too.
void launcher_rows() {
    if (kPhone) {
        bool quick = quick_play_on();
        if (on_off_row(tr("launcher.quick_play"), tr("launcher.quick_play.desc"), &quick)) save_game_ini("launcher.quick_play", quick ? "1" : "0");
        return;
    }
    // Read by play(), not by the game: the builder runs before it (shader_popup).
    bool precompile = g_game_ini.get("video.precompile_shaders", "1") != "0";
    if (on_off_row(tr("launcher.settings.precompile"), tr("launcher.settings.precompile.desc"), &precompile)) {
        g_game_ini.set("video.precompile_shaders", precompile ? "1" : "0");
        if (!g_game_ini.save()) toast(tr("launcher.settings.save_failed"));
    }
    // The launcher's own: new releases looked for at each start (launcher.ini), and the version in use.
    {
        Ini& li = settings();
        if (updated_elsewhere()) {
            text_small(tr("launcher.update.recomplauncher"));
        } else {
            bool check = li.get("launcher.update_check", "1") != "0";
            if (on_off_row(tr("launcher.update.check"), nullptr, &check)) {
                li.set("launcher.update_check", check ? "1" : "0");
                li.save();
                if (check) update_check_start();
            }
        }
        // The game folder's, not launcher.ini's: RecompLauncher's settings write it (recomplauncher.json).
        bool quick = quick_play_on();
        if (on_off_row(tr("launcher.quick_play"), tr("launcher.quick_play.desc"), &quick)) {
            g_game_ini.set("launcher.quick_play", quick ? "1" : "0");
            if (!g_game_ini.save()) toast(tr("launcher.settings.save_failed"));
        }
        bool fullscreen = li.get("launcher.fullscreen", "0") == "1";
        bool fullscreen_changed = on_off_row(tr("launcher.fullscreen"), nullptr, &fullscreen);
        if (fullscreen_changed) {
            if (SDL_SetWindowFullscreen(g_window, fullscreen)) {
                li.set("launcher.fullscreen", fullscreen ? "1" : "0");
                if (!li.save()) toast(tr("launcher.settings.save_failed"));
            } else {
                toast(SDL_GetError());
            }
        }
        const UpdateInfo u = update_info();
        std::string ver = trf("launcher.version", current_version());
        if (u.done) ver += "  ·  " + (u.available ? trf("launcher.update.newer", u.version) : std::string(tr("launcher.update.latest")));
        ImGui::Dummy(ImVec2(0, S(6)));
        text_small(ver.c_str());
    }
}

void page_game() {
    settings_title("tab.game");
    draw_settings(SettingsPage::Game, [](const Setting& s) {
        const std::string name = s.key;
        const float gap = S(8);
        if (name == "launcher") return launcher_rows();
        if (name == "ui_scale") {
            ui_scale_row();
        } else if (name == "ptbr_note") {
            // The translation in the game folder, or in the package's mods/, which the game copies there as it starts
            // (mod_fetch.cpp); the language turns it on (config.cpp).
            const char* base = SDL_GetBasePath();
            const bool ptbr =
                is_dir(g_build.data + "/mods/ptbr/romfs") || (base && is_dir(std::string(base) + "mods/ptbr/romfs"));
            ImGui::PushTextWrapPos(0);
            ImGui::TextColored(col4(ptbr ? kInkSoft : kDanger), "%s",
                               tr(ptbr ? "game.language.ptbr_note" : "game.language.ptbr_missing"));
            ImGui::PopTextWrapPos();
        } else if (name == "time_date") {
            const std::tm tm = island_tm();
            setting_line(tr(s.label), nullptr, [&](float w, float h, bool) {
                const float part = (w - gap * 2) / 3;
                const int year = tm.tm_year + 1900, month = tm.tm_mon + 1;
                bool focused = time_part("day", tm.tm_mday, 1, nx::ui::days_in_month(year, month), "%02d", part, h, &std::tm::tm_mday);
                ImGui::SameLine(0, gap);
                focused |= time_part("month", month, 1, 12, "%02d", part, h, &std::tm::tm_mon, 1);
                ImGui::SameLine(0, gap);
                focused |= time_part("year", year, 2000, 2060, "%d", part, h, &std::tm::tm_year, 1900);
                return focused;
            });
        } else if (name == "time_time") {
            const std::tm tm = island_tm();
            setting_line(tr(s.label), nullptr, [&](float w, float h, bool) {
                const float part = (w - gap) / 2;
                bool focused = time_part("hour", tm.tm_hour, 0, 23, "%02d", part, h, &std::tm::tm_hour);
                ImGui::SameLine(0, gap);
                focused |= time_part("minute", tm.tm_min, 0, 59, "%02d", part, h, &std::tm::tm_min);
                return focused;
            });
        } else if (name == "time_now") {
            const std::tm tm = island_tm();
            char when[64];
            std::snprintf(when, sizeof when, "%04d-%02d-%02d %02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                          tm.tm_hour, tm.tm_min);
            ImGui::PushTextWrapPos(0);
            ImGui::TextColored(col4(kInkSoft), "%s", trf("game.time_travel.island_now", when).c_str());
            ImGui::PopTextWrapPos();
        }
    });
}

void page_video() {
    settings_title("tab.video");
    draw_settings(SettingsPage::Video, [](const Setting& s) {
        if (std::string(s.key) != "aa") return;  // the picture's size now: the running game's (F1)
        // DLSS on the GPU the game last ran on (video.gpu_vendor, nvn_vk.cpp)
        const std::string method = nx::ui::aa_method(game_setting);
        const bool nvidia = g_game_ini.get("video.gpu_vendor") == "nvidia";
        choice_row(tr(s.label), tr(s.desc), method, nx::ui::aa_methods(method, nvidia), [](const std::string& m) {
            for (const auto& [k, v] : nx::ui::aa_changes(m, game_setting)) store_setting(k, v);
        });
    });
}

void page_audio() {
    settings_title("tab.audio");
    draw_settings(SettingsPage::Audio, [](const Setting&) {});
}

// A keyboard binding waiting for its key (the Controls tab): pages_key hands it the next key pressed.
int g_capturing = -1;          // its index in kKeyBindings; -1: none
bool g_capturing_alt = false;  // for the action's second key (input.key2.<key>)
int g_captured = 0;            // the key's SDL scancode, once pressed
int g_capture_ended = -1;      // the frame a capture ended: its Escape doesn't also go back

// The key a binding names (an SDL scancode name, a US keyboard's) as the player's keyboard layout names it.
std::string key_label(const std::string& name) {
    if (name.empty()) return "-";
    const SDL_Scancode sc = SDL_GetScancodeFromName(name.c_str());
    const char* shown = sc != SDL_SCANCODE_UNKNOWN ? SDL_GetKeyName(SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false)) : "";
    return shown && *shown ? shown : name;
}

// The keyboard bindings, as F1's: each key a button that waits for the next key pressed (Escape cancels, Backspace
// clears a second key).
void key_rows() {
    using nx::ui::kKeyBindings;
    const bool cancel = g_capturing >= 0 && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
    if (g_capturing >= 0 && (g_captured || cancel)) {
        const std::string key = std::string(g_capturing_alt ? "input.key2." : "input.key.") + kKeyBindings[g_capturing].key;
        if (cancel || g_captured == SDL_SCANCODE_ESCAPE) {
        } else if (g_captured == SDL_SCANCODE_BACKSPACE && g_capturing_alt) {
            store_setting(key, "");
        } else {
            store_setting(key, SDL_GetScancodeName(SDL_Scancode(g_captured)));
        }
        g_capturing = -1, g_captured = 0, g_capture_ended = ImGui::GetFrameCount();
    }
    text_small(tr("controls.alt_key.desc"));
    for (int k = 0; k < int(std::size(kKeyBindings)); k++) {
        const nx::ui::KeyBinding& b = kKeyBindings[k];
        ImGui::PushID(k);
        setting_line(tr(b.action), nullptr, [&](float w, float h, bool) {
            bool focused = false;
            const float gap = ImGui::GetStyle().ItemSpacing.x, half = (w - gap) * 0.5f;
            const ImVec2 p = ImGui::GetCursorScreenPos();
            if (const int turns = nx::ui::key_binding_turns(b.key); turns >= 0)  // the way it moves, before the keys
                nx::ui::hz_icon(ImGui::GetWindowDrawList(), nx::ui::kIconArrow, ImVec2(p.x - S(18), p.y + h * 0.5f), S(14),
                                kInk, turns);
            for (int alt = 0; alt < 2; alt++) {
                if (alt) ImGui::SameLine(0, gap);
                if (alt && k >= nx::ui::kAltKeyBindings) break;
                ImGui::PushID(alt);
                const std::string cur = alt ? g_game_ini.get(std::string("input.key2.") + b.key, "")
                                            : g_game_ini.get(std::string("input.key.") + b.key, b.def);
                const bool waiting = g_capturing == k && g_capturing_alt == bool(alt);
                const std::string text = waiting ? tr(alt ? "controls.press_key_alt" : "controls.press_key") : key_label(cur);
                if (button(text.c_str(), waiting ? kBlue : kWhite, true, half)) g_capturing = k, g_capturing_alt = alt, g_captured = 0;
                focused |= nav_focused();
                ImGui::PopID();
            }
            return focused;
        });
        ImGui::PopID();
    }
    actions_line();
    if (button(tr("controls.reset_keys"), kWhite)) {
        for (const nx::ui::KeyBinding& b : kKeyBindings) g_game_ini.set(std::string("input.key.") + b.key, b.def);
        for (int k = 0; k < nx::ui::kAltKeyBindings; k++) g_game_ini.set(std::string("input.key2.") + kKeyBindings[k].key, "");
        toast(tr(g_game_ini.save() ? "common.saved" : "launcher.settings.save_failed"));
    }
}

void page_controls() {
    settings_title("tab.controls");
    draw_settings(SettingsPage::Controls, [](const Setting& s) {
        if (std::string(s.key) == "keys") return key_rows();
        if (std::string(s.key) == "controller") {
            int n = 0;
            std::string name;
            if (SDL_JoystickID* ids = SDL_GetGamepads(&n)) {
                if (n > 0)
                    if (const char* gp = SDL_GetGamepadNameForID(ids[0])) name = gp;
                SDL_free(ids);
            }
            setting_line(tr(s.label), nullptr, [&](float w, float h, bool) {
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const std::string shown = nx::ui::hz_fit_value(name.empty() ? tr("controls.none") : name, w, g_fonts);
                nx::ui::hz_value(p, w, h, shown.c_str(), kInk, false, g_scale, g_fonts);
                ImGui::Dummy(ImVec2(w, h));
                return false;
            });
        }
    });
}

// The phone's Settings tab: a computer has a tab for each of these.
void page_settings_list() {
    page_title(tr("launcher.settings.title"));
    static const char* const names[] = {"tab.game", "tab.video", "tab.audio", "tab.controls", "tab.online"};
    for (size_t k = 0; k < std::size(kSettingsTabs); k++)
        if (row(tr(names[k]))) open_page(kSettingsTabs[k]);
    space(20);
    if (row(tr("launcher.game_files"))) open_page(Page::GameFiles);
    if (row(tr("report.title"))) open_page(Page::Report);
    if (row(tr("launcher.credits"))) open_page(Page::Credits);
}

void page_game_files() {
    page_title(tr("launcher.game_files"));
    home_rows(true, needs_preparing());
}

void actions_settings() {
    if (kPhone) return;
    actions_line();
    align_right({tr("launcher.settings.open_data")});
    if (button(tr("launcher.settings.open_data"), kWhite)) open_folder(g_build.data);
}

// ---- online: Rustendo and local play over the network (ldn_mitm's protocol), as F1's Online page -----------------

bool g_friends_view = false;  // the Online tab shows the friends and requests instead of its rows (F1's Friends view)

// Rustendo: the account (browser sign-in); signed out, under it the live server or a custom one (domain + IP), as
// the settings screen's Online page.
void online_server_rows() {
    nx::rustendo::set_data_root(g_build.data);
    nx::rustendo::set_mode_override("rustendo");
    bool custom = g_game_ini.get("online.rustendo.custom", "0") == "1";
    nx::rustendo::set_api_override(g_game_ini.get("online.rustendo_api", ""));
    nx::rustendo::set_custom_override(custom);
    const BuildContents& c = contents();  // cached: not a scan of the game folder every frame
    if (!c.version.empty()) nx::rustendo::set_game_version(c.version);
    static double account_read = -1.0;  // the account file again once a second (a sign-in elsewhere shows up)
    if (const double now = ImGui::GetTime(); account_read < 0.0 || now - account_read >= 1.0)
        account_read = now, nx::rustendo::load_account();
    if (kPhone) {  // the account at the heading's right
        const auto account = nx::rustendo::account();
        HeadingEnd end;
        if (account.signed_in) end.text = account.username;
        else if (nx::rustendo::version_ok_for_online()) end.button = tr("launcher.online.sign_in"), end.enabled = !nx::rustendo::sign_in_busy();
        if (section_line(tr("online.section.rustendo"), end)) nx::rustendo::sign_in_start();
    }
    if (!nx::rustendo::version_ok_for_online()) {
        text_small(tr("online.rustendo.need_303"));
        return;
    }
    const char* account = tr("online.rustendo.account");
    const char* requirements = tr("online.rustendo.requirements");
    const std::string error = nx::rustendo::last_error();
    const auto acc = nx::rustendo::account();
    if (acc.signed_in) {
        std::string desc = trf("online.rustendo.signed_in", acc.username);
        if (!acc.friend_code.empty()) desc += "\n" + trf("online.rustendo.friend_code", acc.friend_code);
        desc += std::string("\n") + requirements;
        if (!error.empty()) desc += "\n" + error;
        if (button_row(account, desc.c_str(), tr("online.rustendo.sign_out"))) {
            nx::rustendo::sign_out();
            toast(tr("online.rustendo.sign_out"));
            return;
        }
        // Friends, as F1's: how many are online and the requests waiting, and their view
        const nx::rustendo::FriendLists lists = nx::rustendo::friend_lists_cached();
        int online = 0;
        for (const auto& f : lists.friends) online += f.status != 0;
        std::string fdesc = trf("online.friends.desc", std::to_string(online));
        if (!lists.incoming.empty())
            fdesc += "\n" + trf("online.friends.desc.requests", std::to_string(lists.incoming.size()));
        if (button_row(tr("online.friends"), fdesc.c_str(), tr("online.friends.open"))) g_friends_view = true;
        return;
    }
    std::string desc = requirements;
    if (!error.empty()) desc += "\n" + error;
    const bool busy = nx::rustendo::sign_in_busy();
    if (kPhone) {
        if (!error.empty()) words(error.c_str(), kDanger);
        text_small(busy ? tr("online.rustendo.signing_in") : requirements);
        space(8);
    } else if (button_row(account, desc.c_str(), tr(busy ? "online.rustendo.signing_in" : "online.rustendo.sign_in"), !busy)) {
        nx::rustendo::sign_in_start();
    }
    if (on_off_row(tr("online.rustendo.custom"), tr("online.rustendo.custom.desc"), &custom))
        save_game_ini("online.rustendo.custom", custom ? "1" : "0");
    if (!custom) return;
    static char api[160] = {}, ip[96] = {}, nat[96] = {};
    static bool loaded = false;
    if (!loaded) {
        loaded = true;
        std::snprintf(api, sizeof api, "%s", nx::rustendo::api().c_str());
        std::snprintf(ip, sizeof ip, "%s", g_game_ini.get("online.rustendo.server", "").c_str());
        std::snprintf(nat, sizeof nat, "%s", g_game_ini.get("online.rustendo.nat", "").c_str());
    }
    field_row(tr("online.rustendo.api"), tr("online.rustendo.api.desc"), "##rustendo_api", "online.rustendo_api", api,
              sizeof api);
    field_row(tr("online.rustendo.server"), tr("online.rustendo.server.desc"), "##rustendo_server",
              "online.rustendo.server", ip, sizeof ip);
    field_row(tr("online.rustendo.nat"), tr("online.rustendo.nat.desc"), "##rustendo_nat", "online.rustendo.nat", nat,
              sizeof nat);
}

// A friend as a row: the name, and at the right `state` or the request's Accept and Decline.
void friend_row(const nx::rustendo::Friend& f, const std::string& state, bool request) {
    ImGui::PushID(int(f.pid));
    setting_line(f.name.c_str(), nullptr, [&](float w, float h, bool) {
        if (!request) {
            nx::ui::hz_value(ImGui::GetCursorScreenPos(), w, h, state.c_str(), kInkSoft, false, g_scale, g_fonts);
            ImGui::Dummy(ImVec2(w, h));
            return false;
        }
        const float half = (w - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        const uint64_t pid = f.pid;
        const bool idle = !nx::ui::friend_action_busy();
        if (button(tr("online.friends.accept"), kMint, idle, half))
            nx::ui::friend_action([pid](std::string& m) { return nx::rustendo::answer_friend_request(pid, true, m); },
                                  "online.friends.accepted");
        bool focused = nav_focused();
        ImGui::SameLine();
        if (button(tr("online.friends.decline"), kWhite, idle, half))
            nx::ui::friend_action([pid](std::string& m) { return nx::rustendo::answer_friend_request(pid, false, m); },
                                  "online.friends.declined");
        return focused || nav_focused();
    });
    ImGui::PopID();
}

// F1's Friends view: a request sent by friend code, the requests waiting both ways, then the friends, online first.
void friends_rows() {
    const auto acc = nx::rustendo::account();
    if (!acc.signed_in) return void(g_friends_view = false);
    if (button_row(tr("online.friends.back"), nullptr, tr("online.friends.back"))) return void(g_friends_view = false);
    std::string add_desc = nx::ui::friend_action_note();
    if (add_desc.empty()) add_desc = trf("online.friends.add.desc", acc.friend_code.empty() ? "-" : acc.friend_code);
    static char code[40] = {};
    setting_line(tr("online.friends.add"), add_desc.c_str(), [&](float w, float, bool) {
        const char* send = tr("online.friends.send");
        const float send_w = button_width(send);
        ImGui::SetNextItemWidth(w - send_w - ImGui::GetStyle().ItemSpacing.x);
        ImGuiContext& ctx = *ImGui::GetCurrentContext();
        if (ctx.NavActivateId == ImGui::GetID("##friend_code") && ctx.NavInputSource == ImGuiInputSource_Gamepad)
            ctx.NavActivateFlags |= ImGuiActivateFlags_PreferInput;
        ImGui::InputTextWithHint("##friend_code", "SW-0000-0000-0000", code, sizeof code);
        nav_item();
        bool focused = ImGui::IsItemFocused();
        ImGui::SameLine();
        if (button(send, kMint, code[0] && !nx::ui::friend_action_busy(), send_w)) {
            const std::string c = code;
            nx::ui::friend_action([c](std::string& m) { return nx::rustendo::send_friend_request(c, m); },
                                  "online.friends.sent");
            code[0] = 0;
        }
        return focused || nav_focused();
    });
    const nx::rustendo::FriendLists lists = nx::rustendo::friend_lists_cached();
    if (!lists.loaded) return text_small(tr("online.friends.loading"));
    if (!lists.incoming.empty()) {
        section_line(tr("online.friends.incoming"));
        for (const auto& f : lists.incoming) friend_row(f, "", true);
    }
    if (!lists.outgoing.empty()) {
        section_line(tr("online.friends.outgoing"));
        for (const auto& f : lists.outgoing) friend_row(f, tr("online.friends.pending"), false);
    }
    section_line(tr("online.friends.list"));
    if (lists.friends.empty()) text_small(tr("online.friends.none"));
    std::vector<nx::rustendo::Friend> sorted = lists.friends;  // online first, then by name
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
        if ((a.status != 0) != (b.status != 0)) return a.status != 0;
        return a.name < b.name;
    });
    for (const auto& f : sorted) friend_row(f, nx::ui::friend_state(f), false);
}

void page_online() {
    settings_title(g_friends_view ? "online.friends" : "tab.online");
    if (g_friends_view) return friends_rows();
    draw_settings(SettingsPage::Online, [](const Setting& s) {
        const std::string name = s.key;
        if (name == "mode") {
            std::string mode = g_game_ini.get("online.mode", "rustendo");
            if (mode != "local") mode = "rustendo";  // a former "nextendo" too (rustendo_client.cpp mode())
            const Choices modes = {{"rustendo", tr("online.mode.rustendo")}, {"local", tr("online.mode.local")}};
            choice_row(tr(s.label), tr(s.desc), mode, modes, [](const std::string& v) { store_setting("online.mode", v); });
        } else if (name == "rustendo") {
            online_server_rows();
        } else if (name == "room") {
            const auto text_line = [](const char* key, const char* desc, ImGuiInputTextFlags flags,
                                      const char* fallback = "") {
                static std::map<std::string, std::string> loaded;  // each field's text, from the file once
                const auto it = loaded.try_emplace(key, g_game_ini.get(key, fallback)).first;
                setting_line(tr(key), desc, [&](float w, float, bool) {
                    char buf[128];
                    std::snprintf(buf, sizeof buf, "%s", it->second.c_str());
                    const std::string id = std::string("##") + key;
                    ImGui::SetNextItemWidth(w);
                    ImGuiContext& ctx = *ImGui::GetCurrentContext();
                    if (ctx.NavActivateId == ImGui::GetID(id.c_str()) && ctx.NavInputSource == ImGuiInputSource_Gamepad)
                        ctx.NavActivateFlags |= ImGuiActivateFlags_PreferInput;
                    if (ImGui::InputText(id.c_str(), buf, sizeof buf, flags)) save_game_ini(key, it->second = buf);
                    nav_item();
                    return ImGui::IsItemFocused();
                });
            };
            text_line("online.room", tr("online.room.desc"), 0);
            if (g_game_ini.get("online.room").empty()) return;
            text_line("online.room_port", tr("online.room_port.desc"), ImGuiInputTextFlags_CharsDecimal,
                      std::to_string(nx::kRoomDefaultPort).c_str());
            const std::string room_name = g_game_ini.get("online.room_name");
            const bool ok = room_name.empty() || nx::room_nickname_valid(room_name);
            text_line("online.room_name", tr(ok ? "online.room_name.desc" : "online.room.error.name_invalid"), 0);
            text_line("online.room_password", tr("online.room_password.desc"), ImGuiInputTextFlags_Password);
            // The launcher holds no connection for the game (it joins when started, or from F1's Join): Test joins and
            // leaves at once, to check the settings.
            const nx::RoomStatus test = nx::room_test_result();
            std::string arg;
            const std::string text = test.state == nx::RoomState::Off ? std::string(tr("online.room.test.desc"))
                                   : test.state == nx::RoomState::Joined
                                       ? trf("online.room.test.ok", (nx::room_status_key(test, arg), arg))
                                       : trf(nx::room_status_key(test, arg), arg);
            setting_line(tr("online.room.test"), text.c_str(), [&](float w, float, bool) {
                const bool busy = test.state == nx::RoomState::Joining;
                if (button(tr(busy ? "online.room.joining" : "online.room.test.button"), kMint, !busy, w)) {
                    const std::string port = g_game_ini.get("online.room_port", std::to_string(nx::kRoomDefaultPort));
                    nx::room_test_start(g_game_ini.get("online.room"), std::atoi(port.c_str()),
                                        g_game_ini.get("online.room_name"), g_game_ini.get("online.room_password"));
                }
                return nav_focused();
            });
        } else if (name == "local_enabled") {
            bool on = g_game_ini.get("online.enabled", "0") == "1";
            if (on_off_row(tr(s.label), tr(s.desc), &on)) store_setting("online.enabled", on ? "1" : "0");
        } else if (name == "local") {
            if (static const std::string address = nx::ip_text(nx::local_address()); !address.empty()) {
                static bool shown = false;
                // The address in the row itself, as F1's: the footer shows the explanation only while the row is lit.
                setting_line(tr("online.address"), tr("online.address.desc"), [&](float w, float, bool) {
                    const char* dots = "\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2";
                    const char* text = shown ? address.c_str() : dots;
                    const float sp = ImGui::GetStyle().ItemSpacing.x;
                    const float tw = std::max(ImGui::CalcTextSize(address.c_str()).x, ImGui::CalcTextSize(dots).x);
                    const float half = (w - tw - 2 * sp) * 0.5f;
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted(text);
                    ImGui::SameLine(0, sp + tw - ImGui::CalcTextSize(text).x);  // the buttons stay put as it shows or hides
                    if (button(tr(shown ? "online.hide" : "online.show"), kMint, true, half)) shown = !shown;
                    bool focused = nav_focused();
                    ImGui::SameLine();
                    if (button(tr("online.copy"), kMint, true, half)) {
                        ImGui::SetClipboardText(address.c_str());
                        toast(tr("online.copied"));
                    }
                    return focused || nav_focused();
                });
            }
            const nx::AddressResult a = nx::address_check_result();
            std::string join_text = tr("online.join.desc");
            switch (a.check) {
            case nx::AddressCheck::Running: join_text = tr("online.join.running"); break;
            case nx::AddressCheck::Bad: join_text = tr("online.join.bad"); break;
            case nx::AddressCheck::NoAnswer: join_text = tr("online.join.no_answer"); break;
            case nx::AddressCheck::Found: join_text = trf("online.join.found", a.island); break;
            case nx::AddressCheck::Idle: break;
            }
            static char join[128] = {};
            static bool loaded = false;
            if (!loaded) {
                loaded = true;
                std::snprintf(join, sizeof join, "%s", g_game_ini.get("online.join").c_str());
                nx::address_check_start(join);
            }
            // The address field, and Test beside it once there is one.
            setting_line(tr("online.join"), join_text.c_str(), [&](float w, float, bool) {
                const float test_w = join[0] ? button_width(tr("online.join.test")) : 0.0f;
                ImGui::SetNextItemWidth(join[0] ? w - test_w - ImGui::GetStyle().ItemSpacing.x : w);
                ImGuiContext& ctx = *ImGui::GetCurrentContext();
                if (ctx.NavActivateId == ImGui::GetID("##join") && ctx.NavInputSource == ImGuiInputSource_Gamepad)
                    ctx.NavActivateFlags |= ImGuiActivateFlags_PreferInput;
                if (ImGui::InputText("##join", join, sizeof join)) save_game_ini("online.join", join);
                nav_item();
                bool focused = ImGui::IsItemFocused();
                if (ImGui::IsItemDeactivatedAfterEdit()) nx::address_check_start(join);
                if (join[0]) {
                    ImGui::SameLine();
                    if (button(tr("online.join.test"), kMint, true, test_w)) nx::address_check_start(join);
                    focused |= nav_focused();
                }
                return focused;
            });
        }
    });
}

// ---- credits: contributors and libraries -------------------------------------------------------

// A credit as a row (setting_line): the name, what they did under it where it says; with a link, the whole row opens
// it and lights as a row does.
void credit_entry(const char* name, const char* desc, const char* url = nullptr) {
    ImGui::PushID(name);
    const float inset = S(26.67f), pitch = S(kPhone ? 62 : 53.33f), bar = S(49.33f);
    const float w = ImGui::GetContentRegionAvail().x, arrow = url && *url ? S(30) : 0, inner = w - arrow;
    ImFont* f = g_fonts.large ? g_fonts.large : g_body;
    const float nfs = f->FontSize * ImGui::GetIO().FontGlobalScale * (kPhone ? 0.63f : 1.0f), dfs = nfs * (kPhone ? 0.85f : 0.784f);  // the footer explanation's
    const float nh = measure(f, nfs, name, inner).y, dh = desc ? measure(f, dfs, desc, inner).y : 0;
    const float h = std::max(pitch, nh + dh + S(12));
    const ImVec2 at = ImGui::GetCursorScreenPos(), p(at.x - inset, at.y);  // the bar reaches past the text
    bool lit = false;
    if (arrow > 0) {
        ImGui::SetCursorScreenPos(p);
        if (nav_card("##link", ImVec2(w + 2 * inset, h))) SDL_OpenURL(url);
        hover_anim();
        lit = nx::ui::hz_nav_driving() ? nav_focused() : ImGui::IsItemHovered();  // one lit, as a row
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (lit) {
        const float top = h > pitch ? p.y + S(2) : p.y + (pitch - bar) * 0.5f;
        nx::ui::hz_focus_bar(dl, ImVec2(p.x, top), ImVec2(p.x + w + 2 * inset, h > pitch ? p.y + h - S(2) : top + bar),
                             g_scale);
    }
    const float y = std::round(p.y + (h - nh - dh) * 0.5f);
    dl->AddText(f, nfs, ImVec2(at.x, y), kInk, name, nullptr, inner);
    if (desc) dl->AddText(f, dfs, ImVec2(at.x, y + nh), kInkSoft, desc, nullptr, inner);
    if (arrow > 0) draw_icon(dl, nx::ui::kIconPlay, ImVec2(at.x + w - S(8), p.y + h * 0.5f), S(8), lit ? kInk : kInkSoft);
    ImGui::PopID();
    ImGui::SetCursorScreenPos(at);
    row_end(ImVec2(w, h + S(2)));
}

// Report a problem, as F1's About page: the logs of the game's last two runs from here, config.ini and the
// computer's model in a .zip on the desktop (bug_report.h), written on a thread: zipping a long log takes a moment.
void report_rows() {
    static std::atomic<int> state{0};  // 0 none, 1 writing, 2 written, 3 failed
    static std::mutex lock;
    static std::string path;  // the .zip (or folder) written, or the error
    text_small(tr(kPhone ? "launcher.report.desc.phone" : "launcher.report.desc"));
    space(6);
    const int s = state.load();
    if (s == 1) return text_small(tr("report.working"));
    if (button(tr("report.make"), kBlue)) {
        state = 1;
        std::thread([] {
            std::string error, written = nx::write_bug_report(error);
            std::lock_guard lk(lock);
            path = written.empty() ? error : written;
            state = written.empty() ? 3 : 2;
        }).detach();
    }
    std::string shown;
    {
        std::lock_guard lk(lock);
        shown = path;
    }
    if (s == 3) text_small(trf("report.failed", shown).c_str(), kDanger);
    if (s != 2) return;
    text_small(trf("report.done", shown).c_str());
    if (!kPhone) {
        if (button(tr("report.show"), kWhite)) {
            const auto dir = std::filesystem::u8path(shown).parent_path().u8string();
            open_folder(std::string(dir.begin(), dir.end()));
        }
        ImGui::SameLine();
    }
    if (button(tr("report.github"), kWhite)) SDL_OpenURL("https://github.com/ProjectHorizons/Horizons/issues/new");
}

void page_credits() {
    settings_title("launcher.credits");
    // The people: their GitHub names; only the creators and Project Dodo's say what they are
    credit_entry("SirOMGitsYOU", tr("launcher.credits.contrib.siromgitsyou"), "https://github.com/SirOMGitsYOU");
    credit_entry("Rafacasari", tr("launcher.credits.contrib.rafacasari"), "https://github.com/Rafacasari");
    credit_entry("Nycolazs", tr("launcher.credits.contrib.nycolazs"), "https://github.com/Nycolazs");
    credit_entry("erickgodev", nullptr, "https://github.com/erickgodev");
    credit_entry("vzeol", nullptr, "https://github.com/vzeol");
    credit_entry("YaBoi69er", nullptr, "https://github.com/YaBoi69er");
    credit_entry("RonyNjr", nullptr, "https://github.com/RonyNjr");
    credit_entry("cashcon57", nullptr, "https://github.com/cashcon57");

    // What the packages link or carry, on any system; docs/CREDITS.md has what the project learned from
    section_line(tr("launcher.credits.libraries"));
    space(4);
    credit_entry("AMD FidelityFX", nullptr, "https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK");
    credit_entry("Capstone", nullptr, "https://www.capstone-engine.org");
    credit_entry("Dear ImGui", nullptr, "https://github.com/ocornut/imgui");
    credit_entry("ENet", nullptr, "https://github.com/lsalzman/enet");
    credit_entry("libadrenotools", nullptr, "https://github.com/bylaws/libadrenotools");
    credit_entry("libvorbis", nullptr, "https://xiph.org/vorbis");
    credit_entry("libvpx", nullptr, "https://chromium.googlesource.com/webm/libvpx");
    credit_entry("Luau", nullptr, "https://github.com/luau-lang/luau");
    credit_entry("Mbed TLS", nullptr, "https://github.com/Mbed-TLS/mbedtls");
    credit_entry("Mesa", nullptr, "https://mesa3d.org");
    credit_entry("MoltenVK", nullptr, "https://github.com/KhronosGroup/MoltenVK");
    credit_entry("NVIDIA DLSS", nullptr, "https://github.com/NVIDIA/DLSS");
    credit_entry("Ryubing", nullptr, "https://codeberg.org/Software_arch/Ryubing");
    credit_entry("SDL", nullptr, "https://github.com/libsdl-org/SDL");
    credit_entry("SPIRV-Cross", nullptr, "https://github.com/KhronosGroup/SPIRV-Cross");
    credit_entry("Vulkan Loader", nullptr, "https://github.com/KhronosGroup/Vulkan-Loader");
    credit_entry("zlib", nullptr, "https://zlib.net");
    credit_entry("Zstandard", nullptr, "https://github.com/facebook/zstd");
}

void page_report() {
    page_title(tr("report.title"));
    report_rows();
}


// ---- popups ---------------------------------------------------------------------------------------------------

// The shader cache builder that Play started (play()): its progress, then Play again. Stop keeps what it compiled
// (saved every minute); Play now stops it and starts the game.
void shader_popup() {
    if (!g_shader_open) return;
    static bool stopping = false, play_after = false;
    const ShaderBuild s = shader_build_state();
    if (s.finished && (s.exit_code == 0 || stopping)) {
        g_shader_open = false;
        const bool go = s.exit_code == 0 || play_after;
        stopping = play_after = false;
        if (go) g_shaders_ready = true, play();
        return;
    }
    ImGui::OpenPopup("shaders");
    ImGui::SetNextWindowSize(ImVec2(std::min(ImGui::GetIO().DisplaySize.x * 0.9f, S(560)), 0));
    if (!ImGui::BeginPopupModal("shaders", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) return;
    g_animating = true;  // the count moves
    ImGui::PushFont(g_title);
    ImGui::SetWindowFontScale(0.72f * g_title_em);
    ImGui::TextWrapped("%s", tr("launcher.shaders.title"));
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopFont();
    ImGui::TextWrapped("%s", tr("launcher.shaders.text"));
    ImGui::Dummy(ImVec2(0, S(6)));
    // Preparing is quick next to compiling: a tenth of the bar.
    const float part = s.total ? float(double(s.done) / double(s.total)) : 0.0f;
    const bool failed = s.finished;
    const std::string what = !s.total ? std::string(tr("launcher.shaders.starting"))
                                      : translate(s.phase == 0 ? "launcher.shaders.preparing" : "launcher.shaders.compiling",
                                                  {std::to_string(s.done), std::to_string(s.total)}, "");
    progress_bar(what.c_str(), s.phase >= 2 ? 1.0f : s.phase == 1 ? 0.1f + 0.9f * part : 0.1f * part, failed);
    if (failed) words(translate("launcher.shaders.failed", {std::to_string(s.exit_code)}, "").c_str(), kDanger);
    ImGui::Dummy(ImVec2(0, S(6)));
    if (failed) {
        if (button(tr("launcher.shaders.skip"), kOk)) g_shader_open = false, g_shaders_ready = true, play();
        ImGui::SameLine();
        if (button(tr("common.close"), kWhite)) g_shader_open = false;
    } else if (!stopping) {
        if (button(tr("launcher.stop"), kDanger)) stopping = true, shader_build_cancel();
        ImGui::SameLine();
        if (button(tr("launcher.shaders.skip"), kWhite)) stopping = play_after = true, shader_build_cancel();
    }
    if (!g_shader_open) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

}  // namespace

void ask_stop() {
    const bool preparing = prepare_running();
    ask({"", tr(preparing ? "launcher.prep.cancel_confirm" : "launcher.build.cancel_confirm"), tr("launcher.stop"),
         [preparing] { preparing ? prepare_cancel() : setup_cancel(); }});
}

namespace {


void ask_quit() {
    ask({"", tr(prepare_running() ? "launcher.prep.quit_confirm" : "launcher.quit_confirm"), tr("launcher.stop_quit"),
         [] { setup_cancel(), prepare_cancel(), g_quit_after_stop = true; }});
}

void ask_popup() {
    if (!asking()) return;
    ImGui::OpenPopup("ask");
    ImGui::SetNextWindowSize(ImVec2(std::min(ImGui::GetIO().DisplaySize.x * 0.9f, S(kPhone ? 520 : 560)), 0));
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("ask", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) return;
    if (!g_ask.title.empty()) popup_title(g_ask.title.c_str());
    if (!g_ask.text.empty()) words(g_ask.text.c_str());
    ImGui::Dummy(ImVec2(0, S(10)));
    const float gap = S(12), half = std::floor((ImGui::GetContentRegionAvail().x - gap) * 0.5f);
    // Not the press that opened the question (B on Preparing asks to stop).
    const bool escaped = !ImGui::IsWindowAppearing() && (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                                                         ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false));
    const bool no = button(g_ask.no.empty() ? tr("common.cancel") : g_ask.no.c_str(), kWhite, true, half) || escaped;
    ImGui::SetItemDefaultFocus();  // a stray A changes nothing
    ImGui::SameLine(0, gap);
    const bool yes = button(g_ask.yes.c_str(), g_ask.danger ? kDanger : kOk, true, half);
    if (yes || no) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (!yes && !no) return;
    const std::function<void()> then = std::move(g_ask.then);
    g_ask = {};
    if (yes) then();
}

void popups() {
    g_nav_section = 3;
    if (g_quit_after_stop && !setup_state().running && !prepare_running()) g_exit = true;
    if (g_rebuild_popup && g_page == Page::Home && !asking() && !g_shader_open && !update_pending() && rebuild_from_home(false)) {
        g_rebuild_popup = false;
        ask({tr("launcher.home.prepare_ask"), tr("launcher.rebuild.popup"), tr("launcher.home.prepare_yes"), [] { rebuild_from_home(true); }, false,
             tr("launcher.rebuild.later")});
    }
    ask_popup();
    shader_popup();
    g_nav_section = -1;
}

}  // namespace

// ---- entry points ---------------------------------------------------------------------------------------------

// Android starts the launcher again in the same process: nothing of the last time stays.
static void pages_reset() {
    g_page = Page::Welcome, g_build = {}, g_build_problem = "launcher.reason.none", g_game_ini = {};
    g_build_folder.clear(), g_build_stale = g_rebuild_popup = g_rebuild_notice = false;
    g_exit = g_quick_play = g_quit_after_stop = false;
    g_game = {}, g_install.clear(), g_prereqs.clear(), g_shown_game.clear(), g_shown_install.clear();
    g_ask = {}, g_opening_since = -1, g_shader_open = g_shaders_ready = false;
    g_show_advanced = g_friends_view = false, g_capturing = -1, g_captured = 0, g_capture_ended = -1;
    g_banner.clear(), g_toast.clear(), g_toast_until = 0, g_nav_items.clear(), g_nav_section = -1;
    library_reset(), search_again();
}

void pages_init(SDL_Window* window, bool discord_join) {
    pages_reset();
    g_window = window;
    nx::ui::g_hz_touch = kPhone;
    Ini& s = settings();
    g_install = s.get("launcher.install", default_install_dir());
    if (std::string g = s.get("files.game"); is_dir(g)) set_item(g_game, Kind::Game, g);
    g_shown_game = g_game.path, g_shown_install = g_install;
    std::string build = s.get("launcher.build");
#if defined(__ANDROID__)
    if (const std::string saved = saved_game_folder(); !saved.empty()) build = saved;  // what the game reads too
#endif
    if (!build.empty()) {
        set_build(build, false);
        load_game_ini();
        g_page = Page::Home;
    }
    // A version other than the last one that ran: updated, here or by hand. Without one stored, a launcher from before
    // this check ran if a game folder is set.
    if (const std::string last = s.get("launcher.last_version"); last != current_version()) {
        if (!last.empty() || !build.empty()) s.set("launcher.rebuild_notice", "1");
        s.set("launcher.last_version", current_version());
        s.save();
        g_rebuild_popup = !kPhone && s.get("launcher.rebuild_notice") == "1";
    }
    // over an hour on a phone: asked only when the game folder can't be played without (g_build_stale)
    g_rebuild_notice = !kPhone && s.get("launcher.rebuild_notice") == "1";
    // Started by RecompLauncher (recomplauncher.json): its game folder, not remembered over the player's own.
    // SDL_getenv: UTF-8 on Windows too.
    if (const char* root = SDL_getenv("NX_DATA_ROOT"); updated_elsewhere() && root && is_dir(root)) {
        set_build(root, false);
        load_game_ini();
        g_page = Page::Home;
    }
    // Tests: a page directly (main.cpp).
    if (const char* p = std::getenv("NX_LAUNCHER_PAGE"); !p) {
        // a friend's game to join waits for no preparation: its picks stay for the next start
        if (!updated_elsewhere() && !(discord_join && *g_build_problem == 0)) prep_resume();
    } else {
        std::string n = p;
        if (n == "welcome" || n == "source") g_page = Page::Welcome;
        if (n == "files") g_page = Page::Files;
        if (n == "install") g_prereqs = check_prerequisites(g_install), g_page = Page::Install;
        if (n == "build") start_setup(false);
        if (n == "home") g_page = Page::Home;
        test_page(n);
        if (n == "settings" || n == "game") g_page = Page::Game;
        if (n == "video") g_page = Page::Video;
        if (n == "audio") g_page = Page::Audio;
        if (n == "controls") g_page = Page::Controls;
        if (n == "credits") g_page = Page::Credits;
        if (n == "list") g_page = Page::SettingsList;
        if (n == "game_files") g_page = Page::GameFiles;
        if (n == "report") g_page = Page::Report;
        if (n == "online") g_page = Page::Online;
        // a folder chosen as the game folder (NX_LAUNCHER_PICK), as the welcome page's card or a drop gives it
        if (const char* f = std::getenv("NX_LAUNCHER_PICK"); n == "choose" && f) g_page = Page::Welcome, use_build_folder(f);
        // the prepare page with NX_LAUNCHER_PREPARE_IN (folders, ';' between), _DLC, _OUT; "preparing": started at once
        if (n == "prepare" || n == "preparing") {
            auto list = [](const char* v) {
                std::vector<std::string> out;
                for (std::string t = v ? v : ""; !t.empty();) {
                    const size_t c = t.find(';');
                    if (c) out.push_back(t.substr(0, c));
                    t = c == std::string::npos ? std::string() : t.substr(c + 1);
                }
                return out;
            };
            const char* o = std::getenv("NX_LAUNCHER_PREPARE_OUT");
            prep_open(list(std::getenv("NX_LAUNCHER_PREPARE_IN")), o ? o : "", false, Page::Welcome);
            for (const std::string& d : list(std::getenv("NX_LAUNCHER_PREPARE_DLC"))) prep_take_addon(d);
            if (n == "preparing") prep_start();
        }
    }
    // A friend's Join on Discord with the game closed (discord_url.h): the game, once started, gets the join from Discord.
    // A game already running gets it itself: a second would only wait for the first one's saves.
    if (discord_join && g_page == Page::Home && !*g_build_problem) {
        nx::SaveLock running;
        if (running.take(g_build.data, false, 0) == nx::SaveLock::Result::Busy) {
            nx::log("discord: a join with a game already running: left to it");
            g_exit = true;
        } else {
            running.release();
            play();
        }
    } else if (quick_play_on() && !std::getenv("NX_LAUNCHER_PAGE") &&
               g_page == Page::Home && !*g_build_problem && !g_build_stale && !g_rebuild_notice) {
        g_quick_play = true;  // a folder to prepare or rebuild again stays on the launcher
    }
#if defined(__ANDROID__)
    const std::string why = android_opened_for();
    if (why == "pick") {
        g_quick_play = false;
        if (!prepare_running()) pick(kPickBuild);
    } else if (why.rfind("error:", 0) == 0) {
        g_quick_play = false;
        launch_refused(why.substr(6));
    } else if (why == "play" && g_page == Page::Home && !*g_build_problem) {
        g_quick_play = true;
    } else if (!build.empty() && *g_build_problem && !can_read(build)) {
        android_use(kPickBuild, build);
    }
#endif
}

void pages_key(int scancode) {
    if (g_capturing >= 0 && !g_captured) g_captured = scancode;
}

void pages_drop(const std::string& path) {
    if (g_page == Page::Build || g_page == Page::Preparing || asking() || g_shader_open) return;
    if (within(g_page, Page::Mods)) return open_page(Page::Mods), import_mod_file(path);
    if (within(g_page, Page::Saves)) return open_page(Page::Saves), import_new_save(path);
    if (g_page == Page::AddOns && g_can_add && (is_dir(path) || is_game_file(path))) return take_add_on({path});
    if (g_page == Page::Prepare || (is_game_file(path) && prepare_built())) return prep_take({path});
    if (is_dir(path)) {
        Build b;
        Kind kind;
        const bool game = g_page == Page::Files || (player_beside().empty() && *find_build(path, b) &&
                                                    classify_file(path, kind) && kind == Kind::Game);
        if (!game) return use_build_folder(path);
        use_game_folder(path);
        g_page = Page::Files;
        return;
    }
    g_banner = trf("launcher.err.drop", file_name(path));
}

void pages_close_requested() {
    if (kPhone) return void(g_exit = true);  // the system closes it; a preparation goes on
    if (update_progress().stage == UpdateStage::Installing) return;  // a moment: the files are being swapped
    if (setup_state().running || prepare_running())
        ask_quit();
    else
        shader_build_cancel(), g_exit = true;  // the builder has saved what it compiled each minute
}

bool pages_closing() { return g_exit; }

float pages_user_scale() { return nx::ui::theme_user_scale(settings().get("launcher.ui_scale", "100")); }

bool pages_busy() {
    return g_animating || setup_state().running || prepare_running() || probe_busy() || ImGui::GetTime() < g_toast_until ||
           g_opening_since >= 0;
}

// What B (Escape) does on the page, its key guide's label; nullptr: nothing (no guide).
const char* back_label() {
    switch (g_page) {
        case Page::Home: return nullptr;
        case Page::Welcome: return settings().get("launcher.build").empty() ? nullptr : tr("common.back");
        case Page::Build: return setup_state().running ? tr("launcher.stop") : tr("common.back");
        case Page::Preparing: return prepare_running() ? tr("launcher.stop") : tr("common.back");
        default: return tr("common.back");
    }
}

bool can_go_back() { return parent_of(g_page) != g_page || step_of(g_page) >= 0; }

void go_back() {
    if (!back_label()) {
#if defined(__ANDROID__)
        to_background();
#endif
        return;
    }
    if (g_page == Page::Online && g_friends_view) return void(g_friends_view = false);  // the Friends view first
    if (parent_of(g_page) != g_page) g_page = parent_of(g_page);
    else switch (g_page) {
        case Page::Welcome: case Page::Game: case Page::Video: case Page::Audio: case Page::Controls: case Page::Online:
        case Page::Credits: case Page::Mods: case Page::Saves: case Page::SettingsList:
            g_page = Page::Home;
            break;
        case Page::Files: case Page::Install: case Page::Build: setup_back(); break;
        case Page::Prepare: case Page::Preparing: prep_back(); break;
        default: break;
    }
}

// The footer, as F1's (docs/UI_DESIGN.md, The footer): from the right what A does, Back (B) where it leads somewhere,
// Quit (the controller's minus); at the left the lit row's explanation, else a notice. Returns how far a long one
// reaches above the footer: the page ends above it from the next frame.
float footer(const nx::ui::HzRect& in, float guide_y, float footer_top, bool controller) {
    const Keys k = keys(controller);
    float right = in.max.x - S(26.67f), w = 0;
    nx::ui::hz_key_guide(k.ok, nx::ui::choose_label().c_str(), ImVec2(right, guide_y), g_scale, g_fonts, &w);
    right -= w + S(6);
    if (const char* back = back_label()) {
        if (nx::ui::hz_key_guide(k.back, back, ImVec2(right, guide_y), g_scale, g_fonts, &w)) go_back();
        right -= w + S(6);
    }
    right -= S(20);  // apart from what the page's keys do
    const bool minus = ImGui::IsKeyPressed(ImGuiKey_GamepadBack, false) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    if (nx::ui::hz_key_guide(k.quit, tr("launcher.quit"), ImVec2(right, guide_y), g_scale, g_fonts, &w, true) || minus)
        pages_close_requested();
    nav_item();
    right -= w + S(6);
    std::string msg = g_footer;
    ImU32 col = kInkSoft;
    if (ImGui::GetTime() < g_toast_until) msg = g_toast, col = kMint;
    if (msg.empty()) return 0;
    // Two lines fit: a longer text gets smaller until it fits them, down to the body's 20 px; past that it grows up.
    ImFont* f = g_fonts.large ? g_fonts.large : g_body;
    const float x = in.min.x + S(26.67f), wrap = right - S(18) - x;
    const float normal = f->FontSize * ImGui::GetIO().FontGlobalScale * 0.784f, room = normal * 2, least = S(20);
    float fs = normal;
    ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, wrap, msg.c_str());
    while (ts.y > room && fs > least) {
        fs = std::max(least, fs * 0.92f);
        ts = f->CalcTextSizeA(fs, FLT_MAX, wrap, msg.c_str());
    }
    const float y = ts.y > room ? in.max.y - S(8) - ts.y : std::round(guide_y - ts.y * 0.5f);
    ImGui::GetWindowDrawList()->AddText(f, fs, ImVec2(x, std::round(y)), col, msg.c_str(), nullptr, wrap);
    return std::max(0.0f, footer_top - (y - S(8)));
}

bool pages_draw(float scale, const nx::ui::ThemeFonts& fonts) {
    g_animating = false;
    g_value_focused = false;
    g_scale = scale, g_body = ImGui::GetFont(), g_fonts = fonts;
    const bool nunito = fonts.large && fonts.large != fonts.body;  // else the fonts fell back (theme_build_fonts)
    g_title = nunito ? fonts.large : fonts.title, g_title_em = nunito ? 33.8f / 42.0f : 1.0f;
    ImGuiIO& io = ImGui::GetIO();
    ImGuiContext& ctx = *ImGui::GetCurrentContext();
    static bool controller_navigation = false, controller_connected = false, popup_last_frame = false;
    static bool nav_page_valid = false;
    static Page nav_page = Page::Welcome;
    static ImGuiID saved_focus[int(Page::Count)] = {};
    const bool connected = (io.BackendFlags & ImGuiBackendFlags_HasGamepad) != 0;
    if (connected && !controller_connected) controller_navigation = true;
    if (!connected) controller_navigation = false;
    controller_connected = connected;
    if (ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1)) controller_navigation = false;
    for (int key = ImGuiKey_GamepadStart; key <= ImGuiKey_GamepadRStickDown; ++key)
        if (ImGui::IsKeyPressed(ImGuiKey(key), false)) controller_navigation = true;
    const bool popup_before = popup_last_frame || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) || asking() ||
                              g_shader_open;
    auto direction = [](ImGuiKey dpad, ImGuiKey stick) {
        return ImGui::IsKeyPressed(dpad, true) || ImGui::IsKeyPressed(stick, true);
    };
    const int dx = int(direction(ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickRight)) -
                   int(direction(ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadLStickLeft));
    const int dy = int(direction(ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadLStickDown)) -
                   int(direction(ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadLStickUp));
    const auto popup_wanted = [] { return asking() || g_shader_open; };
    const bool popup_requested = popup_wanted();
    const bool move = controller_navigation && (!popup_before || popup_requested) && ctx.ActiveId == 0 && (dx || dy);
    if (move) ImGui::NavMoveRequestCancel();
    static bool first = true;
    if (first) {
        first = false;
        update_check_start();
    }
    // Quick play waits for the update check (when update_check_start runs one); a new release stays on the launcher.
    if (g_quick_play) {
        const UpdateInfo u = update_info();
        if (u.done || updated_elsewhere() || settings().get("launcher.update_check", "1") == "0") {
            g_quick_play = false;
            if (!u.available) play();
        }
    }
    apply_picks();
    if (prepare_running()) prepare_state();  // follows the job (its end) whatever the page
    const bool b_pressed = ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    if (b_pressed && !popup_before && ctx.ActiveId == 0 && g_capturing < 0 && g_capture_ended != ImGui::GetFrameCount()) go_back();
    ImVec2 ds = io.DisplaySize;
    g_portrait = ds.x < ds.y * 1.2f;
    // The settings screen's card (docs/UI_DESIGN.md) as the whole window, without its frame; the header 160 px.
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    const bool phone_tabs = kPhone && *g_build_problem == 0 && step_of(g_page) < 0 && g_page != Page::Welcome;
    const float header_h = kPhone ? 0 : S(160);
    const nx::ui::HzRect in = kPhone ? phone_frame(phone_tabs) : nx::ui::hz_card(bg, ImVec2(0, 0), ds, header_h, scale, false);
    g_animating = true;  // its clouds drift
    if (!popup_before && ctx.ActiveId == 0) {  // the shoulder buttons (PgUp / PgDn) change the tab
        const std::vector<Page> pages = tab_pages();
        const auto at = std::find(pages.begin(), pages.end(), tab_of(g_page));
        const int step = int(ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) || ImGui::IsKeyPressed(ImGuiKey_PageDown, false)) -
                         int(ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) || ImGui::IsKeyPressed(ImGuiKey_PageUp, false));
        if (at != pages.end() && step)
            open_tab(pages[size_t((int(at - pages.begin()) + step + int(pages.size())) % int(pages.size()))]);
    }
    if (!kPhone) card_header(in, header_h, connected);
    g_card_right = in.max.x - S(26.67f);
    const ImVec2 pos(in.min.x, in.min.y + header_h), size(in.max.x - in.min.x, in.max.y - in.min.y - header_h);
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(g_portrait ? 14 : 26.67f), S(14)));
    ImGui::Begin("##launcher", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleVar();
    const Page drawn_page = g_page;
    static Page page_before = Page::Count;
    static std::string banner_shown;
    // an error stays on its page, one about the islands on Home and theirs
    if (g_page != page_before && g_banner == banner_shown &&
        !(g_profiles_notice && (g_page == Page::Home || within(g_page, Page::Saves))))
        g_banner.clear(), g_profiles_notice = false;
    const bool opened = g_page != page_before && parent_of(g_page) == page_before;
    page_before = g_page, banner_shown = g_banner;
    g_nav_items.clear();
    g_nav_section = 0;
    // The footer as F1's: its key guides' centre 33.3 px above the card's inner bottom, the page ending 33 px over it.
    const float guide_y = in.max.y - S(33.3f), footer_top = kPhone ? in.max.y : guide_y - S(33);
    static float footer_extra = 0;  // a long explanation's lines above the footer (last frame's): the page ends above
    g_footer.clear();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    // A page that overflows by a few pixels only (rounding, the buttons' lip) does not scroll: the wheel would move
    // the page by that much with nothing to see. It grows by them instead, into the 33 px over the footer, so its end
    // is not cut. Its overflow from the last frame.
    static float overflow[int(Page::Count)] = {};
    const bool still = overflow[int(g_page)] < S(12);
    const float grow = still ? overflow[int(g_page)] : 0;
    // As the settings screen's page: one column as wide as the reference's (853 px), centred, at least 80 px from the
    // sides; its rows reach setting_line's inset past the text on either side (setting_line). Home, its two panels side by side,
    // takes the whole width.
    {
        const float w = in.max.x - in.min.x;
        const bool panels = g_page == Page::Home && *g_build_problem == 0;  // without a build Home is the Welcome's
        const float list_w = panels || (kPhone && g_portrait) ? w : std::min(S(kPhone ? 900 : 853.33f), w - 2 * S(80));
        const float pad = std::max(S(24), (w - list_w) * 0.5f) - ImGui::GetStyle().WindowPadding.x + S(26.67f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, 0));
    }
    ImGui::PushID(int(g_page));  // each page keeps its own place
    if (opened) ImGui::SetNextWindowScroll(ImVec2(0, 0));
    ImGui::BeginChild("##page", ImVec2(0, std::max(S(40), footer_top - footer_extra + grow - ImGui::GetCursorScreenPos().y)),
                      ImGuiChildFlags_NavFlattened | ImGuiChildFlags_AlwaysUseWindowPadding,
                      still ? ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoScrollbar : ImGuiWindowFlags_None);
    ImGui::PopStyleVar();
    if (still && ImGui::GetScrollY() != 0) ImGui::SetScrollY(0);
    ImGui::PopStyleColor();
    if (!kPhone || g_portrait) ImGui::Dummy(ImVec2(0, S(11.3f)));  // as F1's page: its first line 14 + 11.3 px under the header
    g_nav_section = 1;
    const int pi = int(g_page);
    // NX_LAUNCHER_UPDATE_AUTO=1 (tests, with NX_LAUNCHER_VERSION): the update installed at once, on any page
    static const bool auto_install = std::getenv("NX_LAUNCHER_UPDATE_AUTO") != nullptr;
    if (auto_install && update_progress().stage == UpdateStage::Idle && update_can_install()) update_install_start();
    // The update in place: the new launcher started at once, unless Play has started (the launcher quits then) or a
    // preparation or build would be stopped; the notice's Restart if starting it fails.
    static bool restarted = false;
    if (!restarted && update_progress().stage == UpdateStage::Done && g_opening_since < 0 && !prepare_running() &&
        !setup_state().running)
        restarted = true, update_restart();
    if (g_page == Page::Home) update_notice(), rebuild_notice();  // above the page, which starts at the top
    switch (g_page) {
        case Page::Welcome: page_welcome(); break;
        case Page::Files: page_files(); break;
        case Page::Install: page_install(); break;
        case Page::Build: page_build(); break;
        case Page::Home: page_home(); break;
        case Page::Mods: page_mods(); break;
        case Page::ModOne: page_mod(); break;
        case Page::Saves: page_saves(); break;
        case Page::SaveOne: page_save(); break;
        case Page::SaveImport: page_save_import(); break;
        case Page::Backups: page_backups(); break;
        case Page::AddOns: page_addons(); break;
        case Page::Game: page_game(); break;
        case Page::Video: page_video(); break;
        case Page::Audio: page_audio(); break;
        case Page::Controls: page_controls(); break;
        case Page::Online: page_online(); break;
        case Page::Credits: page_credits(); break;
        case Page::Prepare: page_prepare(); break;
        case Page::Preparing: page_preparing(); break;
        case Page::SettingsList: page_settings_list(); break;
        case Page::GameFiles: page_game_files(); break;
        case Page::Report: page_report(); break;
        default: break;
    }
    switch (g_page) {  // the page's own buttons, at its end
        case Page::Game: actions_settings(); break;
        default: break;
    }
    static const char* scroll = std::getenv("NX_LAUNCHER_SCROLL");  // tests: 0..1 of the page's scroll range
    if (scroll) ImGui::SetScrollY(ImGui::GetScrollMaxY() * float(std::atof(scroll)));
    if (kPhone) {
        space(16);
        phone_scroll();
    }
    {  // against the page's height without `grow`: else growing would undo itself the next frame
        const ImGuiWindow* page = ImGui::GetCurrentWindow();
        overflow[pi] = std::max(0.0f, page->DC.CursorMaxPos.y - page->DC.CursorStartPos.y - (page->InnerRect.GetHeight() - grow));
    }
    ImGui::EndChild();
    ImGui::PopID();
    if (kPhone) phone_over(phone_tabs);
    g_nav_section = 2;
    footer_extra = kPhone ? 0 : footer(in, guide_y, footer_top, connected);
    g_nav_section = -1;
    popups();
    if (controller_navigation && popup_wanted() && ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) &&
        drawn_page == g_page && !g_nav_items.empty()) {
        auto first_popup_item = std::find_if(g_nav_items.begin(), g_nav_items.end(), [](const NavItem& item) {
            return item.section == 3;
        });
        auto focused_popup_item = std::find_if(g_nav_items.begin(), g_nav_items.end(), [&](const NavItem& item) {
            return item.section == 3 && item.id == ctx.NavId;
        });
        if (first_popup_item != g_nav_items.end()) {
            if (focused_popup_item == g_nav_items.end())
                nav_focus(*first_popup_item);
            else if (move)
                nav_move(dx, dx ? 0 : dy, 3);
        }
    } else if ((controller_navigation || nx::ui::hz_nav_driving()) && !popup_before &&
               !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) && !popup_wanted() && drawn_page == g_page &&
               !g_nav_items.empty()) {
        const bool page_changed = !nav_page_valid || nav_page != g_page;
        auto focused = std::find_if(g_nav_items.begin(), g_nav_items.end(), [&](const NavItem& item) { return item.id == ctx.NavId; });
        if (page_changed || (controller_navigation && focused == g_nav_items.end())) {
            const ImGuiID saved = parent_of(g_page) == nav_page ? 0 : saved_focus[int(g_page)];
            auto first = std::find_if(g_nav_items.begin(), g_nav_items.end(), [saved](const NavItem& item) { return saved && item.id == saved; });
            if (first == g_nav_items.end())
                first = std::find_if(g_nav_items.begin(), g_nav_items.end(), [](const NavItem& item) { return item.primary; });
            if (first == g_nav_items.end())
                first = std::find_if(g_nav_items.begin(), g_nav_items.end(), [](const NavItem& item) { return item.section == 1; });
            if (first == g_nav_items.end()) first = g_nav_items.begin();
            nav_focus(*first);
        } else if (move && !(dx && g_value_focused)) {
            // Process one axis per press, in the direction the player chose.
            nav_move(dx, dx ? 0 : dy);
        }
        nav_page = g_page;
        nav_page_valid = true;
        saved_focus[int(g_page)] = ctx.NavId;
    }
    popup_last_frame = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) || popup_wanted();
    opening_overlay();
    ImGui::End();
    return !g_exit;
}

}  // namespace launcher

// saves.cpp's data root: its device save, the island in play here, is never offered for import.
namespace nx::plat {
std::string data_root() { return launcher::g_build.data; }
}  // namespace nx::plat

// bug_report.cpp's log: the game's last run from here (pipeline.cpp sets NX_LOG to it; the run before is its .prev).
namespace nx {
std::string log_file_path() {
#if defined(__ANDROID__)
    return launcher::g_build.data + "/nx.log";  // it opens its own there (loader.cpp)
#else
    return launcher::g_build.data + "/nx_play.log";
#endif
}
}  // namespace nx
