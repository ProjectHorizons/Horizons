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
#include "ui/settings_catalog.h"
#include "launcher.h"
#include "pages.h"
#include "rows.h"
#include "prepare_job.h"
#include "phone.h"
#if defined(__ANDROID__)
#include "android.h"
#endif

#include <SDL3/SDL.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>

#include "imgui.h"
#include "imgui_internal.h"

#include "saves/save_lock.h"
#include "saves/save_log.h"
#include "saves/save_profiles.h"
#include "saves/saves.h"

#include "ui/i18n.h"
#include "ui/theme.h"
#include "util/files.h"

namespace launcher {

Page g_page = Page::Welcome;
Build g_build;
const char* g_build_problem = "launcher.reason.none";
Ini g_game_ini;

namespace {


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

}  // namespace

SDL_Window* g_window = nullptr;
bool g_portrait = false;
bool g_exit = false;

namespace {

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

}  // namespace

// The game folder's library was built for another Project Horizons (the player would refuse it): prepared again first.
bool g_build_stale = false;

// A launcher of another version than the one that ran last (an update): its game fixes reach the game only once the
// game folder is rebuilt. Asked once in a popup, then a notice on Home until a rebuild or preparation succeeds
// (launcher.rebuild_notice, pages_init).
bool g_rebuild_popup = false, g_rebuild_notice = false;

namespace {

void rebuild_notice_done() {
    if (!g_rebuild_notice) return;
    g_rebuild_popup = g_rebuild_notice = false;
    settings().set("launcher.rebuild_notice", "0");
    settings().save();
}

}  // namespace

std::string g_build_folder;  // the last one given to set_build, valid or not

namespace {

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

}  // namespace

// The menu language: the game folder's ui.language (F1's) once there is one, launcher.ini's before (the first pages).
std::string menu_language() {
    const std::string own = settings().get("launcher.language", "auto");
    return *g_build_problem == 0 ? g_game_ini.get("ui.language", own) : own;
}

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

// On by default under RecompLauncher, which starts the launcher only to play (recomplauncher.json).
bool quick_play_on() { return g_game_ini.get("launcher.quick_play", updated_elsewhere() ? "1" : "0") == "1"; }

namespace {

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

}  // namespace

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

namespace {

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

}  // namespace

// The menu language ("auto": the system's), the game's too (F1), saved and applied at once.
void set_language(const std::string& code) {
    settings().set("launcher.language", code);
    settings().save();
    if (*g_build_problem == 0) save_game_ini("ui.language", code);
    nx::ui::ui_set_language(code.c_str());
    recheck_files();
    if (!g_prereqs.empty()) g_prereqs = check_prerequisites(g_install);
}

namespace {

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

// ---- popups ---------------------------------------------------------------------------------------------------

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

}  // namespace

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

namespace {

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

}  // namespace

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

namespace {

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

}  // namespace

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
