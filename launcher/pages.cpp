// The launcher's pages (launcher.h), in the settings screen's style (ui/theme.h).
//
//   welcome   two ways in: prepare the game from the files extracted with an emulator, or pick a game folder prepared
//             before (a release); from a checkout, set up from the game folder or pick a build folder made before
//   prepare   the preparation's picks: the extracted ExeFS and RomFS, add-on content, the game folder, the platforms and
//             60 FPS; each pick checked by prepare/io's probe (prepare_job.h), its findings shown translated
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
#include "ldn_lan.h"
#include "ldn_room.h"
#include "rustendo.h"
#include "prepare_job.h"
#include "archive.h"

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

namespace {

using nx::ui::tr;
using nx::ui::trf;

ImU32 rgb(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }
// The Horizons look (docs/UI_DESIGN.md, ui/theme.h): the page's ink and creams, the focus
// bar's orange for what is chosen; the button's teal marks what is done, its opposite red what is wrong.
const ImU32 kInk = nx::ui::kHzText, kInkSoft = nx::ui::kHzSubtext;
const ImU32 kSand = nx::ui::kHzStrip, kSandDeep = nx::ui::kHzDash, kBoard = nx::ui::kHzPage;
const ImU32 kPaper = kSand;  // cards and panels on the page
const ImU32 kOk = nx::ui::kHzTeal, kDanger = nx::ui::kHzDanger, kChosen = nx::ui::kHzBalloon;  // the one in use
const ImU32 kMint = nx::ui::kHzTabSel, kLagoonDeep = nx::ui::kHzTabSel;  // buttons, focus edges
const ImU32 kYellow = nx::ui::kHzBarA;  // chosen marks
const ImU32 kBlue = nx::ui::kHzHeader;
// The project's Discord: help, news
const char* const kDiscordUrl = "https://discord.gg/BfkxwynZBM";
const ImU32 kGrey = nx::ui::kHzDim;
const ImU32 kWhite = rgb(255, 255, 255);

ImVec4 col4(ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); }

// Every icon is ui/theme.h's: its solid picture, about 1.4 r wide.
void draw_icon(ImDrawList* dl, int icon, ImVec2 c, float r, ImU32 col) { nx::ui::theme_icon(dl, icon, c, r, col); }

enum class Page {
    Welcome, Files, Install, Build, Home, Game, Video, Audio, Controls, Online, Credits, Prepare, Preparing, Source, Count
};

// The settings tabs, as F1's (runtime/src/ui/settings_catalog.h).
constexpr Page kSettingsTabs[] = {Page::Game, Page::Video, Page::Audio, Page::Controls, Page::Online};
bool settings_tab(Page p) { return std::find(std::begin(kSettingsTabs), std::end(kSettingsTabs), p) != std::end(kSettingsTabs); }

Page g_page = Page::Welcome;

struct NavItem {
    ImGuiID id;
    ImGuiWindow* window;
    ImGuiID focus_scope;
    ImRect rect;
    int section;  // 0: header, 1: page, 2: footer
    bool primary;
    bool home_action;
};
std::vector<NavItem> g_nav_items;
int g_nav_section = -1;

void nav_item(bool primary = false, bool home_action = false) {
    if (g_nav_section < 0) return;
    ImGuiContext& ctx = *ImGui::GetCurrentContext();
    const ImGuiLastItemData& item = ctx.LastItemData;
    if (ctx.CurrentWindow->SkipItems || !item.ID || (item.ItemFlags & ImGuiItemFlags_Disabled)) return;
    g_nav_items.push_back({item.ID, ctx.CurrentWindow, ctx.CurrentFocusScopeId, item.NavRect, g_nav_section, primary, home_action});
}

void nav_focus(const NavItem& item) {
    ImGui::ClearActiveID();
    ImGui::FocusWindow(item.window);
    // Discard ImGui's pending default focus, which otherwise selects the header on the next frame.
    ImGuiContext& ctx = *ImGui::GetCurrentContext();
    ctx.NavInitRequest = false;
    ctx.NavInitRequestFromMove = false;
    ctx.NavInitResult.Clear();
    ImGui::NavMoveRequestCancel();
    ImRect relative(ImVec2(item.rect.Min.x - item.window->Pos.x, item.rect.Min.y - item.window->Pos.y),
                    ImVec2(item.rect.Max.x - item.window->Pos.x, item.rect.Max.y - item.window->Pos.y));
    ImGui::SetNavID(item.id, ImGuiNavLayer_Main, item.focus_scope, relative);
    ctx.NavIdIsAlive = true;
    ImGui::SetNavCursorVisibleAfterMove();  // the focused item lit, not the hovered one (hz_nav_driving)
    ImGui::ScrollToRectEx(item.window, item.rect, ImGuiScrollFlags_KeepVisibleEdgeY);
}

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
    if (g_page == Page::Home && (current->primary || current->home_action)) {
        if (current->primary && dy > 0) {
            auto first = std::find_if(g_nav_items.begin(), g_nav_items.end(), [](const NavItem& item) { return item.home_action; });
            if (first != g_nav_items.end()) nav_focus(*first);
            return;
        }
        const bool top = std::none_of(g_nav_items.begin(), g_nav_items.end(), [&](const NavItem& item) {
            return item.home_action && item.rect.Max.y <= current->rect.Min.y;
        });
        if (current->home_action && ((dy < 0 && top) || dx < 0)) {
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
    if (dy)
        for (const NavItem& item : g_nav_items)
            if (ahead(item) && (!row || (item.rect.GetCenter().y - row->rect.GetCenter().y) * dy < 0)) row = &item;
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
float g_scale = 1;
ImFont* g_title = nullptr;
ImFont* g_body = nullptr;
nx::ui::ThemeFonts g_fonts;  // pages_draw's
bool g_portrait = false;
bool g_exit = false;
// Quick play (launcher.quick_play in the game folder's config.ini, which RecompLauncher sets too): the game started
// at once, once the update check has answered (pages_draw).
bool g_quick_play = false;

struct Item {
    std::string path;
    FileCheck check;
};
Item g_game;
std::string g_install;
std::vector<Prereq> g_prereqs;
Build g_build;
const char* g_build_problem = "launcher.reason.none";  // "" when g_build is valid
std::vector<nx::save_profiles::ProfileInfo> g_save_profiles;
std::string g_save_profile_active;
bool g_saves_open = false;
double g_saves_since = 0;
std::string g_saves_delete_id;
std::string g_saves_partial_id;  // its save isn't whole: waits for the player's yes to start a new island
nx::save_storage::Replaced g_saves_replaced;  // the copies kept in user/replaced/
bool g_saves_import_open = false;  // Import save asked: a folder of the player's, or a save found on this computer
bool g_backups_open = false;       // Backups asked: the islands' backups, each one to restore
struct SaveScan {
    std::mutex lock;
    bool scanning = false, scanned = false;
    std::vector<nx::saves::Found> found;
};
SaveScan g_save_scan;  // saves.h's detection, on a thread of its own: mounted network drives can be slow
bool g_profiles_notice = false;  // g_banner says something about the islands: no start by itself
void select_save_profile(const std::string& id, bool start_empty = false);
std::vector<nx::mod_manager::ModInfo> g_mods;
bool g_mods_open = false;
double g_mods_since = 0;
std::string g_mods_delete_id;
std::string g_mods_consent_id;  // the mod with a script that is being turned on (the "consent_mod" popup)
std::string g_mods_rename_id;   // the mod being renamed (the "rename_mod" popup over the Mods window)
char g_mods_rename_buf[128];
bool g_mods_rename_open = false;   // open the popup on the next frame
bool g_mods_rename_focus = false;  // put the keyboard in the field on its first frame
std::string g_mods_rename_error;   // why the last try failed, shown in the popup
std::set<std::string> g_mods_expanded;  // those whose details are shown
std::string g_mods_settings_id;  // the mod whose settings are shown (the "mod_settings" popup)
bool g_mods_refresh = false;           // reload list after the grid finishes drawing
bool g_mods_refresh_wait_pad = false;  // gamepad: wait until FaceDown is released before reshuffling
void refresh_mods();
std::string g_banner;  // an error under the page title (a refused file or folder)
std::string g_toast;
std::string g_footer;  // the lit row's explanation, shown at the bottom left (as F1's)
double g_toast_until = 0;

// The cards files are given to: the files page's (the game folder) and the prepare page's (the
// keys of NSP and XCI files, the extraction, add-on content, the game folder to write). slot_target() is the file
// dialog of each.
enum Slot { kSlotGame, kSlotPrepKeys, kSlotPrepGame, kSlotPrepDlc, kSlotPrepOut, kSlotCount };
struct SlotState {
    bool open = false;         // the search's results shown
    std::vector<Found> found;  // its results
    ImVec2 min, max;           // the card on screen in the last frame, for drops
};
SlotState g_slot[kSlotCount];
bool g_dragging = false;  // files dragged over the window: the card under g_drag_pos lights up
ImVec2 g_drag_pos;
ImVec2 g_page_min, g_page_max;  // the visible part of the page (it scrolls)
float g_card_right = 0;          // a choice balloon's right edge at the least, as F1's: past the column's padding

// The prepare page takes one NX or NUP file (chosen on the source page) rather than extracted folders; or NSP and XCI
// files, after the player's keys.
bool g_prep_archive = false, g_prep_packages = false;

// File dialogs answer on their own time (and maybe on another thread): queued here, applied in the frame.
enum Target { kPickGame, kPickInstall, kPickBuild, kPickSaveImport, kPickSaveExport, kPickModImportFolder,
              kPickModImportZip, kPickPrepGame, kPickPrepDlc, kPickPrepOut, kPickPrepArchive, kPickPrepKeys,
              kPickPrepPackage, kPickPrepPackageDlc };
Target slot_target(int slot) {
    switch (slot) {
        case kSlotPrepKeys: return kPickPrepKeys;
        case kSlotPrepGame: return g_prep_packages ? kPickPrepPackage : g_prep_archive ? kPickPrepArchive : kPickPrepGame;
        case kSlotPrepDlc: return g_prep_packages ? kPickPrepPackageDlc : kPickPrepDlc;
        case kSlotPrepOut: return kPickPrepOut;
        default: return kPickGame;
    }
}
struct Picked {
    int target;
    std::vector<std::string> paths;
};
std::mutex g_pick_lock;
std::vector<Picked> g_picked;

// Build page.
std::vector<std::string> g_log;
bool g_rebuild = false;  // started from home: no files page to go back to
void start_setup(bool rebuild);
bool prereqs_block();
void play();
// An update being installed, or installed and the launcher about to restart into it: no Play till then.
bool update_pending() { return update_busy() || update_progress().stage == UpdateStage::Done; }
bool g_confirm_stop = false, g_confirm_quit = false;
bool g_quit_after_stop = false;

// The preparation of the game folder (prepare and preparing pages): what the player picked, and the probe's answer.
struct PrepPicks {
    std::vector<std::string> inputs;  // one folder (holding the ExeFS and the RomFS) or two (the ExeFS, the RomFS)
    std::vector<std::string> dlc;     // add-on content's RomFS folders (or NSP and XCI files)
    std::string prod_keys, title_keys;  // NSP and XCI files: the player's keys
    std::string out;                  // the game folder to write
    bool in_place = false;            // the extraction folder becomes the game folder (its RomFS stays loose there)
    bool fps60 = true;
    std::vector<std::string> extra;   // platforms besides this computer's
    int serial = 0;                   // the probe's answer shown
    bool probed = false;              // `probe` is the answer to the picks as they are
    nx::prepare::ProbeResult probe;
};
PrepPicks g_prep;
bool g_prep_flow = false;             // the steps shown are the preparation's (your files, prepare, play)
Page g_prep_back = Page::Welcome;     // where Back goes from the prepare page
std::vector<std::string> g_prep_log;  // the preparing page's log
void prep_pick(int slot, const std::string& path);
void prep_open(const std::vector<std::string>& inputs, const std::string& out, bool in_place);
bool prep_offer(const std::string& folder);

// The game's config.ini (settings page).
Ini g_game_ini;

float S(float v) { return v * g_scale; }

// These controls draw their own focus outline but still use ImGui's gamepad navigation.
bool nav_card(const char* id, ImVec2 size, bool primary = false, bool home_action = false) {
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    bool pressed = ImGui::InvisibleButton(id, size, ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    nav_item(primary, home_action);
    return pressed;
}

void toast(const std::string& t) {
    g_toast = t;
    g_toast_until = ImGui::GetTime() + std::clamp(double(t.size()) * 0.1, 4.0, 20.0);  // time to read a long one
}

// ---- persistence ----------------------------------------------------------------------------------------------

// What the pages started with, or last saved: only the player's changes are saved (Ini::set_changed).
std::string g_shown_game, g_shown_install;
void save_files() {
    Ini& s = settings();
    s.set_changed("files.game", g_game.path, g_shown_game);
    s.set_changed("launcher.install", g_install, g_shown_install);
    s.save();
}

void set_item(Item& it, Kind kind, const std::string& path) {
    it.path = path;
    it.check = check_file(kind, path);
}

// The checks again (their texts are translated).
void recheck_files() {
    if (!g_game.path.empty()) g_game.check = check_file(Kind::Game, g_game.path);
    for (SlotState& s : g_slot)
        for (Found& f : s.found) f.check = check_file(f.kind, f.path);
}

void refresh_save_profiles();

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

void set_build(const std::string& folder, bool remember) {
    g_build = Build();
    g_build_problem = find_build(folder, g_build);
    g_build_stale = *g_build_problem == 0 && !player_beside().empty() && prepare_library_stale(g_build.data);
    if (*g_build_problem == 0 && remember) {
        settings().set("launcher.build", folder);
        settings().save();
    }
    if (*g_build_problem == 0) {
        refresh_save_profiles();
        refresh_mods();
    }
}

void refresh_mods() {
    g_mods.clear();
    if (*g_build_problem != 0) return;
    g_mods = nx::mod_manager::list_mods(g_build.data);
}

// The profiles, and whose island is in play. The game folder knows (user/profiles/active.txt): launcher.save_profile
// only says what it was. Nothing here changes islands: that setting can be another game folder's, or an old one.
void refresh_save_profiles() {
    g_save_profiles.clear();
    g_save_profile_active.clear();
    if (*g_build_problem != 0) return;
    std::string err, own;
    if (!nx::save_profiles::ensure_migrated(g_build.data, &err, &own)) {
        g_banner = trf("launcher.profiles.switch_failed", err);
        g_profiles_notice = true;
        return;
    }
    g_save_profiles = nx::save_profiles::list_profiles(g_build.data);
    g_save_profile_active = nx::save_profiles::read_active_id(g_build.data);
    if (!own.empty()) g_banner = trf("launcher.profiles.own", own), g_profiles_notice = true;
    if (!g_save_profile_active.empty() && settings().get("launcher.save_profile") != g_save_profile_active) {
        settings().set("launcher.save_profile", g_save_profile_active);
        settings().save();
    }
}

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

// On by default under RecompLauncher, which starts the launcher only to play (recomplauncher.json).
bool quick_play_on() { return g_game_ini.get("launcher.quick_play", updated_elsewhere() ? "1" : "0") == "1"; }

// ---- dialogs --------------------------------------------------------------------------------------------------

void SDLCALL on_picked(void* user, const char* const* list, int) {
    Picked p{int(reinterpret_cast<intptr_t>(user)), {}};
    if (list)
        for (; *list; list++) p.paths.push_back(*list);
    std::lock_guard lk(g_pick_lock);
    g_picked.push_back(std::move(p));
}

void pick(Target t) {
    // A mod: a .zip, or one NookKit JSON patch (mod_manager.cpp).
    static const SDL_DialogFileFilter mod[] = {{"Mod (.zip, NookKit .json)", "zip;json"}, {"*", "*"}};
    static const SDL_DialogFileFilter archive[] = {{"NX, NUP", "nx;nup"}, {"*", "*"}};
    static const SDL_DialogFileFilter packages[] = {{"NSP, XCI", "nsp;xci"}, {"*", "*"}};
    static const SDL_DialogFileFilter keys[] = {{"prod.keys, title.keys", "keys;txt"}, {"*", "*"}};
    // The folder of the last file chosen, else Downloads.
    static std::string last;
    last = settings().get("files.last_dir");
    if (!is_dir(last))
        if (const char* d = SDL_GetUserFolder(SDL_FOLDER_DOWNLOADS)) last = d;
    const char* where = is_dir(last) ? last.c_str() : nullptr;
    void* user = reinterpret_cast<void*>(intptr_t(t));
    if (const char* fake = std::getenv("NX_LAUNCHER_PICK"); fake && t == kPickGame) {  // tests: the dialog's answer
        const char* list[] = {fake, nullptr};
        on_picked(user, list, 0);
        return;
    }
    switch (t) {
        case kPickGame: SDL_ShowOpenFolderDialog(on_picked, user, g_window, where, false); break;
        case kPickInstall:
            SDL_ShowOpenFolderDialog(on_picked, user, g_window, is_dir(g_install) ? g_install.c_str() : nullptr, false);
            break;
        case kPickBuild: SDL_ShowOpenFolderDialog(on_picked, user, g_window, nullptr, false); break;
        case kPickSaveImport:
        case kPickSaveExport: SDL_ShowOpenFolderDialog(on_picked, user, g_window, where, false); break;
        case kPickModImportFolder: SDL_ShowOpenFolderDialog(on_picked, user, g_window, where, false); break;
        case kPickModImportZip: SDL_ShowOpenFileDialog(on_picked, user, g_window, mod, 2, where, false); break;
        case kPickPrepGame:
        case kPickPrepDlc: SDL_ShowOpenFolderDialog(on_picked, user, g_window, where, false); break;
        case kPickPrepArchive: SDL_ShowOpenFileDialog(on_picked, user, g_window, archive, 2, where, false); break;
        case kPickPrepKeys: SDL_ShowOpenFileDialog(on_picked, user, g_window, keys, 2, where, true); break;
        case kPickPrepPackage:
        case kPickPrepPackageDlc: SDL_ShowOpenFileDialog(on_picked, user, g_window, packages, 2, where, true); break;
        case kPickPrepOut: {
            static std::string out_dir;
            out_dir = parent_dir(g_prep.out);
            SDL_ShowOpenFolderDialog(on_picked, user, g_window, is_dir(out_dir) ? out_dir.c_str() : where, false);
            break;
        }
    }
}

// A game folder or package chosen for `kind`, by a dialog, a search result or a drop.
void use_file(Kind kind, const std::string& path) {
    if (kind == Kind::Extract) return prep_pick(kSlotPrepGame, path);
    set_item(g_game, kind, path);
    settings().set("files.last_dir", parent_dir(path));
    save_files();
}

// What a file or folder given to a card is: the card's kind (a wrong one then shows why).
Kind slot_kind(int slot, const std::string&) {
    return slot == kSlotGame ? Kind::Game : Kind::Extract;
}

int slot_at(ImVec2 p) {
    int lo = kSlotGame, hi = kSlotGame;
    if (g_page == Page::Prepare)
        lo = kSlotPrepKeys, hi = kSlotPrepOut;
    else if (g_page != Page::Files)
        return -1;
    for (int k = lo; k <= hi; k++) {
        const SlotState& s = g_slot[k];
        if (p.x >= s.min.x && p.x < s.max.x && p.y >= s.min.y && p.y < s.max.y) return k;
    }
    return -1;
}

// Search: the game folders (or packages) in the usual folders and near what was chosen so far.
void search(int slot) {
    std::vector<std::string> near = {settings().get("files.last_dir"), g_game.path};
    for (const std::string& i : g_prep.inputs) near.push_back(i);
    SlotState& s = g_slot[slot];
    s.found = search_files(slot_kind(slot, ""), near);
    s.open = true;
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

// Into a new profile, which becomes the island in play.
void import_new_save(const std::string& from) {
    std::string err;
    std::string id = nx::save_profiles::create_empty_profile(g_build.data, &err);
    if (id.empty()) {
        refresh_save_profiles();
        g_banner = trf("launcher.saves.import_failed", err);
        return;
    }
    if (nx::save_profiles::import_into_profile(g_build.data, id, from, &err)) {
        toast(tr("launcher.saves.import_ok"));
        select_save_profile(id);
        refresh_save_profiles();
    } else
        g_banner = trf("launcher.saves.import_failed", err);
}

void apply_picks() {
    std::vector<Picked> picked;
    {
        std::lock_guard lk(g_pick_lock);
        picked.swap(g_picked);
    }
    for (const Picked& p : picked) {
        if (p.paths.empty()) continue;  // cancelled
        const std::string& first = p.paths[0];
        switch (p.target) {
            case kPickInstall: g_install = first, g_prereqs = check_prerequisites(g_install); break;
            case kPickBuild: use_build_folder(first); break;
            case kPickSaveImport: import_new_save(first); break;
            case kPickSaveExport: {
                std::string written, err;
                toast(nx::saves::export_save(first, &written, &err) ? trf("saves.export.ok", written)
                                                                     : trf("saves.export.fail", err));
                break;
            }
            case kPickModImportFolder:
            case kPickModImportZip: {
                std::string err, id;
                bool had_exefs = false;
                if (nx::mod_manager::import_mod(g_build.data, first, &id, &had_exefs, &err)) {
                    load_game_ini();
                    refresh_mods();
                    const bool script = std::any_of(g_mods.begin(), g_mods.end(),
                                                    [&](const auto& m) { return m.id == id && m.has_luau; });
                    toast(trf(had_exefs ? "launcher.mods.import_ok_exefs"
                              : script  ? "launcher.mods.import_ok_script"
                                        : "launcher.mods.import_ok",
                              id));
                } else
                    g_banner = trf("launcher.mods.import_failed", err);
                break;
            }
            case kPickPrepGame:
            case kPickPrepArchive: prep_pick(kSlotPrepGame, first); break;
            case kPickPrepDlc: prep_pick(kSlotPrepDlc, first); break;
            case kPickPrepOut: prep_pick(kSlotPrepOut, first); break;
            case kPickPrepKeys:  // several files at once (prod.keys and title.keys, the base game and its update)
            case kPickPrepPackage:
            case kPickPrepPackageDlc: {
                const int slot = p.target == kPickPrepKeys ? kSlotPrepKeys
                                 : p.target == kPickPrepPackage ? kSlotPrepGame
                                                                : kSlotPrepDlc;
                for (const std::string& path : p.paths) prep_pick(slot, path);
                break;
            }
            default:  // a card
                use_file(slot_kind(p.target, first), first);
        }
        save_files();
    }
}

// ---- drawing helpers ------------------------------------------------------------------------------------------

// The titles are Nunito (the wordmark alone is Fredoka): ThemeFonts::large drawn at the em Fredoka had at the title's
// 30 px. ImGui sizes a font by its line, Fredoka's 1.21 em and Nunito's 1.364: 30 / 1.21 * 1.364 = 33.8 px of 42.
float g_title_em = 1;
float font_size(ImFont* f) { return f->FontSize * ImGui::GetIO().FontGlobalScale * (f == g_title ? g_title_em : 1.0f); }

ImVec2 measure(ImFont* f, float size, const char* text, float wrap) {
    return f->CalcTextSizeA(size, FLT_MAX, wrap, text);
}

// Wrap to at most `max_lines` (ellipsis if longer). Used for mod tile titles.
std::string fit_wrapped_lines(const char* text, float wrap_w, int max_lines) {
    if (!text || !*text || max_lines < 1) return {};
    ImFont* font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize();
    const float line_h = ImGui::GetTextLineHeight();
    const float limit = line_h * float(max_lines) + 0.5f;
    if (font->CalcTextSizeA(fs, FLT_MAX, wrap_w, text).y <= limit) return text;
    const std::string src(text);
    size_t lo = 0, hi = src.size();
    while (lo < hi) {
        const size_t mid = (lo + hi + 1) / 2;
        const std::string cand = src.substr(0, mid) + "...";
        if (font->CalcTextSizeA(fs, FLT_MAX, wrap_w, cand.c_str()).y <= limit) lo = mid;
        else hi = mid - 1;
    }
    // Prefer cutting on a space when the ellipsis still fits.
    size_t cut = lo;
    while (cut > 0 && src[cut - 1] != ' ') --cut;
    if (cut < lo / 2) cut = lo;
    while (cut > 0 && src[cut - 1] == ' ') --cut;
    return src.substr(0, cut) + "...";
}

// The board's stitched edge: a dashed rounded rectangle.
void draw_stitch(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, ImU32 color, float thick) {
    dl->PathRect(a, b, rounding);
    ImVector<ImVec2> pts;
    pts.swap(dl->_Path);
    dl->PathClear();
    if (pts.Size < 2) return;
    pts.push_back(pts[0]);
    const float on = S(6), period = S(12);
    float d = 0;
    for (int k = 1; k < pts.Size; k++) {
        ImVec2 p = pts[k - 1], q = pts[k];
        float len = std::sqrt((q.x - p.x) * (q.x - p.x) + (q.y - p.y) * (q.y - p.y));
        for (float s = 0; s < len;) {
            float phase = std::fmod(d + s, period), step = std::min(len - s, phase < on ? on - phase : period - phase);
            if (phase < on) {
                float t0 = s / len, t1 = (s + step) / len;
                dl->AddLine(ImVec2(p.x + (q.x - p.x) * t0, p.y + (q.y - p.y) * t0),
                            ImVec2(p.x + (q.x - p.x) * t1, p.y + (q.y - p.y) * t1), color, thick);
            }
            s += std::max(step, 0.01f);
        }
        d += len;
    }
}

// A row of short dashes `w` wide (0: the content width): the Importer's divider between steps.
void dashes(float w = 0) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    if (w <= 0) w = ImGui::GetContentRegionAvail().x;
    float y = p.y + S(1.25f);
    for (float x = p.x; x + S(7) <= p.x + w; x += S(14))
        dl->AddRectFilled(ImVec2(x, y - S(1.25f)), ImVec2(x + S(7), y + S(1.25f)), kSandDeep, S(1.25f));
    ImGui::Dummy(ImVec2(w, S(2.5f)));
}

// A face with a lip under it (the Importer's buttons); pressed, it sinks onto the lip.
// `lift` (hovered) raises the face off its lip, which stays where it is.
void lip_shape(ImDrawList* dl, ImVec2 p, ImVec2 size, float lip, float rounding, ImU32 face, ImU32 lip_col,
               ImU32 border, float border_w, bool down, float lift = 0) {
    if (down) lift = 0;
    if (!down)
        dl->AddRectFilled(ImVec2(p.x, p.y + lip - lift), ImVec2(p.x + size.x, p.y + size.y + lip), lip_col, rounding);
    ImVec2 a(p.x, p.y + (down ? lip : -lift)), b(a.x + size.x, a.y + size.y);
    dl->AddRectFilled(a, b, face, rounding);
    if (border_w > 0) dl->AddRect(a, b, border, rounding, 0, border_w);
}

ImU32 mix(ImU32 a, ImU32 b, float t) {
    return ImGui::ColorConvertFloat4ToU32(ImLerp(col4(a), col4(b), std::clamp(t, 0.0f, 1.0f)));
}

// The last item's hover, eased in and out (about 0.1 s) and kept per item in the window's storage; a hovered
// clickable item shows the pointing hand. Frames are drawn at full rate while one is on its way (pages_busy).
bool g_animating = false;
bool g_value_focused = false;  // a choice or switch has the focus this frame: left / right change it, not the focus
float hover_anim(bool clickable = true) {
    bool hov = clickable && ImGui::IsItemHovered();
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    float* v = ImGui::GetStateStorage()->GetFloatRef(ImGui::GetItemID() ^ 0x5eedu, 0.0f);
    float target = hov ? 1.0f : 0.0f;
    *v += (target - *v) * std::min(1.0f, ImGui::GetIO().DeltaTime * 18.0f);
    if (std::fabs(target - *v) < 0.01f) *v = target;
    else g_animating = true;
    return *v;
}

bool nav_focused();

// An on/off choice as a chip: a pill, a filled check when on, an empty ring when off, the change fading over 0.16 s. True when clicked (`*v` flipped).
float toggle_width(const char* label) {
    return S(10) + 2 * S(8.5f) + S(6) + measure(g_body, font_size(g_body) * 0.87f, label, -1).x + S(14);
}

bool toggle(const char* label, bool* v) {
    float fs = font_size(g_body) * 0.87f, ir = S(8.5f);
    ImVec2 ts = measure(g_body, fs, label, -1);
    ImVec2 size(toggle_width(label), std::max(ts.y, 2 * ir) + S(14));
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool clicked = nav_card(label, size);
    if (clicked) *v = !*v;
    hover_anim();
    float* on = ImGui::GetStateStorage()->GetFloatRef(ImGui::GetItemID() ^ 0x70661eu, *v ? 1.0f : 0.0f);
    float target = *v ? 1.0f : 0.0f;
    *on += (target - *on) * std::min(1.0f, ImGui::GetIO().DeltaTime / 0.16f * 3);
    if (std::fabs(target - *on) < 0.01f) *on = target;
    else g_animating = true;
    float t = *on;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 q(p.x + size.x, p.y + size.y);
    bool focus = nav_focused();
    dl->AddRectFilled(p, q, mix(kBoard, kChosen, t), size.y * 0.5f);
    dl->AddRect(p, q, focus ? kLagoonDeep : mix(kSandDeep, kOk, t), size.y * 0.5f, 0, focus ? S(3) : S(1.5f));
    ImVec2 c(p.x + S(10) + ir, p.y + size.y * 0.5f);
    if (t > 0) dl->AddCircleFilled(c, ir * t, kOk);
    if (t < 1) dl->AddCircle(c, ir - S(1), mix(kInkSoft, kOk, t), 0, S(1.8f));
    if (t > 0.5f) draw_icon(dl, nx::ui::kIconCheck, c, ir * 0.75f, kWhite);
    dl->AddText(g_body, fs, ImVec2(c.x + ir + S(6), p.y + (size.y - ts.y) * 0.5f), kInk, label);
    return clicked;
}

// Keyboard or controller focus (not a mouse click's).
bool nav_focused() { return ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible; }

ImU32 status_color(Status s) {
    switch (s) {
        case Status::Ok: return kOk;
        case Status::Warning:
        case Status::Error: return kDanger;
        default: return kGrey;
    }
}

// A small round status mark at centre c.
void status_mark(ImDrawList* dl, ImVec2 c, float r, Status s) {
    dl->AddCircleFilled(c, r, status_color(s));
    int icon = s == Status::Ok ? nx::ui::kIconCheck : s == Status::Error ? nx::ui::kIconCross
             : s == Status::Warning ? nx::ui::kIconWarning : -1;
    if (icon >= 0) draw_icon(dl, icon, c, r * 0.8f, kWhite);
}

float button_width(const char* label) { return std::max(S(120), ImGui::CalcTextSize(label).x + S(40)); }

// The game's button (hz_button_face): teal, kDanger a destructive one in red; selected (hovered, focused or held) it
// grows to its whole rect with a rim and drifting stripes. `icon` (a ThemeIcon): drawn in place of the label's text.
bool button(const char* label, ImU32 color = kMint, bool enabled = true, float w = 0, int icon = -1) {
    const float lip = S(3.5f);
    ImVec2 size(w > 0 ? w : button_width(label), ImGui::GetFrameHeight());
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!enabled);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    bool r = ImGui::InvisibleButton(label, ImVec2(size.x, size.y + lip), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    nav_item();
    ImGui::EndDisabled();
    if (enabled) hover_anim();  // the pointing hand
    const bool selected = enabled && (ImGui::IsItemHovered() || nav_focused() || ImGui::IsItemActive());
    if (selected) g_animating = true;  // the stripes move
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 q(p.x + size.x, p.y + size.y + lip);
    const ImU32 ink = nx::ui::hz_button_face(dl, p, q, !enabled ? nx::ui::kHzButtonDisabled
                                             : selected ? nx::ui::kHzButtonSelected : nx::ui::kHzButtonNormal,
                                             g_scale, color == kDanger);
    if (icon >= 0) {  // as icon_button's: 0.32 of the height
        draw_icon(dl, icon, ImVec2(p.x + size.x * 0.5f, p.y + (size.y + lip) * 0.5f), size.y * 0.32f, ink);
        return r && enabled;
    }
    const char* end = ImGui::FindRenderedTextEnd(label);
    ImVec2 ts = ImGui::CalcTextSize(label, end);
    dl->AddText(ImVec2(p.x + (size.x - ts.x) * 0.5f, p.y + (size.y + lip - ts.y) * 0.5f), ink, label, end);
    return r && enabled;
}

// Puts the next `count` buttons at the right of the current line.
void align_right(std::initializer_list<const char*> labels) {
    float w = 0;
    for (const char* l : labels) w += button_width(l);
    w += ImGui::GetStyle().ItemSpacing.x * float(labels.size() - 1);
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - w));
}

// A page's own buttons (Next, Start, Retry...) as F1 has them, in the page: a line at its end, the buttons at the right
// (align_right), a note at the left; the footer only says what the keys do.
void actions_line() {
    ImGui::Dummy(ImVec2(0, S(6)));
    ImGui::Dummy(ImVec2(0, 0));  // the line the buttons join (SameLine)
}

// The room actions_line and its buttons take: + the buttons' lip (button())
float actions_height() { return S(6) + ImGui::GetFrameHeight() + S(3.5f) + 2 * ImGui::GetStyle().ItemSpacing.y; }

void text_small(const char* text, ImU32 color = kInkSoft) {
    ImGui::PushStyleColor(ImGuiCol_Text, col4(color));
    ImGui::SetWindowFontScale(0.84f);
    ImGui::TextWrapped("%s", text);
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopStyleColor();
}

// A title as the settings screen's section headings: blue, dashes under it.
void title_line(const char* title) {
    ImFont* f = g_fonts.large ? g_fonts.large : g_body;
    const float fs = f->FontSize * ImGui::GetIO().FontGlobalScale * 0.94f, w = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos(), ts = measure(f, fs, title, w);
    ImGui::GetWindowDrawList()->AddText(f, fs, p, nx::ui::kHzTabSel, title, nullptr, w);
    // as the settings screen's: the dashes half a row inset past the text on either side
    nx::ui::hz_dashes(ImGui::GetWindowDrawList(), ImVec2(p.x - S(13.33f), p.y + ts.y + S(4)), w + S(26.67f), g_scale);
    ImGui::Dummy(ImVec2(w, ts.y + S(12)));
}

// A heading as the settings screen's sections: 14 px of space above it.
void section_line(const char* title) {
    ImGui::Dummy(ImVec2(0, S(14)));
    title_line(title);
}

void heading(const char* title, const char* text) {
    if (*title) section_line(title);
    if (text && *text) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextWrapped("%s", text);
        ImGui::PopTextWrapPos();
    }
    if (!g_banner.empty()) {
        ImGui::Dummy(ImVec2(0, S(2)));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, col4(kSand));
        ImGui::BeginChild("##banner", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::PushStyleColor(ImGuiCol_Text, col4(kDanger));
        ImGui::TextWrapped("%s", g_banner.c_str());
        ImGui::PopStyleColor();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }
    ImGui::Dummy(ImVec2(0, S(4)));
}

std::string clock_text(double seconds) {
    int s = int(std::max(0.0, seconds));
    char b[32];
    std::snprintf(b, sizeof b, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    return b;
}

// ---- rows: the settings screen's (docs/UI_DESIGN.md, Row), for every page and popup ---------------------------

using Choices = std::vector<std::pair<std::string, std::string>>;

// A setting row as the settings screen's (docs/UI_DESIGN.md, Row): the name at the left, the value at the right, under the name when narrow; 53 px apart, the name and the value each centred on the row. Hovered
// or focused, the striped bar lies under it and `desc` is the footer's explanation; in a popup, over the footer, the
// explanation is under the name. `control` draws the value in the width and height it is given, `lit`
// (the row hovered) showing its chevrons, and returns whether it has the focus.
void setting_line(const char* name, const char* desc, const std::function<bool(float w, float h, bool lit)>& control) {
    const char* footer_desc = nullptr;
    const float inset = S(26.67f), pitch = S(53.33f), ch = S(40);
    const ImVec2 p(ImGui::GetCursorScreenPos().x - inset, ImGui::GetCursorScreenPos().y);  // the bar reaches past the text
    const float avail = ImGui::GetContentRegionAvail().x + inset * 2;
    const bool narrow = avail < S(560);
    const float ctrl_w = narrow ? avail - inset * 2 : std::min(S(360), avail * 0.45f);
    const float text_w = narrow ? avail - inset * 2 : avail - inset * 2 - ctrl_w - S(24);
    if (g_nav_section != 3) {
        footer_desc = desc;
        desc = nullptr;
    }
    ImGui::PushID(name);
    // The row's height is known once its name is laid out, after the control: last frame's places it.
    // By ID, not GetFloatRef: the control adds keys of its own to the storage, which moves the ref.
    const ImGuiID h_id = ImGui::GetID("##h");
    const float last_h = ImGui::GetStateStorage()->GetFloat(h_id, pitch);
    // A popup above this window blocks the hover (not one this row is in: the mod settings' rows)
    const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                         ImGui::IsMouseHoveringRect(p, ImVec2(p.x + avail, p.y + last_h));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImDrawListSplitter split;  // the bar under the row, drawn once its height is known
    split.Split(dl, 2);
    split.SetCurrentChannel(dl, 1);
    ImFont* f = g_fonts.large ? g_fonts.large : g_body;
    // the face at its own size, as F1's rows (font_size shrinks it to a title's when it is the title face)
    const float fs = f->FontSize * ImGui::GetIO().FontGlobalScale, dfs = font_size(g_body) * 0.84f;
    const ImVec2 ns = measure(f, fs, name, text_w);
    const ImVec2 ds = desc ? measure(g_body, dfs, desc, text_w) : ImVec2(0, 0);
    const float block = ns.y + (desc ? ds.y : 0);
    float h, y;
    bool focus;
    if (narrow) {
        y = p.y + S(6);
        ImGui::SetCursorScreenPos(ImVec2(p.x + inset, y + block + S(4)));
        focus = control(ctrl_w, ch, hovered);
        h = block + ch + S(16);
    } else {
        ImGui::SetCursorScreenPos(ImVec2(p.x + avail - inset - ctrl_w, std::round(p.y + (last_h - ch) * 0.5f)));
        focus = control(ctrl_w, ch, hovered);
        h = std::max(pitch, block + S(12));
        y = p.y + (h - block) * 0.5f;
    }
    dl->AddText(f, fs, ImVec2(p.x + inset, std::round(y)), kInk, name, nullptr, text_w);
    if (desc) dl->AddText(g_body, dfs, ImVec2(p.x + inset, std::round(y + ns.y)), kInkSoft, desc, nullptr, text_w);
    ImGui::GetStateStorage()->SetFloat(h_id, h);
    split.SetCurrentChannel(dl, 0);
    if (nx::ui::hz_nav_driving() ? focus : hovered) {  // one row lit: the focused one while a controller drives
        const float bar = S(49.33f), top = h > pitch ? p.y + S(2) : p.y + (pitch - bar) * 0.5f;
        nx::ui::hz_focus_bar(dl, ImVec2(p.x, top), ImVec2(p.x + avail, h > pitch ? p.y + h - S(2) : top + bar), g_scale);
        if (footer_desc) g_footer = footer_desc;
    }
    split.Merge(dl);
    ImGui::SetCursorScreenPos(ImVec2(p.x + inset, p.y));
    ImGui::Dummy(ImVec2(avail - inset * 2, h + S(2)));
    ImGui::PopID();
}

// A choice as the settings screen's: its value, < and > step through the choices (left / right while focused), a
// click or A on the value opens the whole list under it.
bool choice_value(const std::string& cur, const Choices& choices, float w, float h, bool lit,
                  const std::function<void(const std::string&)>& pick) {
    std::string shown = cur;
    int at = -1;
    for (size_t i = 0; i < choices.size(); i++)
        if (choices[i].first == cur) shown = choices[i].second, at = int(i);
    // As F1's (settings.cpp combo_control): the console's tag in the list only, a value wider than its room ending in "…".
    const std::string tag = std::string(" · ") + tr("common.console_tag");
    if (shown.size() > tag.size() && shown.compare(shown.size() - tag.size(), tag.size(), tag) == 0)
        shown.resize(shown.size() - tag.size());
    shown = nx::ui::hz_fit_value(shown, w - 2 * S(22), g_fonts);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    const bool clicked = ImGui::InvisibleButton("##c", ImVec2(w, h), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    nav_item();
    hover_anim();
    const bool focused = nav_focused();
    g_value_focused |= focused;
    const int zone = nx::ui::hz_value(p, w, h, shown.c_str(), kInk,
                                      nx::ui::hz_nav_driving() ? focused : lit || ImGui::IsItemHovered(), g_scale, g_fonts);
    const int n = int(choices.size());
    if (clicked && ImGui::GetIO().MouseReleased[ImGuiMouseButton_Left] && zone && at >= 0 && n > 1) {
        pick(choices[size_t((at + zone + n) % n)].first);
    } else if (clicked) {
        ImGui::OpenPopup("##list");
    } else if (const int step = focused && at >= 0 && n > 1 ? nx::ui::hz_value_step() : 0) {
        pick(choices[size_t((at + step + n) % n)].first);
    }
    std::vector<std::string> labels;
    for (auto& [v, t] : choices) labels.push_back(t);
    const int k = nx::ui::hz_choice_list("##list", ImVec2(std::max(p.x + w, g_card_right), p.y + h), labels, at, g_scale, g_fonts);
    if (k >= 0 && choices[size_t(k)].first != cur) pick(choices[size_t(k)].first);
    return focused;
}

// On/off as the settings screen's: a switch; a click or A flips it, left / right set it. True when it changed (`*v`).
bool on_off_row(const char* label, const char* desc, bool* v) {
    bool changed = false;
    setting_line(label, desc, [&](float w, float h, bool) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
        const bool clicked = ImGui::InvisibleButton("##t", ImVec2(w, h), ImGuiButtonFlags_EnableNav);
        ImGui::PopStyleColor();
        nav_item();
        hover_anim();
        const bool focused = nav_focused();
        g_value_focused |= focused;
        const bool was = *v;
        if (clicked) *v = !*v;
        else if (const int step = focused ? nx::ui::hz_value_step() : 0) *v = step > 0;
        changed = *v != was;
        nx::ui::hz_switch(ImGui::GetWindowDrawList(), p, ImVec2(p.x + w, p.y + h), *v, g_scale);
        return focused;
    });
    return changed;
}

void choice_row(const char* label, const char* desc, const std::string& cur, const Choices& choices,
                const std::function<void(const std::string&)>& pick) {
    setting_line(label, desc, [&](float w, float h, bool lit) { return choice_value(cur, choices, w, h, lit, pick); });
}

// A row whose control is a button as wide as the control column. True when pressed.
bool button_row(const char* label, const char* desc, const char* text, bool enabled = true) {
    bool pressed = false;
    setting_line(label, desc, [&](float w, float, bool) {
        pressed = button(text, kMint, enabled, w);
        return nav_focused();
    });
    return pressed;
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

// What A does in this language: nav.hint's word after "A" ("A  Select" in English), else "OK" (settings.cpp's).
std::string choose_label() {
    const std::string h = tr("nav.hint");
    const size_t at = h.find("    A  ");
    if (at == std::string::npos) return "OK";
    const size_t from = at + 7, to = h.find("    ", from);
    return h.substr(from, to == std::string::npos ? std::string::npos : to - from);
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
        case Page::Source: case Page::Files: case Page::Prepare: return 0;
        case Page::Install: case Page::Preparing: return 1;
        case Page::Build: return 2;
        default: return -1;
    }
}

// The pages the header's tabs open, once a game folder is remembered: Settings and Online only with a valid build.
std::vector<Page> tab_pages() {
    std::vector<Page> pages = {Page::Home};
    for (Page p : kSettingsTabs)
        if (*g_build_problem == 0 || g_page == p) pages.push_back(p);
    pages.push_back(Page::Credits);
    return pages;
}

void open_tab(Page p) {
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
    const auto at = std::find(pages.begin(), pages.end(), g_page);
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
        const char* name = g_page == Page::Home       ? tr("launcher.home")
                           : g_page == Page::Game     ? tr("tab.game")
                           : g_page == Page::Video    ? tr("tab.video")
                           : g_page == Page::Audio    ? tr("tab.audio")
                           : g_page == Page::Controls ? tr("tab.controls")
                           : g_page == Page::Online   ? tr("tab.online")
                                                      : tr("launcher.credits");
        const Keys k = keys(controller);
        const char *l = k.l, *r = k.r;
        const int n = int(pages.size()), picked = nx::ui::hz_tabs(left, n, int(at - pages.begin()), icons.data(), name,
                                                                   l, r, s, g_fonts);
        if (picked >= 0) open_tab(pages[size_t(picked)]);
        right = left.x + nx::ui::hz_tabs_width(n, l, r, s);
    } else if (step >= 0) {
        const char* setup[] = {tr("launcher.step.files"), tr("launcher.step.install"), tr("launcher.step.build")};
        const char* prep[] = {tr("launcher.step.files"), tr("launcher.step.prepare")};
        const int setup_icons[] = {nx::ui::kIconFolder, nx::ui::kIconBox, nx::ui::kIconHammer};
        const int prep_icons[] = {nx::ui::kIconFolder, nx::ui::kIconHammer};
        const int n = g_prep_flow ? 2 : 3;
        nx::ui::hz_tabs(left, n, step, g_prep_flow ? prep_icons : setup_icons, (g_prep_flow ? prep : setup)[step],
                        nullptr, nullptr, s, g_fonts);
        right = left.x + nx::ui::hz_tabs_width(n, nullptr, nullptr, s);
    }
    const float mark_w = 300.0f * s;  // "Horizons", slanted, with room around it (settings.cpp alike)
    if (in.max.x - 20.0f * s - mark_w > right + 24.0f * s)
        nx::ui::hz_wordmark(ImGui::GetWindowDrawList(), g_fonts, ImVec2(in.max.x - 20.0f * s, in.min.y + 66.7f * s),
                            "Horizons", s);
    ImGui::End();
}

void language_row();  // settings

// ---- welcome --------------------------------------------------------------------------------------------------

// A card on the board: sand with a lip under it, paper when hovered, a lagoon edge under keyboard or controller focus.
void card_face(ImDrawList* dl, ImVec2 p, ImVec2 size, float rounding, bool hov, bool focus) {
    lip_shape(dl, p, ImVec2(size.x, size.y - S(4)), S(4), rounding, hov ? kBoard : kSand, kSandDeep,
              focus ? kLagoonDeep : kSandDeep, focus ? S(3) : S(1.5f), false);
}

struct Card {
    int icon;
    ImU32 color;
    const char* title;
    const char* desc;
    const char* note;  // in orange under the text, or nullptr
    bool enabled;
};

float card_height(const Card& c, float w) {
    float pad = S(24), r = S(34), inner = w - 2 * pad;
    float hgt = pad + 2 * r + S(14) + measure(g_title, font_size(g_title) * 0.85f, c.title, inner).y + S(8) +
                measure(g_body, font_size(g_body), c.desc, inner).y + pad;
    if (c.note) hgt += S(10) + measure(g_body, font_size(g_body) * 0.85f, c.note, inner).y;
    return hgt;
}

bool card(const char* id, const Card& c, ImVec2 size) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!c.enabled);
    bool clicked = nav_card(id, size);
    ImGui::EndDisabled();
    if (c.enabled) hover_anim();
    bool hov = c.enabled && (ImGui::IsItemHovered() || ImGui::IsItemFocused());
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 q(p.x + size.x, p.y + size.y);
    card_face(dl, p, size, S(26), hov, c.enabled && nav_focused());
    float pad = S(24), r = S(34), inner = size.x - 2 * pad;
    ImU32 icol = c.enabled ? c.color : kGrey;
    dl->AddCircleFilled(ImVec2(p.x + pad + r, p.y + pad + r), r, icol);
    draw_icon(dl, c.icon, ImVec2(p.x + pad + r, p.y + pad + r), r * 0.6f, kWhite);
    float y = p.y + pad + 2 * r + S(14);
    float ts = font_size(g_title) * 0.85f;
    dl->AddText(g_title, ts, ImVec2(p.x + pad, y), c.enabled ? kInk : kInkSoft, c.title, nullptr, inner);
    y += measure(g_title, ts, c.title, inner).y + S(8);
    dl->AddText(g_body, font_size(g_body), ImVec2(p.x + pad, y), kInkSoft, c.desc, nullptr, inner);
    y += measure(g_body, font_size(g_body), c.desc, inner).y + S(10);
    if (c.note) dl->AddText(g_body, font_size(g_body) * 0.85f, ImVec2(p.x + pad, y), kDanger, c.note, nullptr, inner);
    // An arrow in a circle, bottom right: the card leads somewhere.
    if (c.enabled) {
        ImVec2 a(q.x - pad - S(16), p.y + pad + r);
        dl->AddCircleFilled(a, S(16), hov ? kYellow : kSandDeep);
        draw_icon(dl, nx::ui::kIconPlay, a, S(11), kInk);
    }
    return clicked && c.enabled;
}

void go_files() {
    g_banner.clear();
    g_prep_flow = false;  // the setup's steps
    g_page = Page::Files;
}

void go_source() {
    g_banner.clear();
    g_prep_flow = false;  // the setup's steps
    g_page = Page::Source;
}

// Where the player's game files come from: one NX or NUP file (a decrypted dump that may hold the updates and add-ons
// too), prepared on the prepare page; or the ExeFS and RomFS extracted with an emulator, prepared there too in a
// release, given on the files page in a checkout; or the NSP and XCI files themselves, with the player's keys.
void page_source() {
    heading(tr("launcher.source.title"), tr("launcher.source.text"));
    const bool release = !player_beside().empty();
    const bool can = !release || prepare_built();
    const char* missing =
        release && can && !prepare_tools().problem.empty() ? tr("launcher.prep.tools_missing_short") : nullptr;
    Card archive{nx::ui::kIconBox, kOk, tr("launcher.source.archive"), tr("launcher.source.archive.desc"), missing,
                 can && prepare_built()};
    Card extract{nx::ui::kIconFolder, kBlue, tr("launcher.source.extract"), tr("launcher.source.extract.desc"), missing,
                 can};
    auto open_archive = [] {
        g_prep_back = Page::Source;
        prep_open({}, "", false);
        g_prep_archive = true;
    };
    auto open_extract = [release] {
        if (!release) return go_files();
        g_prep_back = Page::Source;
        prep_open({}, "", false);
    };
    Card packages{nx::ui::kIconKey, kOk, tr("launcher.source.packages"), tr("launcher.source.packages.desc"), missing,
                  can && prepare_built()};
    auto open_packages = [] {
        g_prep_back = Page::Source;
        prep_open({}, "", false);
        g_prep_packages = true;
    };
    float avail = ImGui::GetContentRegionAvail().x, gap = S(20);
    if (g_portrait) {
        if (card("##archive", archive, ImVec2(avail, card_height(archive, avail)))) open_archive();
        ImGui::Dummy(ImVec2(0, S(2)));
        if (card("##extract", extract, ImVec2(avail, card_height(extract, avail)))) open_extract();
    } else {
        float w = (avail - gap) * 0.5f;
        float h = std::max(card_height(archive, w), card_height(extract, w));
        if (card("##archive", archive, ImVec2(w, h))) open_archive();
        ImGui::SameLine(0, gap);
        if (card("##extract", extract, ImVec2(w, h))) open_extract();
    }
    ImGui::Dummy(ImVec2(0, S(2)));
    if (card("##packages", packages, ImVec2(avail, card_height(packages, avail)))) open_packages();
    ImGui::Dummy(ImVec2(0, S(6)));
    if (button(tr("launcher.help.discord"), kBlue)) SDL_OpenURL(kDiscordUrl);
}


// A release: the player is beside the launcher and plays a prepared game folder. Two ways in: prepare it here from the
// player's game files (page_source), or choose one prepared before.
void page_welcome_play(const char* title, const char* text) {
    heading(title, text);
    const bool can_prepare = prepare_built();
    // why it cannot be used: a build without the preparation (one with the game's code, CMakeLists.txt), or its tools
    // missing from the release
    const char* why = !can_prepare ? tr("launcher.prep.not_built")
                    : !prepare_tools().problem.empty() ? tr("launcher.prep.tools_missing_short") : nullptr;
    Card prep{nx::ui::kIconLeaf, kOk, tr("launcher.welcome.prepare"), tr("launcher.welcome.prepare.desc"), why,
              can_prepare};
    Card play{nx::ui::kIconFolder, kBlue, tr("launcher.welcome.play"), tr("launcher.welcome.play.desc"), nullptr, true};
    float avail = ImGui::GetContentRegionAvail().x, gap = S(20);
    auto open_prepare = [] { g_banner.clear(), g_prep_flow = true, g_page = Page::Source; };
    if (g_portrait) {
        if (card("##prepare", prep, ImVec2(avail, card_height(prep, avail)))) open_prepare();
        ImGui::Dummy(ImVec2(0, S(2)));
        if (card("##play", play, ImVec2(avail, card_height(play, avail)))) pick(kPickBuild);
    } else {
        float w = (avail - gap) * 0.5f;
        float h = std::max(card_height(prep, w), card_height(play, w));
        if (card("##prepare", prep, ImVec2(w, h))) open_prepare();
        ImGui::SameLine(0, gap);
        if (card("##play", play, ImVec2(w, h))) pick(kPickBuild);
    }
    ImGui::Dummy(ImVec2(0, S(6)));
    if (button(tr("launcher.help.discord"), kBlue)) SDL_OpenURL(kDiscordUrl);
    ImGui::Dummy(ImVec2(0, S(4)));
    text_small(tr("launcher.welcome.legal"));
    ImGui::Dummy(ImVec2(0, S(6)));
    language_row();
}

// `title` and `text`: Home's when its build is gone (page_home), else the welcome's.
void page_welcome(const char* title = nullptr, const char* text = nullptr) {
    if (!title) title = tr("launcher.welcome.title"), text = tr("launcher.welcome.text");
    if (!player_beside().empty()) return page_welcome_play(title, text);
    heading(title, text);
    Card setup{nx::ui::kIconLeaf, kOk, tr("launcher.welcome.setup"), tr("launcher.welcome.setup.desc"),
               setup_supported() ? nullptr : tr("launcher.welcome.windows"), setup_supported()};
    Card existing{nx::ui::kIconFolder, kBlue, tr("launcher.welcome.existing"), tr("launcher.welcome.existing.desc"),
                  nullptr, true};
    float avail = ImGui::GetContentRegionAvail().x, gap = S(20);
    if (g_portrait) {
        if (card("##setup", setup, ImVec2(avail, card_height(setup, avail)))) go_source();
        ImGui::Dummy(ImVec2(0, S(2)));
        if (card("##existing", existing, ImVec2(avail, card_height(existing, avail)))) pick(kPickBuild);
    } else {
        float w = (avail - gap) * 0.5f;
        float h = std::max(card_height(setup, w), card_height(existing, w));
        if (card("##setup", setup, ImVec2(w, h))) go_source();
        ImGui::SameLine(0, gap);
        if (card("##existing", existing, ImVec2(w, h))) pick(kPickBuild);
    }
    ImGui::Dummy(ImVec2(0, S(4)));
    text_small(tr("launcher.welcome.legal"));
    ImGui::Dummy(ImVec2(0, S(6)));
    language_row();
}


// ---- files ----------------------------------------------------------------------------------------------------

// The colour of a check's text.
ImU32 status_ink(Status s) {
    return s == Status::Ok ? kInk : kDanger;
}

// A small rounded label after the last item (on its line when it fits in `room`, else under it).
void badge(const char* text, ImU32 bg, ImU32 fg, float line_h, float room) {
    float fs = font_size(g_body) * 0.78f;
    ImVec2 ts = measure(g_body, fs, text, -1);
    ImVec2 size(ts.x + S(18), ts.y + S(6));
    bool same = ImGui::GetItemRectSize().x + S(10) + size.x <= room;
    if (same) ImGui::SameLine(0, S(10));
    ImVec2 p = ImGui::GetCursorScreenPos();
    if (same) p.y += (line_h - size.y) * 0.5f;
    ImGui::Dummy(ImVec2(size.x, same ? line_h : size.y));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), bg, size.y * 0.5f);
    dl->AddText(g_body, fs, ImVec2(p.x + S(9), p.y + S(3)), fg, text);
}

// From the top of a line of text to the middle of its capitals
float text_middle(ImFont* font, float size) {
    const ImFontGlyph* h = font->FindGlyph('H');
    return (h->Y0 + h->Y1) * 0.5f * size / font->FontSize;
}

// A mod's kinds as chips under its name: RomFS (files replaced as they are), NookKit (JSON patches applied by the
// runtime), Luau (a script), ExeFS (code the pack had, not run here). Wrapped to `width`; the room they take (drawn when `draw`).
const char* managed_mod_text(const std::string& id);

ImVec2 mod_chips(const nx::mod_manager::ModInfo& m, float width, bool draw) {
    struct Chip {
        const char* text;
        ImU32 bg, fg;
        const char* tip = nullptr;
    } chips[5];
    int n = 0;
    // Bundled with the Native release; what turns it on or off is in the chip's tooltip.
    if (m.managed) chips[n++] = {"Native", rgb(253, 232, 196), rgb(170, 105, 20), managed_mod_text(m.id)};
    if (m.has_romfs) chips[n++] = {"RomFS", rgb(216, 230, 248), rgb(40, 90, 170)};
    if (m.has_nookkit) chips[n++] = {"NookKit", rgb(214, 238, 204), rgb(50, 120, 50)};
    if (m.has_luau) chips[n++] = {"Luau", rgb(226, 218, 246), rgb(90, 60, 160), tr("launcher.mods.script_warn")};
    if (m.has_exefs) chips[n++] = {tr("launcher.mods.chip_exefs"), rgb(250, 216, 210), rgb(170, 50, 40)};
    if (!n) return {};
    float fs = font_size(g_body) * 0.78f, gap = S(6), x = 0.f, y = 0.f, h = 0.f, widest = 0.f;
    ImVec2 origin = ImGui::GetCursorScreenPos();
    for (int i = 0; i < n; i++) {
        ImVec2 ts = measure(g_body, fs, chips[i].text, -1);
        ImVec2 size(ts.x + S(14), ts.y + S(6));
        h = size.y;
        if (x > 0.f && x + size.x > width) x = 0.f, y += size.y + gap;  // next line
        if (draw) {
            ImVec2 p(origin.x + x, origin.y + y);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), chips[i].bg, size.y * 0.5f);
            dl->AddText(g_body, fs, ImVec2(p.x + S(7), p.y + size.y * 0.5f - text_middle(g_body, fs)), chips[i].fg, chips[i].text);
            if (chips[i].tip && ImGui::IsMouseHoveringRect(p, ImVec2(p.x + size.x, p.y + size.y)) && ImGui::IsWindowHovered())
                ImGui::SetTooltip("%s", chips[i].tip);
        }
        widest = std::max(widest, x + size.x);
        x += size.x + gap;
    }
    if (draw) ImGui::Dummy(ImVec2(widest, y + h));
    return {widest, y + h};
}

// One chosen file in a card, `w` wide: its check's mark and text, its name and folder, and × to clear it. Without
// a file, a hollow mark and `empty`.
bool file_row(const char* id, const Item& it, bool auto_found, const char* empty, bool required, float w) {
    ImGui::PushID(id);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float x0 = ImGui::GetCursorPosX(), r = S(10), lh = ImGui::GetTextLineHeight();
    const bool has = !it.path.empty();
    if (has)
        status_mark(dl, ImVec2(p.x + r, p.y + lh * 0.5f), r, it.check.status);
    else
        dl->AddCircle(ImVec2(p.x + r, p.y + lh * 0.5f), r - S(1), required ? kInkSoft : kGrey, 0, S(2));
    const float bs = ImGui::GetFrameHeight();  // the clear button: a round one
    ImGui::SetCursorPosX(x0 + 2 * r + S(10));
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(x0 + w - (has ? bs + S(10) : 0));
    if (!has) {
        text_small(empty, kInkSoft);  // not red: nothing is wrong yet (the Required badge says it)
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, col4(status_ink(it.check.status)));
        ImGui::TextWrapped("%s", it.check.text.c_str());
        ImGui::PopStyleColor();
        std::string name = auto_found ? trf("launcher.status.found", file_name(it.path)) : file_name(it.path);
        text_small((name + "   ·   " + short_dir(it.path)).c_str());
    }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    if (has && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", it.path.c_str());
    bool cleared = false;
    if (has) {
        ImGui::SameLine(x0 + w - bs);
        cleared = button("##clear", kMint, true, bs, nx::ui::kIconCross);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("launcher.remove"));
    }
    ImGui::PopID();
    return cleared;
}

bool chosen(const std::string& path) {
    for (const std::string& i : g_prep.inputs)
        if (path == i) return true;
    return path == g_game.path;
}

// The search's results under a card, `w` wide, on the page's colour: name, size and folder, the check, and Use (Add
// for the DLC). Each lights as a row does.
void found_list(int slot, float w) {
    SlotState& s = g_slot[slot];
    if (!s.open) return;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, col4(kBoard));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), S(10)));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, S(14));
    ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, S(290)));
    // A few results fit: no scrollbar (an auto-sized child can show one for its first frames).
    ImGui::BeginChild("##found", ImVec2(w, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
                      s.found.size() > 3 ? 0 : ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar(2);
    const float iw = ImGui::GetContentRegionAvail().x, x0 = ImGui::GetCursorPosX();
    const char* hide = tr("launcher.hide");
    const float hw = ImGui::CalcTextSize(hide).x + S(24);
    ImGui::PushTextWrapPos(x0 + iw - hw - S(10));
    ImGui::AlignTextToFramePadding();
    if (s.found.empty())
        ImGui::TextWrapped("%s", tr("launcher.search.none"));
    else
        ImGui::TextWrapped("%s", trf("launcher.search.found", std::to_string(s.found.size())).c_str());
    ImGui::PopTextWrapPos();
    ImGui::SameLine(x0 + iw - hw);
    if (button(hide, kWhite, true, hw)) s.open = false;
    const char* use = tr("launcher.use");
    const char* in_use = tr("launcher.in_use");
    const float uw = std::max(ImGui::CalcTextSize(use).x, ImGui::CalcTextSize(in_use).x) + S(28);
    const bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    for (size_t k = 0; k < s.found.size(); k++) {
        const Found& f = s.found[k];
        ImGui::PushID(int(k));
        ImGui::Dummy(ImVec2(0, S(6)));  // with the spacing either side: 18 px between results, the bars meet halfway
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImDrawListSplitter split;  // the bar under the result, drawn once its height is known
        split.Split(dl, 2);
        split.SetCurrentChannel(dl, 1);
        ImVec2 p = ImGui::GetCursorScreenPos();
        float r = S(9), lh = ImGui::GetTextLineHeight();
        status_mark(dl, ImVec2(p.x + r, p.y + lh * 0.5f), r, f.check.status);
        ImGui::SetCursorPosX(x0 + 2 * r + S(10));
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(x0 + iw - uw - S(10));
        ImGui::TextWrapped("%s", file_name(f.path).c_str());
        text_small(short_dir(f.path).c_str());
        text_small(f.check.text.c_str(), status_ink(f.check.status));
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", f.path.c_str());
        float bottom = ImGui::GetItemRectMax().y;
        ImGui::SameLine(x0 + iw - uw);
        bool taken = chosen(f.path);
        if (button(taken ? in_use : use, taken ? kWhite : kMint, !taken, uw)) {
            use_file(f.kind, f.path);
            s.open = false;
        }
        const bool focus = nav_focused();
        bottom = std::max(bottom, ImGui::GetItemRectMax().y);
        // the bar reaches halfway into the gap to the next result, and into half the list's 14 px side padding
        // (where ImGui clips a child's content)
        const float pad = S(9), side = S(7);
        const ImVec2 a(p.x - side, p.y - pad), z(p.x + iw + side, bottom + pad);
        const bool hovered = !popup && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(a, z);
        split.SetCurrentChannel(dl, 0);
        if (nx::ui::hz_nav_driving() ? focus : hovered) nx::ui::hz_focus_bar(dl, a, z, g_scale);
        split.Merge(dl);
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

struct FileCard {
    const char* id;
    int slot;
    int icon;
    const char* title;
    const char* desc;
    bool required;
    bool can_search = true;  // Search beside Browse…
};

// A card of the files page: its icon (coloured by its files' checks), title, Required or Optional and what it is,
// with Search and Browse… at the right (under the files when narrow); then `rows` draws its files at the given
// width, and the search's results follow. A file dropped on the card goes to it.
void file_card(const FileCard& c, Status st, const std::function<void(float)>& rows) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, col4(kPaper));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(g_portrait ? 14 : 20), S(16)));
    ImGui::BeginChild(c.id, ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
                      ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(10), S(6)));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float avail = ImGui::GetContentRegionAvail().x, sp = ImGui::GetStyle().ItemSpacing.x;
    const char* search_l = tr("launcher.search");
    const char* browse_l = tr("launcher.browse");
    const float sw = c.can_search ? button_width(search_l) : 0, bw = button_width(browse_l);
    const float btns = c.can_search ? sw + sp + bw : bw;
    const bool narrow = avail < btns + S(380);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float x0 = ImGui::GetCursorPosX(), r = S(g_portrait ? 20 : 24);
    // The icon, coloured by the checks, with their mark.
    ImVec2 ic(p0.x + r, p0.y + r);
    dl->AddCircleFilled(ic, r, st == Status::Empty ? (c.required ? kInkSoft : kGrey) : status_color(st));
    draw_icon(dl, c.icon, ic, r * 0.6f, kWhite);
    if (st != Status::Empty) status_mark(dl, ImVec2(ic.x + r * 0.75f, ic.y + r * 0.75f), S(9), st);
    // Title, Required/Optional, what it is.
    const float tx = 2 * r + S(14), text_w = narrow ? avail - tx : avail - tx - btns - S(20);
    ImGui::SetCursorPosX(x0 + tx);
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(x0 + tx + text_w);
    ImGui::PushFont(g_title);
    ImGui::SetWindowFontScale(0.72f * g_title_em);
    ImGui::TextWrapped("%s", c.title);
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopFont();
    const float title_h = ImGui::GetItemRectSize().y;
    if (c.required)
        badge(tr("launcher.badge.required"), rgb(252, 226, 176), rgb(170, 100, 20), title_h, text_w);
    else
        badge(tr("launcher.badge.optional"), rgb(234, 224, 198), kInkSoft, title_h, text_w);
    text_small(c.desc);
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    const float head_h = std::max(ImGui::GetItemRectSize().y, 2 * r);
    bool do_search = false, do_browse = false;
    if (!narrow) {
        ImGui::SetCursorScreenPos(ImVec2(p0.x + avail - btns, p0.y + std::max(0.0f, r - ImGui::GetFrameHeight() * 0.5f)));
        if (c.can_search) {
            do_search = button(search_l, kWhite, true, sw);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("launcher.search.where"));
            ImGui::SameLine();
        }
        do_browse = button(browse_l, kMint, true, bw);
    }
    // The files, under the title (from the card's edge on a phone).
    ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + head_h + S(10)));
    const float indent = avail > S(460) ? tx : 0, rw = avail - indent;
    if (indent > 0) ImGui::Indent(indent);
    rows(rw);
    if (narrow) {
        ImGui::Dummy(ImVec2(0, S(2)));
        float half = c.can_search ? (rw - sp) * 0.5f : rw;
        if (c.can_search) {
            do_search = button(search_l, kWhite, true, half);
            ImGui::SameLine();
        }
        do_browse = button(browse_l, kMint, true, half);
    }
    if (g_slot[c.slot].open) {
        ImGui::Dummy(ImVec2(0, S(2)));
        found_list(c.slot, rw);
    }
    if (indent > 0) ImGui::Unindent(indent);
    if (do_search) search(c.slot);
    if (do_browse) pick(slot_target(c.slot));
    // Where it is for drops (only its visible part), lit while files are dragged over it.
    SlotState& s = g_slot[c.slot];
    ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    s.min = ImVec2(std::max(wp.x, g_page_min.x), std::max(wp.y, g_page_min.y));
    s.max = ImVec2(std::min(wp.x + ws.x, g_page_max.x), std::min(wp.y + ws.y, g_page_max.y));
    if (g_dragging && slot_at(g_drag_pos) == c.slot) {
        ImGui::PushClipRect(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), false);
        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), rgb(255, 240, 196, 200), ImGui::GetStyle().ChildRounding);
        dl->AddRect(ImVec2(wp.x + S(1.5f), wp.y + S(1.5f)), ImVec2(wp.x + ws.x - S(1.5f), wp.y + ws.y - S(1.5f)), kYellow,
                    ImGui::GetStyle().ChildRounding, 0, S(3));
        const char* drop = tr("launcher.drop_here");
        ImVec2 ts = ImGui::CalcTextSize(drop);
        ImVec2 bs(ts.x + S(36), ts.y + S(14));
        ImVec2 bp(wp.x + (ws.x - bs.x) * 0.5f, wp.y + (ws.y - bs.y) * 0.5f);
        dl->AddRectFilled(bp, ImVec2(bp.x + bs.x, bp.y + bs.y), kYellow, bs.y * 0.5f);
        dl->AddText(ImVec2(bp.x + S(18), bp.y + S(7)), kInk, drop);
        ImGui::PopClipRect();
    }
    ImGui::PopStyleVar();
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

Status combined(std::initializer_list<const Item*> items) {
    Status st = Status::Empty;
    for (const Item* it : items) st = std::max(st, it->check.status);
    return st;
}

bool files_ready() {
    return !g_game.path.empty() && g_game.check.status != Status::Error;
}

void page_files() {
    heading(tr("launcher.files.title"), tr("launcher.files.text"));
    g_page_min = ImGui::GetWindowPos();
    g_page_max = ImVec2(g_page_min.x + ImGui::GetWindowSize().x, g_page_min.y + ImGui::GetWindowSize().y);
    auto single = [&](const char* id, int slot, int icon, const char* title, const char* desc, bool required,
                      const char* empty, Item& it) {
        file_card({id, slot, icon, title, desc, required}, combined({&it}), [&](float w) {
            if (file_row("file", it, false, empty, required, w)) {
                it = Item();
                save_files();
            }
        });
    };
    single("##game", kSlotGame, nx::ui::kIconLeaf, tr("launcher.item.game"), tr("launcher.item.game.desc"), true,
           tr("launcher.status.game_missing"), g_game);
    // where the game folder comes from: prepared here from the files the player extracted with their emulator
    ImGui::Dummy(ImVec2(0, S(6)));
    text_small(tr("launcher.files.prepare"));
    if (g_game.check.unprepared && prepare_built()) {
        if (button(tr("launcher.prep.this_folder"), kOk))
            g_prep_back = Page::Files, prep_open({g_game.path}, "", true);
        ImGui::SameLine();
    }
    if (button(tr("launcher.help.discord"), kBlue)) SDL_OpenURL(kDiscordUrl);
}

void actions_files() {
    actions_line();
    bool ready = files_ready();
    if (!ready) {  // why Next is off, when it fits beside it (the cards show it too)
        bool all = !g_game.path.empty();
        const char* why = tr(all ? "launcher.files.fix_errors" : "launcher.files.missing_required");
        ImGui::SameLine(0, 0);
        float room = ImGui::GetContentRegionAvail().x - button_width(tr("launcher.next")) - ImGui::GetStyle().ItemSpacing.x;
        if (ImGui::CalcTextSize(why).x * 0.84f <= room) {
            ImGui::AlignTextToFramePadding();
            ImGui::SetWindowFontScale(0.84f);
            ImGui::TextColored(col4(kInkSoft), "%s", why);
            ImGui::SetWindowFontScale(1.0f);
        }
    }
    align_right({tr("launcher.next")});
    if (button(tr("launcher.next"), kOk, ready)) {
        g_banner.clear();
        g_prereqs = check_prerequisites(g_install);
        g_page = Page::Install;
    }
}

// ---- install --------------------------------------------------------------------------------------------------

bool prereqs_block() {
    for (const Prereq& p : g_prereqs)
        if (p.status == Status::Error) return true;
    return false;
}

void page_install() {
    heading(tr("launcher.install.title"), tr("launcher.install.text"));
    // The folder.
    ImGui::PushStyleColor(ImGuiCol_ChildBg, col4(kPaper));
    ImGui::BeginChild("##where", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    {
        float avail = ImGui::GetContentRegionAvail().x, bw = button_width(tr("launcher.change"));
        bool narrow = avail < S(560);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        float r = S(22);
        dl->AddCircleFilled(ImVec2(p.x + r, p.y + r), r, kBlue);
        draw_icon(dl, nx::ui::kIconFolder, ImVec2(p.x + r, p.y + r), r * 0.6f, kWhite);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 2 * r + S(14));
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + (narrow ? avail - 2 * r - S(14) : avail - 2 * r - bw - S(34)));
        ImGui::TextWrapped("%s", g_install.c_str());
        text_small(trf("launcher.install.free", human_size(free_space(g_install))).c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        if (!narrow) ImGui::SetCursorScreenPos(ImVec2(p.x + avail - bw, p.y + std::max(0.0f, r - ImGui::GetFrameHeight() * 0.5f)));
        if (button(tr("launcher.change"), kMint, true, bw)) pick(kPickInstall);
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, S(4)));
    // This computer.
    ImGui::PushFont(g_title);
    ImGui::SetWindowFontScale(0.75f * g_title_em);
    ImGui::TextUnformatted(tr("launcher.checks.title"));
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopFont();
    bool missing_tools = false;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, col4(kPaper));
    ImGui::BeginChild("##checks", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    float col = g_portrait ? 0 : std::min(S(380), ImGui::GetContentRegionAvail().x * 0.45f);
    for (const Prereq& p : g_prereqs) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 c = ImGui::GetCursorScreenPos();
        float r = S(11), lh = ImGui::GetTextLineHeight();
        status_mark(dl, ImVec2(c.x + r, c.y + lh * 0.5f), r, p.status);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 2 * r + S(10));
        ImGui::BeginGroup();
        ImGui::TextUnformatted(tr(p.label));
        if (col > 0) ImGui::SameLine(col);
        ImGui::PushStyleColor(ImGuiCol_Text, col4(status_ink(p.status)));
        ImGui::TextWrapped("%s", p.detail.c_str());
        ImGui::PopStyleColor();
        ImGui::EndGroup();
        std::string l = p.label;
        if (p.status != Status::Ok && l != "launcher.check.disk" && l != "launcher.check.ram" && l != "launcher.check.scripts")
            missing_tools = true;
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    std::string cmd = install_command();
    if (missing_tools && !cmd.empty()) {
        ImGui::Dummy(ImVec2(0, S(2)));
        ImGui::TextWrapped("%s", tr("launcher.install.hint"));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, col4(kInk));
        ImGui::BeginChild("##cmd", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::PushStyleColor(ImGuiCol_Text, col4(kSand));
        ImGui::SetWindowFontScale(0.8f);
        ImGui::TextWrapped("%s", cmd.c_str());
        ImGui::SetWindowFontScale(1.0f);
        ImGui::PopStyleColor();
        ImGui::EndChild();
        ImGui::PopStyleColor();
        if (button(tr("launcher.copy"))) SDL_SetClipboardText(cmd.c_str()), toast(tr("launcher.copied"));
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        text_small(tr("launcher.install.other_distro"));
    }
    ImGui::Dummy(ImVec2(0, S(2)));
    text_small(tr("launcher.install.download"));
}

void start_setup(bool rebuild) {
    g_prep_flow = false;
    SetupArgs a;
    a.install_dir = rebuild ? g_build.data : g_install;
    // A rebuild keeps the game folder the install folder links to; a new setup links the chosen one.
    if (!rebuild && is_dir(g_game.path)) a.game = g_game.path;
    std::string err;
    g_log.clear();
    g_rebuild = rebuild;
    if (!setup_start(a, err)) {
        g_banner = trf("launcher.build.start_failed", err);
        return;
    }
    g_banner.clear();
    g_page = Page::Build;
}

void actions_install() {
    actions_line();
    align_right({tr("launcher.recheck"), tr("launcher.start")});
    if (button(tr("launcher.recheck"), kWhite)) g_prereqs = check_prerequisites(g_install);
    ImGui::SameLine();
    if (button(tr("launcher.start"), kOk, !prereqs_block())) {
        save_files();
        start_setup(false);
    }
}

// ---- build ----------------------------------------------------------------------------------------------------

const char* stage_label(int s) {
    static const char* keys[] = {"launcher.stage.tools",   "launcher.stage.game",   "launcher.stage.mods",
                                 "launcher.stage.recompile", "launcher.stage.shaders", "launcher.stage.fonts",
                                 "launcher.stage.build"};
    return s >= 0 && s < kStageCount ? tr(keys[s]) : tr("launcher.stage.prepare");
}

void progress_bar(float fraction, bool failed) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x, h = S(30);
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), kSandDeep, h * 0.5f);
    float fw = std::max(h, w * fraction);
    if (fraction > 0) dl->AddRectFilled(p, ImVec2(p.x + fw, p.y + h), failed ? kDanger : kMint, h * 0.5f);
    char pct[16];
    std::snprintf(pct, sizeof pct, "%d%%", int(fraction * 100 + 0.5f));
    ImVec2 ts = ImGui::CalcTextSize(pct);
    dl->AddText(ImVec2(p.x + (w - ts.x) * 0.5f, p.y + (h - ts.y) * 0.5f), kInk, pct);
    ImGui::Dummy(ImVec2(w, h));
}

void stage_list(const SetupState& s, bool failed) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, col4(kPaper));
    ImGui::BeginChild("##stages", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    for (int k = 0; k < kStageCount; k++) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 c = ImGui::GetCursorScreenPos();
        float r = S(11), lh = ImGui::GetTextLineHeight();
        ImVec2 m(c.x + r, c.y + lh * 0.5f);
        bool current = s.stage == k && !s.done[k];
        if (s.done[k]) {
            status_mark(dl, m, r, Status::Ok);
        } else if (current && failed) {
            status_mark(dl, m, r, Status::Error);
        } else if (current && s.running) {  // a turning arc
            float t = float(ImGui::GetTime());
            dl->AddCircle(m, r, kGrey, 0, S(3));
            dl->PathArcTo(m, r, t * 5.0f, t * 5.0f + 2.0f, 16);
            dl->PathStroke(kYellow, 0, S(3));
        } else {
            dl->AddCircle(m, r, kGrey, 0, S(2));
        }
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 2 * r + S(10));
        ImGui::PushStyleColor(ImGuiCol_Text, col4(s.done[k] || current ? kInk : kInkSoft));
        ImGui::TextUnformatted(stage_label(k));
        ImGui::PopStyleColor();
        if (current && s.running && k == kStageBuild && s.build_fraction > 0) {
            ImGui::SameLine();
            ImGui::TextColored(col4(kInkSoft), "%d%%", int(s.build_fraction * 100));
        }
        if (current && !s.last_line.empty()) {  // what it is doing, or the error
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 2 * r + S(10));
            ImGui::PushTextWrapPos(0);
            text_small(s.last_line.c_str(), failed ? kDanger : kInkSoft);
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

// The setup's (or the preparation's) output, following the end unless scrolled up.
void log_view(float height, const std::vector<std::string>& lines = g_log) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, col4(kInk));
    // Corners no rounder than the scrollbars are thick: a rounder one leaves their ends outside it (ImGui insets the
    // grab 3 px at most, not by the window's rounding).
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, ImGui::GetStyle().ScrollbarSize * 0.5f);
    ImGui::BeginChild("##log", ImVec2(0, height), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::PopStyleVar();
    ImGui::PushStyleColor(ImGuiCol_Text, col4(kSand));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(8), S(2)));
    ImGui::SetWindowFontScale(0.78f);
    bool follow = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4;
    ImGuiListClipper clip;
    clip.Begin(int(lines.size()));
    while (clip.Step())
        for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) ImGui::TextUnformatted(lines[size_t(i)].c_str());
    if (follow) ImGui::SetScrollHereY(1.0f);
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

// Stop drawn in the page (under the steps) this frame: the actions line leaves it out.
bool g_stop_in_page = false;

// The build's and the preparation's progress. In landscape the steps at the left with Stop under them, and at the right
// the progress bar, the time and the log as tall as the steps; stacked when narrow, Stop in the actions line.
void progress_layout(float fraction, bool failed, const std::string& times, const std::function<void()>& steps,
                     const std::vector<std::string>& lines, bool running) {
    const float avail = ImGui::GetContentRegionAvail().x;
    g_stop_in_page = false;
    if (g_portrait || avail <= S(780)) {
        progress_bar(fraction, failed);
        text_small(times.c_str());
        ImGui::Dummy(ImVec2(0, S(2)));
        steps();
        section_line(tr("launcher.build.details"));
        log_view(std::max(S(200), ImGui::GetContentRegionAvail().y - S(4) - actions_height()), lines);
        return;
    }
    const float left = std::min(S(400), avail * 0.42f);
    ImGui::BeginGroup();
    ImGui::BeginChild("##left", ImVec2(left, 0), ImGuiChildFlags_AutoResizeY);
    steps();
    ImGui::EndChild();
    const float steps_bottom = ImGui::GetItemRectMax().y;
    if (running) {
        const char* stop = tr("launcher.stop");
        ImGui::Dummy(ImVec2(0, S(4)));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (left - button_width(stop)) * 0.5f));
        if (button(stop, kDanger)) g_confirm_stop = true;
        g_stop_in_page = true;
    }
    ImGui::EndGroup();
    ImGui::SameLine(0, S(16));
    ImGui::BeginGroup();
    progress_bar(fraction, failed);
    text_small(times.c_str());
    // its dashes reach 13.33 px past the text: in by that, they span the column, not the gap beside it
    const float column_x = ImGui::GetCursorPosX();
    ImGui::SetCursorPosX(column_x + S(13.33f));
    title_line(tr("launcher.build.details"));
    ImGui::SetCursorPosX(column_x);
    log_view(std::max(S(120), steps_bottom - ImGui::GetCursorScreenPos().y), lines);
    ImGui::EndGroup();
}

void page_build() {
    SetupState s = setup_state();
    setup_lines(g_log.size(), g_log);
    if (s.finished && s.exit_code == 0 && !s.cancelled) {
        set_build(g_rebuild ? g_build.data : g_install, true);
        load_game_ini();
        rebuild_notice_done();
        g_page = Page::Home;
        toast(tr("launcher.done.title"));
        return;
    }
    const bool failed = s.finished && !s.cancelled, stopped = s.finished && s.cancelled;
    if (failed)
        heading(tr("launcher.build.failed_title"),
                (trf("launcher.build.failed", stage_label(s.stage)) + " " + tr("launcher.build.failed_hint")).c_str());
    else if (stopped)
        heading(tr("launcher.build.stopped_title"), tr("launcher.build.cancelled"));
    else
        heading(tr("launcher.build.title"), tr("launcher.build.text"));
    std::string times = trf("launcher.build.elapsed", clock_text(s.elapsed));
    if (s.running && s.eta >= 0) times += "   ·   " + trf("launcher.build.eta", clock_text(s.eta));
    progress_layout(setup_progress(s), failed, times, [&] { stage_list(s, failed); }, g_log, s.running);
}

std::string log_text(const std::vector<std::string>& lines = g_log) {
    std::string t;
    for (const std::string& l : lines) t += l + "\n";
    return t;
}

void actions_build() {
    SetupState s = setup_state();
    if (s.running && g_stop_in_page) return;  // Stop is under the steps: no line
    actions_line();
    if (s.running) {
        align_right({tr("launcher.stop")});
        if (button(tr("launcher.stop"), kDanger)) g_confirm_stop = true;
        return;
    }
    const char* logs = tr("launcher.open_logs");
    align_right({tr("launcher.copy_log"), logs, tr("launcher.retry")});
    if (button(tr("launcher.copy_log"), kWhite)) SDL_SetClipboardText(log_text().c_str()), toast(tr("launcher.copied"));
    ImGui::SameLine();
    if (button(logs, kWhite)) open_folder(parent_dir(setup_log_path()));
    ImGui::SameLine();
    if (button(tr("launcher.retry"), kOk)) start_setup(g_rebuild);
}

// ---- prepare: the game folder from the ExeFS and RomFS the player extracted (prepare_job.h) ---------------------

const BuildContents& contents(bool refresh);

std::string lower_text(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

Status severity_status(nx::prepare::Severity s) {
    return s == nx::prepare::Severity::Error ? Status::Error
         : s == nx::prepare::Severity::Warning ? Status::Warning : Status::Ok;
}

// A launcher text with its "{}" filled in order.
std::string trn(const char* key, const std::vector<std::string>& args) { return translate(key, args, key); }

std::string message_text(const nx::prepare::Message& m) { return translate(m.key, m.args, m.text); }

// The add-on folder picked that a finding is about, -1 for the game's files.
int message_dlc(const nx::prepare::Message& m) {
    for (size_t i = 0; i < g_prep.dlc.size(); i++)
        if (path_within(m.path, g_prep.dlc[i])) return int(i);
    return -1;
}

void prep_probe() {
    g_prep.probed = false;
    if (g_prep.inputs.empty()) return;
    if (g_prep_packages) probe_start(g_prep.inputs, g_prep.dlc, g_prep.prod_keys, g_prep.title_keys);
    else probe_start(g_prep.inputs, g_prep.dlc);
}

void prep_poll() {
    if (probe_poll(g_prep.serial, g_prep.probe)) g_prep.probed = true;
}

// The folder holding the RomFS found (as romfs/, extract/romfs/, or a game folder's romfs.pak): the game folder when
// it is prepared where it is. "" when the RomFS is no such folder's (two picks named otherwise, one folder holding all).
std::string prep_romfs_home() {
    if (!g_prep.probed || g_prep.probe.romfs.path.empty()) return "";
    std::string r = g_prep.probe.romfs.path;
    while (r.size() > 1 && (r.back() == '/' || r.back() == '\\')) r.pop_back();
    const std::string name = lower_text(file_name(r));
    if (name != "romfs" && name != "romfs.pak") return "";
    std::string d = parent_dir(r);
    if (name == "romfs" && lower_text(file_name(d)) == "extract") d = parent_dir(d);
    if (same_path(d, g_prep.probe.exefs)) return "";  // the ExeFS folder itself is no game folder
    return d;
}

// Where the game folder is written, and whether that is where the RomFS already is (nothing copied).
std::string prep_out_dir(bool* here = nullptr) {
    const std::string home = prep_romfs_home();
    const bool in_place = g_prep.in_place && !home.empty();
    const std::string out = in_place ? home : g_prep.out;
    if (here) *here = !home.empty() && (in_place || same_path(out, home));
    return out;
}

std::vector<std::string> prep_platforms_chosen() {
    std::vector<std::string> out;
    const std::string host = prepare_host_platform();
    for (const std::string& p : prepare_platforms())
        if (p == host || std::find(g_prep.extra.begin(), g_prep.extra.end(), p) != g_prep.extra.end()) out.push_back(p);
    return out;
}

const char* platform_label(const std::string& p) {
    if (p == "windows-x64") return tr("launcher.prep.platform.windows");
    if (p == "linux-x64") return tr("launcher.prep.platform.linux");
    if (p == "macos-arm64") return tr("launcher.prep.platform.macos");
    if (p == "android-arm64") return tr("launcher.prep.platform.android");
    return p.c_str();
}

// The game folder's check: usable or why not, the free space against what the preparation needs.
FileCheck prep_out_check() {
    bool here = false;
    const std::string out = prep_out_dir(&here);
    if (out.empty()) return {};
    if (is_file(out)) return {Status::Error, tr("launcher.prep.out.file")};
    if (!here && dir_has_other_things(out)) return {Status::Error, tr("launcher.prep.out.busy")};
    if (g_prep.probed && !here && path_within(out, g_prep.probe.romfs.path))
        return {Status::Error, tr("launcher.prep.out.in_romfs")};
    const uint64_t free = free_space(out);
    std::string again = is_prepared_folder(out) ? std::string(" · ") + tr("launcher.prep.out.again") : std::string();
    if (!g_prep.probed || !g_prep.probe.ok) return {Status::Ok, trf("launcher.install.free", human_size(free)) + again};
    const PrepareSpace sp = prepare_space(g_prep.probe, std::max<size_t>(1, prep_platforms_chosen().size()), here);
    if (free < sp.need)
        return {Status::Error, trn("launcher.prep.out.space_low", {human_size(sp.need), human_size(free)})};
    return {Status::Ok, trn("launcher.prep.out.space", {human_size(free), human_size(sp.need), human_size(sp.result)}) + again};
}

// What the prepare page lacks before Prepare can start; nullptr when it can.
const char* prep_not_ready() {
    if (!prepare_tools().problem.empty()) return tr("launcher.prep.why.tools");
    if (g_prep_packages && g_prep.prod_keys.empty()) return tr("launcher.prep.why.keys");
    if (g_prep.inputs.empty())
        return tr(g_prep_packages  ? "launcher.prep.why.packages"
                  : g_prep_archive ? "launcher.prep.why.archive"
                                   : "launcher.prep.why.game");
    if (!g_prep.probed) return tr("launcher.prep.checking");
    if (!g_prep.probe.ok) return tr("launcher.prep.why.fix");
    const Status out = prep_out_check().status;
    if (out == Status::Error || out == Status::Empty) return tr("launcher.prep.why.out");
    if (prep_platforms_chosen().empty()) return tr("launcher.prep.why.platform");
    return nullptr;
}

void prep_pick(int slot, const std::string& path) {
    g_banner.clear();
    settings().set("files.last_dir", parent_dir(path));
    settings().save();
    if (slot == kSlotPrepOut) {
        // A folder holding other things (Documents, a games folder): the game folder goes inside it.
        g_prep.out = dir_has_other_things(path) ? path_join(path, "Project Horizons Game") : path;
        g_prep.in_place = false;
        return;
    }
    if (slot == kSlotPrepKeys) {
        // prod.keys names header_key; title.keys holds rights ids only
        std::string head(1 << 16, '\0');
        size_t got = 0;
        if (SDL_IOStream* io = SDL_IOFromFile(path.c_str(), "rb")) got = SDL_ReadIO(io, head.data(), head.size()), SDL_CloseIO(io);
        head.resize(got);
        const bool prod = lower_text(head).find("header_key") != std::string::npos;
        (prod ? g_prep.prod_keys : g_prep.title_keys) = path;
        settings().set(prod ? "prepare.prod_keys" : "prepare.title_keys", path);
        settings().save();
    } else if (slot == kSlotPrepDlc) {
        if (std::find(g_prep.dlc.begin(), g_prep.dlc.end(), path) == g_prep.dlc.end()) g_prep.dlc.push_back(path);
    } else if (g_prep_packages) {  // the base game, its update: together
        if (std::find(g_prep.inputs.begin(), g_prep.inputs.end(), path) == g_prep.inputs.end()) g_prep.inputs.push_back(path);
        g_slot[kSlotPrepGame].open = false;
    } else {
        // A second folder joins the first when the first is one half only (an ExeFS, or a RomFS); else it replaces it.
        bool join = false;
        if (g_prep.inputs.size() == 1 && g_prep.inputs[0] != path && !nx::prepare::is_archive(path)) {
            nx::prepare::ProbeOptions po;
            po.verify_nso = false, po.walk_romfs = false;
            const nx::prepare::ProbeResult r = nx::prepare::probe({g_prep.inputs[0]}, po);
            join = r.has("prepare.input.no_exefs") || r.has("prepare.input.no_romfs");
        }
        if (join)
            g_prep.inputs.push_back(path);
        else
            g_prep.inputs = {path};
        g_prep_archive = g_prep.inputs.size() == 1 && nx::prepare::is_archive(path);
        g_slot[kSlotPrepGame].open = false;
    }
    prep_probe();
}

void prep_open(const std::vector<std::string>& inputs, const std::string& out, bool in_place) {
    Ini& s = settings();
    g_prep_archive = inputs.size() == 1 && nx::prepare::is_archive(inputs[0]);
    g_prep_packages = !inputs.empty() && nx::prepare::is_package(inputs[0]);
    g_prep.prod_keys = s.get("prepare.prod_keys"), g_prep.title_keys = s.get("prepare.title_keys");
    if (!is_file(g_prep.prod_keys)) g_prep.prod_keys.clear();
    if (!is_file(g_prep.title_keys)) g_prep.title_keys.clear();
    g_prep.inputs = inputs;
    g_prep.dlc.clear();
    g_prep.in_place = in_place;
    g_prep.out = !out.empty() ? out : s.get("prepare.out", default_game_dir());
    g_prep.fps60 = s.get("prepare.60fps", "1") != "0";
    g_prep.extra.clear();
    const std::string extra = s.get("prepare.platforms");
    for (size_t a = 0; a < extra.size();) {
        size_t b = extra.find(',', a);
        if (b == std::string::npos) b = extra.size();
        if (b > a) g_prep.extra.push_back(extra.substr(a, b - a));
        a = b + 1;
    }
    for (int k = kSlotPrepKeys; k <= kSlotPrepOut; k++) g_slot[k].open = false;
    g_prep_flow = true;
    g_banner.clear();
    prepare_tools(true);  // again: the player may have put them back
    prep_probe();
    g_page = Page::Prepare;
}

// A folder chosen as the game folder that is not one yet (a release): the files of a game the player extracted are
// prepared where they are; a folder prepared without this computer's code (or for another Project Horizons) is prepared
// again, keeping what is right. False when it is neither (the reason is then said as before).
bool prep_offer(const std::string& folder) {
    if (!prepare_built() || !is_dir(folder)) return false;
    const Page back = g_page == Page::Prepare || g_page == Page::Preparing ? Page::Welcome : g_page;
    if (is_prepared_folder(folder)) {
        g_prep_back = back;
        prep_open({folder}, folder, false);
        return true;
    }
    nx::prepare::ProbeOptions po;
    po.verify_nso = false, po.walk_romfs = false;
    const nx::prepare::ProbeResult r = nx::prepare::probe({folder}, po);
    if (r.exefs.empty() && r.romfs.path.empty()) return false;
    g_prep_back = back;
    prep_open({folder}, "", true);
    return true;
}

void prep_start() {
    PrepareArgs a;
    a.inputs = g_prep.inputs;
    a.dlc = g_prep.dlc;
    if (g_prep_packages) a.prod_keys = g_prep.prod_keys, a.title_keys = g_prep.title_keys;
    bool here = false;
    a.out = prep_out_dir(&here);
    a.in_place = g_prep.in_place && here;
    a.platforms = prep_platforms_chosen();
    a.variant_60fps = g_prep.fps60;
    std::string err;
    g_prep_log.clear();
    if (!prepare_start(a, err)) {
        g_banner = trf("launcher.prep.start_failed", err);
        return;
    }
    Ini& s = settings();
    if (!here) s.set("prepare.out", a.out);
    s.set("prepare.60fps", g_prep.fps60 ? "1" : "0");
    std::string extra;
    for (const std::string& p : g_prep.extra) extra += (extra.empty() ? "" : ",") + p;
    s.set("prepare.platforms", extra);
    s.save();
    g_banner.clear();
    g_prep_flow = true;
    g_page = Page::Preparing;
}

// A turning arc, as the stage running.
void spinner(ImDrawList* dl, ImVec2 c, float r) {
    float t = float(ImGui::GetTime());
    dl->AddCircle(c, r, kGrey, 0, S(3));
    dl->PathArcTo(c, r, t * 5.0f, t * 5.0f + 2.0f, 16);
    dl->PathStroke(kYellow, 0, S(3));
}

// One finding of the probe, `w` wide: its mark and its text, translated.
void message_row(const nx::prepare::Message& m, float w) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float x0 = ImGui::GetCursorPosX(), r = S(7), lh = ImGui::GetTextLineHeight() * 0.84f;
    const Status st = severity_status(m.severity);
    if (m.severity == nx::prepare::Severity::Info)
        dl->AddCircleFilled(ImVec2(p.x + r, p.y + lh * 0.5f + S(1)), S(3), kInkSoft);
    else
        status_mark(dl, ImVec2(p.x + r, p.y + lh * 0.5f + S(1)), r, st);
    ImGui::SetCursorPosX(x0 + 2 * r + S(8));
    ImGui::PushTextWrapPos(x0 + w);
    text_small(message_text(m).c_str(), m.severity == nx::prepare::Severity::Info ? kInkSoft : status_ink(st));
    ImGui::PopTextWrapPos();
}

// What a picked folder was found to be: the ExeFS, the RomFS, both, or neither.
const char* prep_role(const std::string& in) {
    const nx::prepare::ProbeResult& r = g_prep.probe;
    if (r.layout == nx::prepare::Layout::Archive && r.archive == in && !g_prep_packages)
        return tr("launcher.prep.role.archive");
    for (const nx::prepare::Message& m : r.messages)  // an NSP or XCI file: what it holds (English, as the reader says)
        if (m.key == "prepare.input.package" && m.path == in && m.args.size() == 2) return m.args[1].c_str();
    const bool ex = !r.exefs.empty() && path_within(r.exefs, in);
    const bool ro = !r.romfs.path.empty() && path_within(r.romfs.path, in);
    if (ex && ro) return tr("launcher.prep.role.both");
    if (ex) return tr("launcher.prep.role.exefs");
    if (ro) return tr("launcher.prep.role.romfs");
    return tr("launcher.prep.role.none");
}

void card_title(const char* title) {
    ImGui::PushFont(g_title);
    ImGui::SetWindowFontScale(0.72f * g_title_em);
    ImGui::TextWrapped("%s", title);
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopFont();
}

// The platforms the game's code is compiled for (this computer's always) and the native 60 FPS.
void prep_options_card() {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, col4(kPaper));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(g_portrait ? 14 : 20), S(16)));
    ImGui::BeginChild("##prepopts", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding |
                      ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float r = S(g_portrait ? 20 : 24), x0 = ImGui::GetCursorPosX(), tx = 2 * r + S(14);
    dl->AddCircleFilled(ImVec2(p0.x + r, p0.y + r), r, kOk);
    draw_icon(dl, nx::ui::kIconGear, ImVec2(p0.x + r, p0.y + r), r * 0.6f, kWhite);
    ImGui::SetCursorPosX(x0 + tx);
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(0);
    card_title(tr("launcher.prep.options"));
    text_small(tr("launcher.prep.platforms"));
    ImGui::Dummy(ImVec2(0, S(2)));
    const std::string host = prepare_host_platform();
    float x = 0;
    const float room = ImGui::GetContentRegionAvail().x;
    for (const std::string& p : prepare_platforms()) {
        const bool own = p == host;
        bool on = own || std::find(g_prep.extra.begin(), g_prep.extra.end(), p) != g_prep.extra.end();
        std::string label = platform_label(p);
        if (own) label += std::string(" · ") + tr("launcher.prep.platform.this");
        const float w = toggle_width(label.c_str());
        if (x > 0 && x + S(24) + w <= room)
            ImGui::SameLine(0, S(24));
        else
            x = 0;
        x += (x > 0 ? S(24) : 0) + w;
        ImGui::BeginDisabled(own);  // Play needs it: always built
        if (toggle(label.c_str(), &on) && !own) {
            auto it = std::find(g_prep.extra.begin(), g_prep.extra.end(), p);
            if (on && it == g_prep.extra.end()) g_prep.extra.push_back(p);
            if (!on && it != g_prep.extra.end()) g_prep.extra.erase(it);
        }
        nav_item();
        ImGui::EndDisabled();
    }
    ImGui::Dummy(ImVec2(0, S(4)));
    bool fps = g_prep.fps60;
    if (toggle(tr("launcher.prep.fps60"), &fps)) g_prep.fps60 = fps;
    text_small(tr("launcher.prep.fps60.desc"));
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

// The prepare page's text of this key for the files it takes: extracted folders, an NX or NUP file, NSP and XCI files.
const char* prep_tr(const char* extract, const char* archive, const char* packages) {
    return tr(g_prep_packages ? packages : g_prep_archive ? archive : extract);
}

// NSP and XCI files: the player's prod.keys (and title.keys, which only files with no ticket need), the first step.
void prep_keys_card() {
    file_card({"##prepkeys", kSlotPrepKeys, nx::ui::kIconKey, tr("launcher.prep.keys"), tr("launcher.prep.keys.desc"), true,
               false}, g_prep.prod_keys.empty() ? Status::Empty : Status::Ok, [&](float w) {
        Item prod{g_prep.prod_keys, {Status::Ok, tr("launcher.prep.keys.prod")}};
        if (file_row("prod", prod, false, tr("launcher.prep.keys.prod.empty"), true, w)) {
            g_prep.prod_keys.clear(), settings().set("prepare.prod_keys", ""), settings().save();
            prep_probe();
        }
        Item title{g_prep.title_keys, {Status::Ok, tr("launcher.prep.keys.title")}};
        if (file_row("title", title, false, tr("launcher.prep.keys.title.empty"), true, w)) {
            g_prep.title_keys.clear(), settings().set("prepare.title_keys", ""), settings().save();
            prep_probe();
        }
    });
    ImGui::Dummy(ImVec2(0, S(2)));
}

void page_prepare() {
    prep_poll();
    heading(prep_tr("launcher.prep.title", "launcher.prep.archive.title", "launcher.prep.packages.title"),
            prep_tr("launcher.prep.text", "launcher.prep.archive.text", "launcher.prep.packages.text"));
    g_page_min = ImGui::GetWindowPos();
    g_page_max = ImVec2(g_page_min.x + ImGui::GetWindowSize().x, g_page_min.y + ImGui::GetWindowSize().y);
    if (const PrepareTools& t = prepare_tools(); !t.problem.empty()) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, col4(kSand));
        ImGui::BeginChild("##tools", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::PushStyleColor(ImGuiCol_Text, col4(kDanger));
        ImGui::TextWrapped("%s", trf("launcher.prep.tools_missing", t.problem).c_str());
        ImGui::PopStyleColor();
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::Dummy(ImVec2(0, S(2)));
    }
    const bool probing = !g_prep.inputs.empty() && !g_prep.probed;
    // The findings: the game's files', and each add-on's.
    Status game_st = Status::Empty;
    std::vector<const nx::prepare::Message*> game_msgs;
    std::vector<std::vector<const nx::prepare::Message*>> dlc_msgs(g_prep.dlc.size());
    std::vector<Status> dlc_st(g_prep.dlc.size(), Status::Empty);
    if (g_prep.probed)
        for (const nx::prepare::Message& m : g_prep.probe.messages) {
            const int d = message_dlc(m);
            if (d >= 0) {
                dlc_msgs[size_t(d)].push_back(&m);
                dlc_st[size_t(d)] = std::max(dlc_st[size_t(d)], severity_status(m.severity));
            } else {
                game_st = std::max(game_st, severity_status(m.severity));
                // the rows say which is which
                if (m.key != "prepare.input.found" && m.key != "prepare.input.package") game_msgs.push_back(&m);
            }
        }
    // what stops the preparation first, then what is only said
    std::stable_sort(game_msgs.begin(), game_msgs.end(), [](const nx::prepare::Message* a, const nx::prepare::Message* b) {
        return int(a->severity) > int(b->severity);
    });
    if (g_prep.probed && !g_prep.inputs.empty() && game_st == Status::Empty) game_st = Status::Ok;

    if (g_prep_packages) prep_keys_card();
    // NSP and XCI files once the keys are there
    const bool no_keys = g_prep_packages && g_prep.prod_keys.empty();
    ImGui::BeginDisabled(no_keys);
    const FileCard game_card =
        g_prep_packages  ? FileCard{"##prepgame", kSlotPrepGame, nx::ui::kIconBox, tr("launcher.prep.packages.card"),
                                    tr("launcher.prep.packages.card.desc"), true, false}
        : g_prep_archive ? FileCard{"##prepgame", kSlotPrepGame, nx::ui::kIconBox, tr("launcher.prep.archive.card"),
                                    tr("launcher.prep.archive.card.desc"), true, false}
                         : FileCard{"##prepgame", kSlotPrepGame, nx::ui::kIconLeaf, tr("launcher.prep.game"),
                                    tr("launcher.prep.game.desc"), true};
    file_card(game_card, game_st, [&](float w) {
        if (g_prep.inputs.empty())
            file_row("none", Item(), false,
                     prep_tr("launcher.prep.game.empty", "launcher.prep.archive.empty", "launcher.prep.packages.empty"),
                     true, w);
        for (size_t k = 0; k < g_prep.inputs.size(); k++) {
            Item it{g_prep.inputs[k], {}};
            const char* role = probing ? tr("launcher.prep.checking") : prep_role(it.path);
            it.check = {probing ? Status::Empty : role == tr("launcher.prep.role.none") ? Status::Error : game_st, role};
            ImGui::PushID(int(k));
            const bool cleared = file_row(k == 0 ? "in0" : "in1", it, false, "", true, w);
            ImGui::PopID();
            if (cleared) {
                g_prep.inputs.erase(g_prep.inputs.begin() + long(k));
                prep_probe();
                break;
            }
        }
        if (probing) {
            const ImVec2 c = ImGui::GetCursorScreenPos();
            spinner(ImGui::GetWindowDrawList(), ImVec2(c.x + S(8), c.y + ImGui::GetTextLineHeight() * 0.45f), S(7));
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + S(24));
            text_small(tr("launcher.prep.checking_long"));
        } else {
            for (const nx::prepare::Message* m : game_msgs) message_row(*m, w);
        }
        if (!probing && g_prep.inputs.size() == 1 &&
            (g_prep.probe.has("prepare.input.no_exefs") || g_prep.probe.has("prepare.input.no_romfs")))
            text_small(tr("launcher.prep.game.add_other"), kDanger);
    });
    ImGui::Dummy(ImVec2(0, S(2)));

    if (!g_prep_archive) {  // in file mode the add-ons come from the file
        Status all_dlc = Status::Empty;
        for (Status s : dlc_st) all_dlc = std::max(all_dlc, s == Status::Empty && g_prep.probed ? Status::Ok : s);
        file_card({"##prepdlc", kSlotPrepDlc, nx::ui::kIconHouse, tr("launcher.prep.dlc"),
                   prep_tr("launcher.prep.dlc.desc", "launcher.prep.dlc.desc", "launcher.prep.packages.dlc.desc"), false,
                   false}, all_dlc, [&](float w) {
            if (g_prep.dlc.empty())
                file_row("none", Item(), false,
                         prep_tr("launcher.prep.dlc.empty", "launcher.prep.dlc.empty", "launcher.prep.packages.dlc.empty"),
                         false, w);
            for (size_t k = 0; k < g_prep.dlc.size(); k++) {
                ImGui::PushID(int(k));
                Item it{g_prep.dlc[k], {}};
                // its row says its first error, else what it holds (prepare.dlc.summary, .named); the other findings follow
                std::vector<const nx::prepare::Message*> ms;
                for (const nx::prepare::Message* m : dlc_msgs[k])  // what the file holds: said by its add-on's summary
                    if (m->key != "prepare.input.package") ms.push_back(m);
                auto rank = [](const nx::prepare::Message* m) {
                    if (m->severity == nx::prepare::Severity::Error) return 0;
                    return m->key == "prepare.dlc.summary" || m->key == "prepare.dlc.named" ? 1 : 2;
                };
                std::stable_sort(ms.begin(), ms.end(), [&](const nx::prepare::Message* a, const nx::prepare::Message* b) {
                    return rank(a) < rank(b);
                });
                if (probing)
                    it.check = {Status::Empty, tr("launcher.prep.checking")};
                else if (!g_prep.probed)
                    it.check = {Status::Empty, tr("launcher.prep.dlc.with_game")};
                else
                    it.check = {dlc_st[k] == Status::Empty ? Status::Ok : dlc_st[k],
                                ms.empty() ? std::string(tr("launcher.prep.dlc.ok")) : message_text(*ms[0])};
                const bool cleared = file_row("dlc", it, false, "", false, w);
                for (size_t i = 1; g_prep.probed && i < ms.size(); i++) message_row(*ms[i], w);
                ImGui::PopID();
                if (cleared) {
                    g_prep.dlc.erase(g_prep.dlc.begin() + long(k));
                    prep_probe();
                    break;
                }
            }
        });
        ImGui::Dummy(ImVec2(0, S(2)));
    }
    ImGui::EndDisabled();

    const FileCheck oc = prep_out_check();
    file_card({"##prepout", kSlotPrepOut, nx::ui::kIconFolder, tr("launcher.prep.out"),
               prep_tr("launcher.prep.out.desc", "launcher.prep.archive.out.desc", "launcher.prep.archive.out.desc"),
               true, false}, oc.status, [&](float w) {
        Item it{prep_out_dir(), oc};
        if (file_row("out", it, false, tr("launcher.prep.out.empty"), true, w))
            g_prep.out = default_game_dir(), g_prep.in_place = false;
        const std::string home = prep_romfs_home();
        if (!home.empty() && !same_path(g_prep.out, home)) {
            ImGui::Dummy(ImVec2(0, S(2)));
            bool v = g_prep.in_place;
            if (toggle(tr("launcher.prep.in_place"), &v)) g_prep.in_place = v;
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
            text_small(trf("launcher.prep.in_place.desc", home).c_str());
            ImGui::PopTextWrapPos();
        }
    });
    ImGui::Dummy(ImVec2(0, S(2)));
    prep_options_card();
    ImGui::Dummy(ImVec2(0, S(4)));
    text_small(prep_tr("launcher.prep.how", "launcher.prep.archive.how", "launcher.prep.packages.how"));
    if (g_portrait) {
        ImGui::Dummy(ImVec2(0, S(2)));
        text_small(tr("launcher.welcome.legal"));
    }
}

void actions_prepare() {
    actions_line();
    const char* why = prep_not_ready();
    const char* go = tr("launcher.prep.start");
    if (why) {  // why Prepare is off, when it fits beside it
        ImGui::SameLine(0, 0);
        float room = ImGui::GetContentRegionAvail().x - button_width(go) - ImGui::GetStyle().ItemSpacing.x;
        if (ImGui::CalcTextSize(why).x * 0.84f <= room) {
            ImGui::AlignTextToFramePadding();
            ImGui::SetWindowFontScale(0.84f);
            ImGui::TextColored(col4(kInkSoft), "%s", why);
            ImGui::SetWindowFontScale(1.0f);
        }
    }
    align_right({go});
    if (button(go, kOk, why == nullptr)) prep_start();
}

// ---- preparing: the stages running ----------------------------------------------------------------------------

const char* prep_stage_label(int s) {
    static const char* keys[] = {"launcher.prep.stage.check",  "launcher.prep.stage.exefs",   "launcher.prep.stage.recompile",
                                 "launcher.prep.stage.shaders", "launcher.prep.stage.packs",  "launcher.prep.stage.compile",
                                 "launcher.prep.stage.finish"};
    return s >= kPrepCheck && s <= kPrepFinish ? tr(keys[s - kPrepCheck]) : tr("launcher.stage.prepare");
}

void prep_stage_list(const PrepareState& s, bool failed) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, col4(kPaper));
    ImGui::BeginChild("##prepstages", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    for (int k = kPrepCheck; k <= kPrepFinish; k++) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 c = ImGui::GetCursorScreenPos();
        const float r = S(11), lh = ImGui::GetTextLineHeight();
        const ImVec2 m(c.x + r, c.y + lh * 0.5f);
        const bool current = s.stage == k && !s.done[k];
        if (s.done[k])
            status_mark(dl, m, r, Status::Ok);
        else if (current && failed)
            status_mark(dl, m, r, Status::Error);
        else if (current && s.running)
            spinner(dl, m, r);
        else
            dl->AddCircle(m, r, kGrey, 0, S(2));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 2 * r + S(10));
        ImGui::PushStyleColor(ImGuiCol_Text, col4(s.done[k] || current ? kInk : kInkSoft));
        std::string label = prep_stage_label(k);
        if (k == kPrepCompile && current && s.platforms > 1)
            label += "  " + trn("launcher.prep.platform_n", {std::to_string(s.platform), std::to_string(s.platforms)});
        ImGui::TextUnformatted(label.c_str());
        ImGui::PopStyleColor();
        if (current && s.running && s.fraction > 0) {
            ImGui::SameLine();
            ImGui::TextColored(col4(kInkSoft), "%d%%", int(s.fraction * 100));
        }
        if (current && s.running && !s.item.empty()) {  // what it is doing
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 2 * r + S(10));
            ImGui::PushTextWrapPos(0);
            text_small(s.item.substr(0, 160).c_str());
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

// The heading's text when the preparation stopped on an error: where, and what to do.
std::string prep_failure_text(const PrepareState& s) {
    if (s.rc == 2) return tr("launcher.prep.refused");
    // not the RomFS's fault, nor an antivirus's for sure: the details below say what it is
    const bool blocked = prepare_blocked(s.error);
    const char* hint = blocked ? tr("launcher.prep.hint.other")
                     : s.stage == kPrepCompile ? tr("launcher.prep.hint.compile")
                     : s.stage == kPrepShaders ? tr("launcher.prep.hint.shaders") : tr("launcher.prep.hint.other");
    return trf("launcher.prep.failed", prep_stage_label(s.stage)) + " " + hint;
}

void prep_done(const PrepareState& s) {
    g_banner.clear();
    if (!player_beside().empty()) {  // a release: the folder is the game folder, played as it is
        set_build(s.out, true);
        if (*g_build_problem == 0) {
            load_game_ini();
            contents(true);
            rebuild_notice_done();
            g_prep_flow = false;
            g_page = Page::Home;  // Play is there, with the rest a prepared game offers
            toast(tr("launcher.done.title"));
        } else {
            g_banner = trf("launcher.build_invalid", tr(g_build_problem));
            g_page = Page::Prepare;
        }
        return;
    }
    use_file(Kind::Game, s.out);  // a checkout: the setup builds the game from it
    g_prep_flow = false;
    g_page = Page::Files;
}

void page_preparing() {
    const PrepareState s = prepare_state();
    prepare_lines(g_prep_log.size(), g_prep_log);
    if (s.finished && s.rc == 0) return prep_done(s);
    const bool failed = s.finished && s.rc != 4, stopped = s.finished && s.rc == 4;
    if (failed)
        heading(tr("launcher.prep.failed_title"), prep_failure_text(s).c_str());
    else if (stopped)
        heading(tr("launcher.prep.stopped_title"), tr("launcher.prep.cancelled"));
    else
        heading(tr("launcher.prep.running_title"), tr("launcher.prep.running_text"));
    if (failed) {  // what went wrong: the check's findings translated, else the stage's own words
        std::vector<const nx::prepare::Message*> errors;
        for (const nx::prepare::Message& m : s.messages)
            if (m.severity == nx::prepare::Severity::Error) errors.push_back(&m);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, col4(kSand));
        ImGui::BeginChild("##preperror", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
        const float w = ImGui::GetContentRegionAvail().x;
        if (s.stage == kPrepCheck && !errors.empty()) {
            for (const nx::prepare::Message* m : errors) message_row(*m, w);
        } else {
            ImGui::PushStyleColor(ImGuiCol_Text, col4(kDanger));
            ImGui::TextWrapped("%s", s.error.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::Dummy(ImVec2(0, S(2)));
    }
    progress_layout(float(s.overall), failed, trf("launcher.build.elapsed", clock_text(s.elapsed)),
                    [&] { prep_stage_list(s, failed); }, g_prep_log, s.running);
}

void actions_preparing() {
    if (prepare_running() && g_stop_in_page) return;  // Stop is under the steps: no line
    actions_line();
    if (prepare_running()) {
        align_right({tr("launcher.stop")});
        if (button(tr("launcher.stop"), kDanger)) g_confirm_stop = true;
        return;
    }
    const char* logs = tr("launcher.open_logs");
    align_right({tr("launcher.copy_log"), logs, tr("launcher.retry")});
    if (button(tr("launcher.copy_log"), kWhite))
        SDL_SetClipboardText(log_text(g_prep_log).c_str()), toast(tr("launcher.copied"));
    ImGui::SameLine();
    if (button(logs, kWhite)) open_folder(parent_dir(prepare_log_path()));
    ImGui::SameLine();
    if (button(tr("launcher.retry"), kOk)) prep_start();
}

// ---- done and home --------------------------------------------------------------------------------------------

// Set by play(): the launcher stays up, saying so, until the game's window is there to take its place.
double g_opening_since = -1;
bool g_shader_open = false;    // the shader cache builder runs (shader_popup)
bool g_shaders_ready = false;  // it has finished: the next play() starts the game

void play() {
    if (g_opening_since >= 0 || update_pending()) return;  // already starting, or the launcher about to restart
    if (const char* missing = cpu_missing_feature()) {  // the game would stop at once
        g_banner = trf("launcher.cpu_unsupported", missing);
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
    if (!g_shaders_ready) {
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
void opening_overlay() {
    if (g_opening_since < 0) return;
    double t = ImGui::GetTime() - g_opening_since;
#if defined(_WIN32)
    const double kGiveUp = 90;  // the game shows its window after a minute at most
#else
    const double kGiveUp = 3;
#endif
    // Once the game's window is there the launcher's hides, and goes when its sound logo has played out.
    static bool hidden = false;
    if (!hidden && (game_window_shown() || t > kGiveUp)) SDL_HideWindow(g_window), hidden = true;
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

// The Importer's big button: sun yellow on a deeper lip, bark ink in the title font; hovered it lifts off the lip,
// pressed it sinks onto it. During the countdown (`sub`, its second line) it stays lifted; after the countdown was
// cancelled it stays calm until the pointer leaves. `color` is unused: Play is the one action that matters.
bool big_button(const char* label, int icon, ImU32 color, float w, float h, const char* sub = nullptr,
                bool enabled = true) {
    (void)color;
    const float lip = S(5);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!enabled);
    bool clicked = nav_card("##play", ImVec2(w, h + lip), true);
    ImGui::EndDisabled();
    const bool live = !sub;
    float t = enabled ? hover_anim() : 0;
    if (sub) t = 1;
    else if (!live) t = 0;
    const bool selected = enabled && (t > 0.5f || nav_focused() || (live && ImGui::IsItemActive()));
    if (selected) g_animating = true;  // the stripes move
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 ink = nx::ui::hz_button_face(dl, p, ImVec2(p.x + w, p.y + h + lip),
                                             !enabled   ? nx::ui::kHzButtonDisabled
                                             : selected ? nx::ui::kHzButtonSelected : nx::ui::kHzButtonNormal, g_scale);
    p.y += lip * 0.5f;
    float ir = h * 0.2f, pad = S(12), avail = w - ir * 2 - pad - S(24);
    if (ir > S(16)) ir = S(16);
    float fs = font_size(g_title) * 0.9f;
    ImVec2 ts = measure(g_title, fs, label, -1);
    if (ts.x > avail && avail > 0) fs *= avail / ts.x, ts = measure(g_title, fs, label, -1);
    float sub_fs = 0, gap = 0;
    ImVec2 ss(0, 0);
    if (sub && *sub) {
        sub_fs = font_size(g_body) * 0.8f;
        ss = measure(g_body, sub_fs, sub, -1);
        if (ss.x > avail && avail > 0) sub_fs *= avail / ss.x, ss = measure(g_body, sub_fs, sub, -1);
        gap = S(2);
    }
    float text_h = ts.y + (sub ? gap + ss.y : 0);
    float total = std::max(ts.x, ss.x) + ir * 2 + pad;
    float x = p.x + (w - total) * 0.5f;
    float ty = p.y + (h - text_h) * 0.5f;
    draw_icon(dl, icon, ImVec2(x + ir, p.y + h * 0.5f), ir, ink);
    float tx = x + ir * 2 + pad;
    dl->AddText(g_title, fs, ImVec2(tx + (std::max(ts.x, ss.x) - ts.x) * 0.5f, ty), ink, label);
    if (sub && *sub)
        dl->AddText(g_body, sub_fs, ImVec2(tx + (std::max(ts.x, ss.x) - ss.x) * 0.5f, ty + ts.y + gap), ink, sub);
    return clicked && enabled;
}

void centered(const char* text, ImFont* font, float size_mul, ImU32 color) {
    float w = ImGui::GetContentRegionAvail().x;
    float fs = font_size(font) * size_mul;
    float wrap = std::min(w, S(760));
    ImVec2 ts = measure(font, fs, text, wrap);
    ImVec2 p = ImGui::GetCursorScreenPos();
    // Line by line, each centred.
    const char* s = text;
    float y = p.y;
    while (*s) {
        const char* e = font->CalcWordWrapPositionA(fs / font->FontSize, s, s + std::strlen(s), wrap);
        if (e == s) e++;
        ImVec2 ls = font->CalcTextSizeA(fs, FLT_MAX, 0, s, e);
        ImGui::GetWindowDrawList()->AddText(font, fs, ImVec2(p.x + (w - ls.x) * 0.5f, y), color, s, e);
        y += fs * 1.25f;
        s = e;
        while (*s == ' ' || *s == '\n') s++;
    }
    ImGui::Dummy(ImVec2(w, std::max(ts.y, y - p.y)));
}

void hero(int icon, ImU32 color, float r) {
    float w = ImGui::GetContentRegionAvail().x;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 c(p.x + w * 0.5f, p.y + r);
    dl->AddCircleFilled(c, r + S(10), kSandDeep);
    dl->AddCircleFilled(c, r, color);
    draw_icon(dl, icon, c, r * 0.6f, kWhite);
    ImGui::Dummy(ImVec2(w, 2 * r + S(14)));
}

void select_save_profile(const std::string& id, bool start_empty) {
    if (id == g_save_profile_active) return;
    std::string err;
    bool partial = false;
    g_saves_partial_id.clear();
    if (!nx::save_profiles::activate_profile(g_build.data, id, &err, {}, start_empty, &partial)) {
        refresh_save_profiles();  // what is in play now
        if (partial) {  // asked on the Saves window
            if (!g_profiles_notice) g_banner.clear();  // an older error; a notice about the islands stays
            g_saves_partial_id = id, g_saves_open = true;
            return;
        }
        g_banner = trf("launcher.profiles.switch_failed", err);
        return;
    }
    g_profiles_notice = false;
    settings().set("launcher.save_profile", id);
    settings().save();
    g_save_profile_active = id;
    g_save_profiles = nx::save_profiles::list_profiles(g_build.data);
    g_banner.clear();
}

void play_button(float w, float h = 0) {
    if (h <= 0) h = S(80);
    if (big_button(tr("launcher.play"), nx::ui::kIconPlay, kOk, w, h, nullptr, !update_pending())) play();
}

// A row of the home page's list, as the settings screen's (setting_line): a tinted badge with its icon, the name, what
// it holds now at the right (`note`). Lit (hovered, or focused while a controller drives), the focus bar lies under it
// and `desc` is the footer's explanation; a row that is off explains itself there too, hovered.
bool home_row(const char* id, int icon, ImU32 color, const char* title, const char* note, const char* desc, bool enabled) {
    const float pitch = S(53.33f), bar = S(49.33f), inset = S(26.67f), r = S(16);
    const float w = ImGui::GetContentRegionAvail().x;
    ImFont* f = g_fonts.large ? g_fonts.large : g_body;
    const float fs = f->FontSize * ImGui::GetIO().FontGlobalScale;  // the rows' size (setting_line)
    const float nfs = fs * 0.784f;  // the note dimmed at the footer explanation's size
    const ImVec2 ns = note ? measure(f, nfs, note, -1) : ImVec2(0, 0);
    const float x = S(12) + 2 * r + S(14), note_w = note ? ns.x + S(16) : 0;
    const float text_w = std::max(1.0f, w - x - inset - note_w);
    const ImVec2 ts = measure(f, fs, title, text_w);
    const float h = std::max(pitch, ts.y + S(12));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!enabled);
    const bool clicked = nav_card(id, ImVec2(w, h + S(2)), false, true);  // + S(2): setting_line's pitch
    ImGui::EndDisabled();
    if (enabled) hover_anim();  // the pointing hand
    const bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    const bool hovered = !popup && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    const bool lit = nx::ui::hz_nav_driving() ? nav_focused() : hovered;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (lit && enabled) {
        const float top = h > pitch ? p.y + S(2) : p.y + (pitch - bar) * 0.5f;
        nx::ui::hz_focus_bar(dl, ImVec2(p.x, top), ImVec2(p.x + w, h > pitch ? p.y + h - S(2) : top + bar), g_scale);
    }
    if (lit && desc) g_footer = desc;
    const ImVec2 c(p.x + S(12) + r, p.y + h * 0.5f);
    const ImU32 col = enabled ? color : kGrey;
    dl->AddCircleFilled(c, r, col);
    draw_icon(dl, icon, c, r * 0.62f, kWhite);
    dl->AddText(f, fs, ImVec2(p.x + x, std::round(p.y + (h - ts.y) * 0.5f)), enabled ? kInk : kInkSoft, title, nullptr,
                text_w);
    if (note)
        dl->AddText(f, nfs, ImVec2(p.x + w - inset - (note_w - S(16)), std::round(p.y + (h - ns.y) * 0.5f)), kInkSoft,
                    note);
    return clicked && enabled;
}

// ---- what the build holds: its version and its add-on content ---------------------------------------------------

bool g_addons_open = false;
double g_addons_since = 0;

const BuildContents& contents(bool refresh = false) {
    static std::string for_data;
    static BuildContents c;
    if (refresh || for_data != g_build.data) for_data = g_build.data, c = build_contents(g_build.data);
    return c;
}

std::string size_text(uint64_t bytes) {
    char t[32];
    if (bytes >= (1ull << 30)) std::snprintf(t, sizeof t, "%.1f GB", double(bytes) / double(1ull << 30));
    else std::snprintf(t, sizeof t, "%.0f MB", std::max(1.0, double(bytes) / double(1ull << 20)));
    return t;
}

float out_cubic(double x) { return float(1 - std::pow(1 - std::clamp(x, 0.0, 1.0), 3.0)); }

std::string profile_save_folder(const std::string& id) {
    std::string base = g_build.data + "/user/profiles/" + id;
    std::string save = base + "/device_save";
    return is_dir(save) ? save : base;
}

// The add-on content, one card each: its number, size and files, and that the game loads it.
void addons_popup() {
    if (g_addons_open) ImGui::OpenPopup("addons");
    // Fades in (180 ms, decelerating), right after the pill was pressed.
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, out_cubic((ImGui::GetTime() - g_addons_since) / 0.18));
    ImGui::SetNextWindowSize(ImVec2(std::min(ImGui::GetIO().DisplaySize.x * 0.9f, S(520)), 0));
    if (ImGui::BeginPopupModal("addons", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
        const BuildContents& c = contents();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        float r = S(18);
        dl->AddCircleFilled(ImVec2(p.x + r, p.y + r), r, c.addons.empty() ? kGrey : kOk);
        draw_icon(dl, nx::ui::kIconBox, ImVec2(p.x + r, p.y + r), r * 0.6f, kWhite);
        float fs = font_size(g_title) * 0.8f;
        dl->AddText(g_title, fs, ImVec2(p.x + 2 * r + S(12), p.y + r - fs * 0.6f), kInk, tr("launcher.addons.title"));
        ImGui::Dummy(ImVec2(0, 2 * r + S(12)));
        if (c.addons.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, col4(kInkSoft));
            ImGui::TextWrapped("%s", tr("launcher.addons.empty"));
            ImGui::PopStyleColor();
        }
        for (size_t k = 0; k < c.addons.size(); k++) {
            const AddOn& o = c.addons[k];
            float w = ImGui::GetContentRegionAvail().x, h = S(58);
            ImVec2 q = ImGui::GetCursorScreenPos();
            // The cards settle into place one after the other (40 ms apart, 6 px).
            float e = out_cubic((ImGui::GetTime() - g_addons_since - 0.04 * double(k)) / 0.22);
            q.y += (1 - e) * S(6);
            dl->AddRectFilled(q, ImVec2(q.x + w, q.y + h), rgb(255, 252, 242, int(255 * e)), S(16));
            dl->AddRect(q, ImVec2(q.x + w, q.y + h), rgb(232, 220, 190, int(255 * e)), S(16), 0, S(1));
            float cr = S(15);
            ImVec2 cc(q.x + S(14) + cr, q.y + h * 0.5f);
            dl->AddCircleFilled(cc, cr, kOk);
            draw_icon(dl, nx::ui::kIconBox, cc, cr * 0.6f, kWhite);
            std::string title = trf("launcher.addons.item", std::to_string(o.index));
            std::string sub = size_text(o.bytes) + "  \xC2\xB7  " + trf("launcher.addons.files", std::to_string(o.files));
            float bfs = font_size(g_body);
            dl->AddText(g_body, bfs, ImVec2(cc.x + cr + S(12), q.y + S(9)), kInk, title.c_str());
            dl->AddText(g_body, bfs * 0.8f, ImVec2(cc.x + cr + S(12), q.y + S(9) + bfs * 1.15f), kInkSoft, sub.c_str());
            // Loaded: a green check and the word, at the right.
            const char* ok = tr("launcher.addons.loaded");
            ImVec2 os = measure(g_body, bfs * 0.85f, ok, -1);
            float ox = q.x + w - S(14) - os.x;
            dl->AddText(g_body, bfs * 0.85f, ImVec2(ox, q.y + (h - os.y) * 0.5f), kInk, ok);
            ImVec2 kc(ox - S(16), q.y + h * 0.5f);
            dl->AddCircleFilled(kc, S(10), kOk);
            draw_icon(dl, nx::ui::kIconCheck, kc, S(6), kWhite);
            ImGui::Dummy(ImVec2(w, h + S(8)));
        }
        ImGui::Dummy(ImVec2(0, S(4)));
        align_right({tr("launcher.addons.close")});
        if (button(tr("launcher.addons.close"), kWhite) || ImGui::IsKeyPressed(ImGuiKey_Escape) ||
            ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
            g_addons_open = false, ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

// Import save: a folder or .zip the player picks, or one of the saves found on this computer (emulators, Project Dodo,
// other Project Horizons copies, JKSV / Checkpoint on an SD card: saves.h). Over the Saves window.
void save_import_popup() {
    SaveScan& d = g_save_scan;
    if (!ImGui::IsPopupOpen("import_save")) {
        ImGui::OpenPopup("import_save");
        std::lock_guard lk(d.lock);
        if (!d.scanning) {  // again each time it opens: a card put in, an emulator played since
            d.scanning = true;
            std::thread([&d] {
                std::vector<nx::saves::Found> found = nx::saves::detect_emulator_saves();
                std::lock_guard lk(d.lock);
                d.scanned = true, d.found = std::move(found), d.scanning = false;
            }).detach();
        }
    }
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize(ImVec2(std::min(ds.x * 0.9f, S(640)), std::min(ds.y * 0.9f, S(620))));
    if (!ImGui::BeginPopupModal("import_save", nullptr,
                                ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove))
        return;
    bool scanning, scanned;
    std::vector<nx::saves::Found> found;
    {
        std::lock_guard lk(d.lock);
        scanning = d.scanning, scanned = d.scanned, found = d.found;
    }
    bool done = false;
    ImGui::TextUnformatted(tr("launcher.saves.import_new"));
    ImGui::Dummy(ImVec2(0, S(6)));
    ImGui::TextUnformatted(tr("launcher.saves.import_manual"));
    text_small(tr("launcher.saves.import_manual_hint"));
    ImGui::Dummy(ImVec2(0, S(2)));
    if (button(tr("launcher.saves.import_choose"), kBlue)) pick(kPickSaveImport), done = true;
    ImGui::Dummy(ImVec2(0, S(6)));
    ImGui::TextUnformatted(tr("launcher.saves.import_found"));
    text_small(tr("launcher.saves.import_found_hint"));
    ImGui::Dummy(ImVec2(0, S(2)));
    const char* import_l = tr("launcher.saves.import_this");
    const float footer = S(16) + ImGui::GetFrameHeight();
    ImGui::BeginChild("##found", ImVec2(0, std::max(S(140), ImGui::GetContentRegionAvail().y - footer)),
                      ImGuiChildFlags_Borders);
    if (found.empty())
        text_small(tr(scanning || !scanned ? "launcher.saves.import_scanning" : "launcher.saves.import_none"));
    for (size_t k = 0; k < found.size() && !done; ++k) {
        ImGui::PushID(int(k));
        const float bw = button_width(import_l), x = ImGui::GetCursorPosX();
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(x + ImGui::GetContentRegionAvail().x - bw - S(12));
        ImGui::TextUnformatted(found[k].label.c_str());
        text_small(found[k].path.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        ImGui::SameLine(x + ImGui::GetContentRegionAvail().x - bw);
        if (button(import_l, kMint, true, bw)) import_new_save(found[k].path), done = true;
        ImGui::Dummy(ImVec2(0, S(4)));
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::Dummy(ImVec2(0, S(4)));
    align_right({tr("common.cancel")});
    if (button(tr("common.cancel"), kWhite) || ImGui::IsKeyPressed(ImGuiKey_Escape) ||
        ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
        done = true;
    if (done) g_saves_import_open = false, ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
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
    if (err.empty()) toast(tr("launcher.saves.restored"));
    else g_banner = trf("launcher.saves.restore_failed", err);
    refresh_save_profiles();
}

// Backups: Back up now, then every island's (saves.h list_backups, the island in play first), each with Restore and a
// question before it. Over the Saves window.
void backups_popup() {
    static std::vector<std::string> backups;
    static std::string asked;  // the backup the question is for
    static bool has_save = false;
    if (!ImGui::IsPopupOpen("backups")) {
        ImGui::OpenPopup("backups");
        backups = nx::saves::list_backups(), asked.clear(), has_save = nx::saves::has_save();
    }
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize(ImVec2(std::min(ds.x * 0.9f, S(640)), std::min(ds.y * 0.9f, S(620))));
    if (!ImGui::BeginPopupModal("backups", nullptr,
                                ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove))
        return;
    bool done = false;
    ImGui::TextUnformatted(tr("saves.backups"));
    ImGui::Dummy(ImVec2(0, S(6)));
    if (button(tr("saves.backup"), kBlue, has_save)) {
        std::string err, name = nx::saves::backup_now(&err);
        toast(name.empty() ? err : trf("saves.backup.ok", name));
        backups = nx::saves::list_backups();  // the new one in the list
    }
    ImGui::Dummy(ImVec2(0, S(6)));
    const char* restore_l = tr("saves.restore");
    const float footer = S(16) + ImGui::GetFrameHeight() + (asked.empty() ? 0 : S(72));
    ImGui::BeginChild("##backups", ImVec2(0, std::max(S(140), ImGui::GetContentRegionAvail().y - footer)),
                      ImGuiChildFlags_Borders);
    if (backups.empty()) text_small(tr("launcher.saves.no_backups"));
    std::string island;  // "<island folder>/<backup>", grouped by island
    for (const std::string& b : backups) {
        const size_t slash = b.find('/');
        if (b.compare(0, slash, island) != 0) island = b.substr(0, slash), text_small(island.c_str());
        ImGui::PushID(b.c_str());
        const float bw = button_width(restore_l), x = ImGui::GetCursorPosX();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(b.c_str() + slash + 1);
        ImGui::SameLine(x + ImGui::GetContentRegionAvail().x - bw);
        if (button(restore_l, kMint, true, bw)) asked = b;
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (!asked.empty()) {
        ImGui::Dummy(ImVec2(0, S(6)));
        ImGui::PushStyleColor(ImGuiCol_Text, col4(kInkSoft));
        ImGui::TextWrapped("%s", tr("saves.restore.confirm"));
        ImGui::PopStyleColor();
        if (button(restore_l, kDanger)) restore_save_backup(asked), done = true;
        ImGui::SameLine();
        if (button(tr("common.no"), kWhite)) asked.clear();
    }
    ImGui::Dummy(ImVec2(0, S(4)));
    align_right({tr("common.cancel")});
    if (button(tr("common.cancel"), kWhite) || ImGui::IsKeyPressed(ImGuiKey_Escape) ||
        ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
        done = true;
    if (done) g_backups_open = false, ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void saves_popup() {
    static bool saves_shown = false;  // counted once each time it opens: there can be many files
    if (g_saves_open && !saves_shown) g_saves_replaced = nx::save_storage::replaced(g_build.data);
    saves_shown = g_saves_open;
    if (g_saves_open) ImGui::OpenPopup("saves");
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, out_cubic((ImGui::GetTime() - g_saves_since) / 0.18));
    // Hide ImGui's square nav outline for the whole popup; tiles draw a rounded focus outline below.
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize(ImVec2(std::min(ds.x * 0.9f, S(720)), std::min(ds.y * 0.85f, S(520))));
    if (ImGui::BeginPopupModal("saves", nullptr,
                               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        float r = S(18);
        dl->AddCircleFilled(ImVec2(p.x + r, p.y + r), r, kOk);
        draw_icon(dl, nx::ui::kIconHouse, ImVec2(p.x + r, p.y + r), r * 0.6f, kWhite);
        float fs = font_size(g_title) * 0.8f;
        dl->AddText(g_title, fs, ImVec2(p.x + 2 * r + S(12), p.y + r - fs * 0.6f), kInk, tr("launcher.profiles.title"));
        ImGui::Dummy(ImVec2(0, 2 * r + S(8)));
        ImGui::PushStyleColor(ImGuiCol_Text, col4(kInkSoft));
        ImGui::TextWrapped("%s", tr("launcher.profiles.hint"));
        ImGui::PopStyleColor();
        if (!g_banner.empty()) {  // the page that shows it is behind this window: why a switch was refused, ...
            ImGui::Dummy(ImVec2(0, S(4)));
            ImGui::PushStyleColor(ImGuiCol_Text, col4(kDanger));
            ImGui::TextWrapped("%s", g_banner.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::Dummy(ImVec2(0, S(10)));

        const char* new_l = tr("launcher.profiles.new");
        const char* import_l = tr("launcher.saves.import_new");
        const char* close_l = tr("launcher.addons.close");
        float footer = S(64) + 2 * ImGui::GetFrameHeight();
        if (!g_saves_delete_id.empty()) footer += S(72);
        if (!g_saves_partial_id.empty()) footer += S(96);
        if (g_saves_replaced.count) footer += S(48);
        float grid_h = std::max(S(140), ImGui::GetContentRegionAvail().y - footer);

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(12), S(12)));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, S(16));
        ImGui::BeginChild("##saves_grid", ImVec2(0, grid_h),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::PopStyleVar(2);

        const bool only_one = g_save_profiles.size() <= 1;
        if (g_save_profiles.empty()) {
            ImGui::TextDisabled("%s", tr("launcher.profiles.empty"));
        } else {
            // One row each, as the settings rows: the mark (a filled check on the save in use, an empty ring on the
            // others), the island's name with "(in use)" dimmed after it, when it last saved under it, and its
            // buttons at the right. A click or A on the row picks the save; hovered or focused, the focus bar.
            const char* open_l = tr("launcher.saves.open");
            const char* del_l = tr("launcher.saves.delete");
            const float fh = ImGui::GetFrameHeight(), lip = S(3.5f), gap = S(8), inset = S(12), mr = S(8.5f);
            const float open_w = button_width(open_l), del_w = button_width(del_l), btns = open_w + gap + del_w;
            const float name_fs = font_size(g_body), meta_fs = name_fs * 0.8f;
            const std::string in_use = std::string("(") + tr("launcher.profiles.active") + ")";
            ImDrawList* dl = ImGui::GetWindowDrawList();
            for (size_t i = 0; i < g_save_profiles.size(); ++i) {
                const nx::save_profiles::ProfileInfo& prof = g_save_profiles[i];
                ImGui::PushID(prof.id.c_str());
                const bool active = prof.id == g_save_profile_active;
                const std::string label =
                    prof.has_save && !prof.island_name.empty() ? prof.island_name : tr("launcher.profiles.empty");
                const std::string meta = prof.has_save && !prof.last_modified.empty()
                                             ? trf("launcher.profiles.last_saved", prof.last_modified) : "";
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const float avail = ImGui::GetContentRegionAvail().x;
                const float text_x = p.x + inset + 2 * mr + S(8), text_w = p.x + avail - inset - btns - S(12) - text_x;
                const ImVec2 ns = measure(g_body, name_fs, label.c_str(), -1);
                const ImVec2 ms = meta.empty() ? ImVec2(0, 0) : measure(g_body, meta_fs, meta.c_str(), text_w);
                const float h = std::max(fh + lip, ns.y + ms.y) + S(16);
                ImDrawListSplitter split;  // the bar under the row
                split.Split(dl, 2);
                split.SetCurrentChannel(dl, 1);
                ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
                if (ImGui::InvisibleButton("##pick", ImVec2(avail - btns - inset, h), ImGuiButtonFlags_EnableNav))
                    select_save_profile(prof.id);
                ImGui::PopStyleColor();
                nav_item();
                const float pick_t = hover_anim();
                bool focus = nav_focused();
                const float y = std::round(p.y + (h - ns.y - ms.y) * 0.5f);
                const ImVec2 mc(p.x + inset + mr, y + name_fs * 0.55f);
                if (active) {
                    dl->AddCircleFilled(mc, mr, kOk);
                    draw_icon(dl, nx::ui::kIconCheck, mc, mr * 0.75f, kWhite);
                } else {
                    dl->AddCircle(mc, mr - S(1), mix(kInkSoft, kLagoonDeep, pick_t), 0, S(1.8f));
                }
                dl->AddText(g_body, name_fs, ImVec2(text_x, y), kInk, label.c_str());
                if (active) dl->AddText(g_body, name_fs, ImVec2(text_x + ns.x + S(8), y), kInkSoft, in_use.c_str());
                if (!meta.empty())
                    dl->AddText(g_body, meta_fs, ImVec2(text_x, y + ns.y), kInkSoft, meta.c_str(), nullptr, text_w);
                ImGui::SetCursorScreenPos(ImVec2(p.x + avail - inset - btns, std::round(p.y + (h - fh - lip) * 0.5f)));
                if (button(open_l, kBlue, true, open_w)) open_folder(profile_save_folder(prof.id));
                focus |= nav_focused();
                ImGui::SameLine(0, gap);
                if (button(del_l, kDanger, !only_one, del_w)) g_saves_delete_id = prof.id;
                focus |= nav_focused();
                // the bar reaches into half the list's 12 px side padding, where ImGui clips a child's content
                const ImVec2 a(p.x - S(6), p.y), z(p.x + avail + S(6), p.y + h);
                const bool hovered = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(a, z);
                // each row fades in after the one above as the window opens
                const float e = out_cubic((ImGui::GetTime() - g_saves_since - 0.03 * double(i)) / 0.2);
                if (e < 1.f) dl->AddRectFilled(a, z, rgb(248, 239, 214, int(180 * (1 - e))), S(14));
                split.SetCurrentChannel(dl, 0);
                if (nx::ui::hz_nav_driving() ? focus : hovered) nx::ui::hz_focus_bar(dl, a, z, g_scale);
                split.Merge(dl);
                ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h));
                ImGui::Dummy(ImVec2(avail, 0));
                ImGui::PopID();
            }
        }
        ImGui::EndChild();

        if (g_saves_replaced.count) {
            ImGui::PushStyleColor(ImGuiCol_Text, col4(kInkSoft));
            ImGui::TextWrapped("%s", trn("launcher.saves.replaced", {std::to_string(g_saves_replaced.count),
                                                                     human_size(g_saves_replaced.bytes)}).c_str());
            ImGui::PopStyleColor();
        }
        if (!g_saves_partial_id.empty()) {
            ImGui::Dummy(ImVec2(0, S(6)));
            ImGui::PushStyleColor(ImGuiCol_Text, col4(kInkSoft));
            ImGui::TextWrapped("%s", trf("launcher.saves.partial_confirm", g_saves_partial_id).c_str());
            ImGui::PopStyleColor();
            ImGui::PushID("partial");
            if (button(tr("launcher.saves.start_new"), kDanger)) {
                const std::string id = g_saves_partial_id;
                select_save_profile(id, true);
            }
            ImGui::SameLine();
            if (button(tr("common.no"), kWhite)) g_saves_partial_id.clear();
            ImGui::PopID();
        }
        static std::string asked;  // the profile the delete question was last put for: No is focused once, as it opens
        if (!g_saves_delete_id.empty()) {
            // delete_profile removes the folder from the disk (save_profiles.cpp): said, with the island's name
            std::string name = tr("launcher.profiles.empty");
            for (const auto& p : g_save_profiles)
                if (p.id == g_saves_delete_id && p.has_save && !p.island_name.empty()) name = p.island_name;
            const bool opened = asked != g_saves_delete_id;
            asked = g_saves_delete_id;
            ImGui::Dummy(ImVec2(0, S(6)));
            ImGui::PushStyleColor(ImGuiCol_Text, col4(kInkSoft));
            ImGui::TextWrapped("%s", trf("launcher.saves.delete_confirm", name).c_str());
            ImGui::PopStyleColor();
            if (button(tr("launcher.saves.delete"), kDanger)) {
                std::string err;
                std::string id = g_saves_delete_id;
                g_saves_delete_id.clear();
                if (nx::save_profiles::delete_profile(g_build.data, id, &err)) {
                    if (!g_profiles_notice) g_banner.clear();  // an older error; a notice about the islands stays
                    if (g_saves_partial_id == id) g_saves_partial_id.clear();
                    refresh_save_profiles();
                    settings().set("launcher.save_profile", g_save_profile_active);
                    settings().save();
                    toast(tr("launcher.saves.deleted"));
                } else {
                    refresh_save_profiles();
                    g_banner = trf("launcher.saves.delete_failed", err);
                }
            }
            ImGui::SameLine();
            if (opened && nx::ui::hz_nav_driving()) ImGui::SetKeyboardFocusHere();  // a stray A keeps the island
            if (button(tr("common.no"), kWhite)) g_saves_delete_id.clear();
        } else {
            asked.clear();
        }

        ImGui::Dummy(ImVec2(0, S(8)));
        float pair_w = std::max(button_width(new_l), button_width(import_l));
        if (button(new_l, kBlue, true, pair_w)) {
            std::string err;
            std::string id = nx::save_profiles::create_empty_profile(g_build.data, &err);
            if (id.empty()) {
                refresh_save_profiles();
                g_banner = trf("launcher.profiles.switch_failed", err);
            } else
                select_save_profile(id);
        }
        ImGui::SameLine();
        if (button(import_l, kBlue, true, pair_w)) g_saves_import_open = true;
        // The island in play's save, as F1's Saves page: its backups (Back up now there too), a copy of it elsewhere
        bool has_save = false;  // the island in play's (list_profiles reads it from device_save)
        for (const auto& prof : g_save_profiles) has_save |= prof.id == g_save_profile_active && prof.has_save;
        ImGui::Dummy(ImVec2(0, S(4)));
        if (button(tr("saves.backups"), kMint)) g_backups_open = true;
        ImGui::SameLine();
        if (button(tr("saves.export"), kMint, has_save)) pick(kPickSaveExport);
        // Escape or B there closes that window, not the Saves window
        const bool import_escape = g_saves_import_open || g_backups_open;
        if (g_saves_import_open) save_import_popup();
        if (g_backups_open) backups_popup();
        align_right({close_l});
        const bool back = ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
        if (button(close_l, kWhite) || (!import_escape && back))
            g_saves_open = g_backups_open = false, g_saves_delete_id.clear(), g_saves_partial_id.clear(),
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

const char* managed_mod_text(const std::string& id) {
    if (id == "ptbr") return tr("launcher.mods.managed.language");
    if (id == "speedfix60") return tr("launcher.mods.managed.fps");
    return tr("launcher.mods.managed");
}

const std::string& mod_name(const nx::mod_manager::ModInfo& m) { return m.name.empty() ? m.id : m.name; }

const std::string& mod_name(const std::string& id) {
    const auto found = std::find_if(g_mods.begin(), g_mods.end(), [&](const auto& m) { return m.id == id; });
    return found == g_mods.end() ? id : mod_name(*found);
}

// A round button with an icon (the game's button face); what it does is its tooltip. `color`: kDanger for one that
// destroys.
bool icon_button(const char* id, int icon, ImU32 color, const char* tip, bool enabled = true) {
    const bool pressed = button(id, color, enabled, ImGui::GetFrameHeight(), icon);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) || nav_focused()) ImGui::SetTooltip("%s", tip);
    return pressed;
}

// Its place in the order, on or off, its name (opens its details) and what it is made of, and what can be done with it.
// Whether there was room for the chips
bool mod_row(const nx::mod_manager::ModInfo& mod, int order, int enabled_count, bool open, const std::function<void()>& changed) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float fh = ImGui::GetFrameHeight(), gap = S(6), br = S(14);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float right = at.x + ImGui::GetContentRegionAvail().x;

    // its place in the load order, the first winning (refresh_mods: the enabled first)
    if (mod.enabled) {
        const ImVec2 bc(at.x + br, at.y + fh * 0.5f);
        dl->AddCircleFilled(bc, br, kOk);
        const std::string number = std::to_string(order);
        const float ns = font_size(g_body) * 0.85f, nw = measure(g_body, ns, number.c_str(), -1).x;
        dl->AddText(g_body, ns, ImVec2(bc.x - nw * 0.5f, bc.y - text_middle(g_body, ns)), kWhite, number.c_str());
    }

    ImGui::SetCursorScreenPos(ImVec2(at.x + 2 * br + S(10), at.y));
    bool enabled = mod.enabled;
    // Bundled mods (ptbr / speedfix60) are driven by language / 60 FPS settings — not toggled here.
    ImGui::BeginDisabled(mod.managed);
    const ImVec2 sw = ImGui::GetCursorScreenPos();
    const bool toggled = nav_card("##on", ImVec2(S(60), fh));  // the switch's width (hz_switch)
    if (toggled) enabled = !enabled;
    if (!mod.managed) hover_anim();  // the pointing hand
    nx::ui::hz_switch(dl, sw, ImVec2(sw.x + S(60), sw.y + fh), mod.enabled, g_scale);
    if (toggled && enabled && mod.has_luau) g_mods_consent_id = mod.id;
    else if (toggled) {
        std::string err;
        if (nx::mod_manager::set_enabled(g_build.data, mod.id, enabled, &err)) {
            // The list is sorted again after it is drawn, and on gamepad once the button is released, so that the press
            // cannot hit another mod.
            for (auto& m : g_mods)
                if (m.id == mod.id) m.enabled = enabled;
            changed();
            ImGuiContext& ctx = *ImGui::GetCurrentContext();
            if (g_mods_refresh_wait_pad) ctx.NavActivateId = ctx.NavActivateDownId = ctx.NavActivatePressedId = 0;
        } else
            g_banner = trf("launcher.mods.toggle_failed", err);
    }
    ImGui::EndDisabled();

    // What is between the checkbox and the buttons
    const float x = ImGui::GetItemRectMax().x + S(10), actions = right - (mod.managed ? 0.f : 4 * fh + 3 * gap);
    ImGui::SetCursorScreenPos(ImVec2(x, at.y));
    if (ImGui::InvisibleButton("##open", ImVec2(std::max(1.f, actions - x - S(10)), fh))) {
        if (open) g_mods_expanded.erase(mod.id);
        else g_mods_expanded.insert(mod.id);
    }
    nav_item();
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const ImU32 ink = kInk;
    const float cx = x + S(7), cy = at.y + fh * 0.5f, c = S(5);
    if (open) dl->AddTriangleFilled(ImVec2(cx - c, cy - c * 0.6f), ImVec2(cx + c, cy - c * 0.6f), ImVec2(cx, cy + c * 0.8f), ink);
    else dl->AddTriangleFilled(ImVec2(cx - c * 0.6f, cy - c), ImVec2(cx + c * 0.8f, cy), ImVec2(cx - c * 0.6f, cy + c), ink);

    const ImVec2 chips = mod_chips(mod, FLT_MAX, false);
    const float name_x = x + S(20), warning = mod.failed.empty() ? 0.f : fh, room = actions - S(10) - name_x - warning;
    const bool with_chips = room - chips.x - S(10) >= S(140);
    const std::string name = fit_wrapped_lines(mod_name(mod).c_str(), std::max(1.f, room - (with_chips ? chips.x + S(10) : 0.f)), 1);
    const float name_w = ImGui::CalcTextSize(name.c_str()).x;
    dl->AddText(ImVec2(name_x, cy - text_middle(ImGui::GetFont(), ImGui::GetFontSize())), ink, name.c_str());
    float after = name_x + name_w + S(10);
    if (with_chips) {
        ImGui::SetCursorScreenPos(ImVec2(after, cy - chips.y * 0.5f));
        mod_chips(mod, FLT_MAX, true);
        after += chips.x + S(6);
    }
    if (!mod.failed.empty()) draw_icon(dl, nx::ui::kIconWarning, ImVec2(after + fh * 0.4f, cy), fh * 0.32f, kDanger), after += warning;
    // Who made it and which version, where there is room
    std::string made = mod.author;
    if (!mod.version.empty()) made += (made.empty() ? "" : " · ") + mod.version;
    const float small = font_size(g_body) * 0.84f, made_w = measure(g_body, small, made.c_str(), -1).x;
    if (after + made_w <= actions - S(10)) dl->AddText(g_body, small, ImVec2(after, cy - text_middle(g_body, small)), kInkSoft, made.c_str());

    if (!mod.managed) {
        const auto place = [&](int k) { ImGui::SetCursorScreenPos(ImVec2(actions + float(k) * (fh + gap), at.y)); };
        place(0);
        if (!mod.settings.empty() && icon_button("##settings", nx::ui::kIconGear, kBlue, tr("launcher.home.settings")))
            load_game_ini(), g_mods_settings_id = mod.id;
        place(1);
        if (icon_button("##up", nx::ui::kIconUp, kBlue, tr("launcher.mods.up"), mod.enabled && order > 1) &&
            nx::mod_manager::move_enabled(g_build.data, mod.id, -1))
            changed();
        place(2);
        if (icon_button("##down", nx::ui::kIconDown, kBlue, tr("launcher.mods.down"), mod.enabled && order < enabled_count) &&
            nx::mod_manager::move_enabled(g_build.data, mod.id, 1))
            changed();
        place(3);
        if (icon_button("##delete", nx::ui::kIconTrash, kDanger, tr("launcher.mods.delete"))) g_mods_delete_id = mod.id;
    }
    ImGui::SetCursorScreenPos(ImVec2(at.x, at.y));
    ImGui::Dummy(ImVec2(0, fh));
    return with_chips;
}

void mod_details(const nx::mod_manager::ModInfo& mod, bool with_chips) {
    if (!with_chips) mod_chips(mod, ImGui::GetContentRegionAvail().x, true);
    const auto wrapped = [](const char* text, ImU32 color) {
        ImGui::PushStyleColor(ImGuiCol_Text, col4(color));
        ImGui::TextWrapped("%s", text);
        ImGui::PopStyleColor();
    };
    if (!mod.about.empty()) wrapped(mod.about.c_str(), kInk);
    std::string facts;
    const auto add = [&](const std::string& fact) {
        if (!fact.empty()) facts += (facts.empty() ? "" : " · ") + fact;
    };
    add(mod.author), add(mod.version), add(mod.category);
    for (const std::string& tag : mod.tags) add(tag);
    if (!facts.empty()) wrapped(facts.c_str(), kInk);
    if (!mod.failed.empty()) wrapped(trf("launcher.mods.failed", mod.failed).c_str(), kDanger);
    if (mod.managed) wrapped(managed_mod_text(mod.id), kInkSoft);
    if (mod.has_luau) wrapped(tr("launcher.mods.script_warn"), kInkSoft);
    if (mod.has_exefs) wrapped(tr("launcher.mods.exefs_warn"), kInkSoft);
    if (!mod.managed && mod.name.empty()) {  // bundled mods keep their name, as those that say it
        if (button(tr("launcher.mods.rename"), kMint)) {
            g_mods_rename_id = mod.id, g_mods_rename_open = g_mods_rename_focus = true;
            std::snprintf(g_mods_rename_buf, sizeof g_mods_rename_buf, "%s", mod.id.c_str());
        }
        ImGui::SameLine();
    }
    if (button(tr("launcher.mods.open"), kMint)) open_folder(nx::mod_manager::mod_folder(g_build.data, mod.id));
    if (!mod.url.empty()) {
        ImGui::SameLine();
        if (button(tr("launcher.mods.page"), kMint)) SDL_OpenURL(mod.url.c_str());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", mod.url.c_str());
    }
}

// A script's settings, as the game's own screen shows them (runtime/src/ui/settings.cpp page_mods)
void mod_settings_popup() {
    const auto found = std::find_if(g_mods.begin(), g_mods.end(), [](const auto& m) { return m.id == g_mods_settings_id; });
    if (found == g_mods.end()) return g_mods_settings_id.clear();
    if (!ImGui::IsPopupOpen("mod_settings")) ImGui::OpenPopup("mod_settings");
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize(ImVec2(std::min(ds.x * 0.9f, S(760)), std::min(ds.y * 0.85f, S(620))));
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("mod_settings", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) return;

    const auto save = [] {
        if (!g_game_ini.save()) toast(tr("launcher.settings.save_failed"));
    };
    const bool busy = ImGui::IsAnyItemActive() || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    ImGui::TextUnformatted(mod_name(*found).c_str());
    ImGui::Dummy(ImVec2(0, S(4)));
    ImGui::BeginChild("##settings", ImVec2(0, ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeight() - 2 * ImGui::GetStyle().ItemSpacing.y - S(5.5f)),  // + the buttons' lip (button())
                      ImGuiChildFlags_NavFlattened | ImGuiChildFlags_AlwaysUseWindowPadding);
    // As the settings screen's Mods page: a row each, headings between them.
    for (const nx::mod_manager::ModSetting& s : found->settings) {
        if (s.kind == "heading") {
            section_line(s.name.c_str());
            continue;
        }
        ImGui::PushID(s.key.c_str());
        const char* info = s.info.empty() ? nullptr : s.info.c_str();
        const std::string now = g_game_ini.get(s.key, s.initial);
        if (s.kind == "toggle") {
            bool on = std::strtod(now.c_str(), nullptr) != 0;
            if (on_off_row(s.name.c_str(), info, &on)) g_game_ini.set(s.key, on ? "1" : "0"), save();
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
                if (nx::ui::hz_slider("##v", step, 0, last, [&](int k) { return text_of(s.min + k * s.step); }, w, true,
                                      g_scale))
                    g_game_ini.set(s.key, text_of(std::min(s.min + step * s.step, s.max)));
                nav_item();
                if (ImGui::IsItemDeactivatedAfterEdit()) save();
                return ImGui::IsItemFocused();
            });
        } else {
            Choices choices;
            for (const std::string& option : s.options) choices.emplace_back(option, option);
            choice_row(s.name.c_str(), info, now, choices, [&](const std::string& v) { g_game_ini.set(s.key, v), save(); });
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::Dummy(ImVec2(0, S(2)));
    if (button(tr("common.reset"), kWhite)) {
        for (const nx::mod_manager::ModSetting& s : found->settings)
            if (s.kind != "heading") g_game_ini.set(s.key, s.initial);
        save();
    }
    const char* close_l = tr("launcher.addons.close");
    align_right({close_l});
    if (button(close_l, kWhite) ||
        (!busy && (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))))
        g_mods_settings_id.clear(), ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void mods_popup() {
    if (g_mods_open) ImGui::OpenPopup("mods");
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, out_cubic((ImGui::GetTime() - g_mods_since) / 0.18));
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize(ImVec2(std::min(ds.x * 0.94f, S(1180)), std::min(ds.y * 0.9f, S(700))));
    // Keep the fixed modal centered when the display size changes (for example, entering fullscreen).
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("mods", nullptr,
                               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        float r = S(18);
        dl->AddCircleFilled(ImVec2(p.x + r, p.y + r), r, kOk);
        draw_icon(dl, nx::ui::kIconPuzzle, ImVec2(p.x + r, p.y + r), r * 0.6f, kWhite);
        float fs = font_size(g_title) * 0.8f;
        dl->AddText(g_title, fs, ImVec2(p.x + 2 * r + S(12), p.y + r - fs * 0.6f), kInk, tr("launcher.mods.title"));
        ImGui::Dummy(ImVec2(0, 2 * r + S(8)));
        ImGui::PushStyleColor(ImGuiCol_Text, col4(kInkSoft));
        ImGui::TextWrapped("%s", tr("launcher.mods.hint"));
        ImGui::PopStyleColor();
        ImGui::Dummy(ImVec2(0, S(10)));

        const char* folder_l = tr("launcher.mods.import_folder");
        const char* zip_l = tr("launcher.mods.import_zip");
        const char* open_l = tr("launcher.mods.open");
        const char* close_l = tr("launcher.addons.close");
        float footer = S(56) + ImGui::GetFrameHeight();
        float grid_h = std::max(S(140), ImGui::GetContentRegionAvail().y - footer);

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(12), S(12)));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, S(16));
        ImGui::BeginChild("##mods_grid", ImVec2(0, grid_h),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::PopStyleVar(2);

        if (g_mods.empty()) {
            ImGui::TextDisabled("%s", tr("launcher.mods.empty"));
        } else {
            std::vector<int> order(g_mods.size(), 0);
            int next = 1;
            for (size_t i = 0; i < g_mods.size(); ++i)
                if (g_mods[i].enabled) order[i] = next++;
            const int enabled_count = next - 1;

            // Snapshot: toggles cannot reshuffle g_mods while this frame still walks the list.
            const std::vector<nx::mod_manager::ModInfo> mods = g_mods;
            const auto list_changed = [] {
                load_game_ini();
                g_mods_refresh = true;
                g_mods_refresh_wait_pad = ImGui::GetCurrentContext()->NavInputSource == ImGuiInputSource_Gamepad;
            };
            for (size_t i = 0; i < mods.size(); ++i) {
                const nx::mod_manager::ModInfo& mod = mods[i];
                const bool open = g_mods_expanded.count(mod.id) != 0;
                ImGui::PushID(mod.id.c_str());
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(10), S(10)));
                ImGui::BeginChild("##row", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_AutoResizeY,
                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
                ImGui::PopStyleVar();
                ImGui::PopStyleColor();
                {  // lit as a row (setting_line): the focused one while a controller drives, else the hovered one
                    ImGuiWindow* row = ImGui::GetCurrentWindow();
                    const bool focus = ImGui::GetCurrentContext()->NavWindow == row;
                    const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);  // not under a popup
                    if (nx::ui::hz_nav_driving() ? focus : hovered) {
                        const ImVec2 end(row->Pos.x + row->Size.x, row->Pos.y + row->Size.y);
                        ImGui::PushClipRect(row->Pos, end, false);  // past the padding's half, as the bar is wide
                        nx::ui::hz_focus_bar(ImGui::GetWindowDrawList(), row->Pos, end, g_scale);
                        ImGui::PopClipRect();
                    }
                }
                const bool with_chips = mod_row(mod, order[i], enabled_count, open, list_changed);
                if (open) mod_details(mod, with_chips);
                ImGui::EndChild();
                // Soft settle animation like the add-ons cards.
                float e = out_cubic((ImGui::GetTime() - g_mods_since - 0.03 * double(i)) / 0.2);
                if (e < 1.f)
                    ImGui::GetWindowDrawList()->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                                              rgb(248, 239, 214, int(180 * (1 - e))), S(14));
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        if (g_mods_refresh) {
            const bool pad_held = g_mods_refresh_wait_pad && ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown);
            if (!pad_held) {
                g_mods_refresh = false;
                g_mods_refresh_wait_pad = false;
                refresh_mods();  // enabled stay on top; disabled move to the bottom
            }
        }

        // Delete and rename: popups over the Mods window. Escape or B there closes the popup, not the Mods window.
        if (!g_mods_delete_id.empty() && !ImGui::IsPopupOpen("delete_mod")) ImGui::OpenPopup("delete_mod");
        if (!g_mods_consent_id.empty() && !ImGui::IsPopupOpen("consent_mod")) ImGui::OpenPopup("consent_mod");
        if (g_mods_rename_open) ImGui::OpenPopup("rename_mod"), g_mods_rename_open = false;
        const bool rename_escape = ImGui::IsPopupOpen("rename_mod") || ImGui::IsPopupOpen("delete_mod") || !g_mods_consent_id.empty() || !g_mods_settings_id.empty();
        if (!g_mods_settings_id.empty()) mod_settings_popup();

        ImGui::SetNextWindowSize(ImVec2(std::min(ImGui::GetIO().DisplaySize.x * 0.9f, S(480)), 0));
        if (ImGui::BeginPopupModal("delete_mod", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
            const bool managed = [&] {
                for (const nx::mod_manager::ModInfo& m : g_mods)
                    if (m.id == g_mods_delete_id) return m.managed;
                return false;
            }();
            ImGui::TextUnformatted(mod_name(g_mods_delete_id).c_str());
            ImGui::Dummy(ImVec2(0, S(2)));
            ImGui::PushStyleColor(ImGuiCol_Text, col4(kInkSoft));
            ImGui::TextWrapped("%s", tr(managed ? "launcher.mods.delete_confirm_managed" : "launcher.mods.delete_confirm"));
            ImGui::PopStyleColor();
            ImGui::Dummy(ImVec2(0, S(6)));
            bool done = false;
            if (button(tr("launcher.mods.delete"), kDanger)) {
                std::string err;
                if (nx::mod_manager::delete_mod(g_build.data, g_mods_delete_id, &err)) {
                    load_game_ini();
                    refresh_mods();
                    toast(tr("launcher.mods.deleted"));
                } else
                    g_banner = trf("launcher.mods.delete_failed", err);
                done = true;
            }
            ImGui::SameLine();
            bool cancel = button(tr("common.cancel"), kWhite);
            ImGui::SetItemDefaultFocus();  // a stray A on a controller keeps the mod
            if (cancel || ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
                done = true;
            if (done) g_mods_delete_id.clear(), ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }

        ImGui::SetNextWindowSize(ImVec2(std::min(ImGui::GetIO().DisplaySize.x * 0.9f, S(480)), 0));
        if (ImGui::BeginPopupModal("consent_mod", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
            ImGui::TextUnformatted(mod_name(g_mods_consent_id).c_str());
            ImGui::Dummy(ImVec2(0, S(2)));
            ImGui::PushStyleColor(ImGuiCol_Text, col4(kInkSoft));
            ImGui::TextWrapped("%s", tr("launcher.mods.script_warn"));
            ImGui::PopStyleColor();
            ImGui::Dummy(ImVec2(0, S(6)));
            bool done = false;
            if (button(tr("launcher.mods.turn_on"), kDanger)) {
                std::string err;
                if (nx::mod_manager::set_enabled(g_build.data, g_mods_consent_id, true, &err)) load_game_ini(), refresh_mods();
                else g_banner = trf("launcher.mods.toggle_failed", err);
                done = true;
            }
            ImGui::SameLine();
            const bool cancel = button(tr("common.cancel"), kWhite);
            ImGui::SetItemDefaultFocus();  // a stray A on a controller leaves it off
            if (cancel || ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) done = true;
            if (done) g_mods_consent_id.clear(), ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }

        ImGui::SetNextWindowSize(ImVec2(std::min(ImGui::GetIO().DisplaySize.x * 0.9f, S(480)), 0));
        if (ImGui::BeginPopupModal("rename_mod", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
            ImGui::TextWrapped("%s", trf("launcher.mods.rename_prompt", g_mods_rename_id).c_str());
            ImGui::Dummy(ImVec2(0, S(4)));
            if (g_mods_rename_focus) ImGui::SetKeyboardFocusHere(), g_mods_rename_focus = false;
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
            bool enter = ImGui::InputText("##mod_name", g_mods_rename_buf, sizeof g_mods_rename_buf,
                                          ImGuiInputTextFlags_EnterReturnsTrue);
            nav_item();
            if (ImGui::IsItemEdited()) g_mods_rename_error.clear();
            if (!g_mods_rename_error.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, col4(kDanger));
                ImGui::TextWrapped("%s", g_mods_rename_error.c_str());
                ImGui::PopStyleColor();
            }
            ImGui::Dummy(ImVec2(0, S(6)));
            bool done = false;
            if (button(tr("launcher.mods.rename"), kBlue) || enter) {
                std::string err, to;
                if (nx::mod_manager::rename_mod(g_build.data, g_mods_rename_id, g_mods_rename_buf, &to, &err)) {
                    if (to != g_mods_rename_id) toast(trf("launcher.mods.renamed", to));
                    load_game_ini();
                    refresh_mods();
                    done = true;
                } else
                    g_mods_rename_error = trf("launcher.mods.rename_failed", err);
            }
            ImGui::SameLine();
            if (button(tr("common.cancel"), kWhite) || ImGui::IsKeyPressed(ImGuiKey_Escape) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
                done = true;
            if (done) g_mods_rename_id.clear(), g_mods_rename_error.clear(), ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }

        ImGui::Dummy(ImVec2(0, S(8)));
        float pair_w = std::max({button_width(folder_l), button_width(zip_l), button_width(open_l)});
        if (button(folder_l, kBlue, true, pair_w)) pick(kPickModImportFolder);
        ImGui::SameLine();
        if (button(zip_l, kBlue, true, pair_w)) pick(kPickModImportZip);
        ImGui::SameLine();
        if (button(open_l, kWhite, true, pair_w)) open_folder(g_build.data + "/mods");
        align_right({close_l});
        if (button(close_l, kWhite) ||
            (!rename_escape && (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))))
            g_mods_open = false, g_mods_delete_id.clear(), g_mods_consent_id.clear(), g_mods_rename_id.clear(), ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

// A centred paper pill above the page: warning mark, msg and a button; true when it is pressed.
bool notice_pill(const std::string& msg, const char* label, bool enabled = true) {
    const float r = S(11), pad = S(12), vpad = S(6), gap = ImGui::GetStyle().ItemSpacing.x;
    const float h = ImGui::GetFrameHeight() + 2 * vpad;
    const float w = pad + 2 * r + gap + ImGui::CalcTextSize(msg.c_str()).x + gap + button_width(label) + pad;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const ImVec2 p(at.x + std::max(0.0f, (ImGui::GetContentRegionAvail().x - w) * 0.5f), at.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), kSand, h * 0.5f);
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), kSandDeep, h * 0.5f, 0, S(1.5f));
    status_mark(dl, ImVec2(p.x + pad + r, p.y + h * 0.5f), r, Status::Warning);
    ImGui::SetCursorScreenPos(ImVec2(p.x + pad + 2 * r + gap, p.y + vpad));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(msg.c_str());
    ImGui::SameLine();
    const bool pressed = button(label, kOk, enabled);
    ImGui::SetCursorScreenPos(ImVec2(at.x, p.y + h));
    ImGui::Dummy(ImVec2(0, S(6)));
    return pressed;
}

// What page_home's Rebuild row does, for the rebuild notice: in a release the game folder prepared again with this
// launcher's version, in a checkout the setup run again. `start` false: only whether it can.
bool rebuild_from_home(bool start) {
    const std::string folder = settings().get("launcher.build");
    if (!player_beside().empty()) {
        if (!prepare_built() || !is_prepared_folder(folder)) return false;
        if (start) g_prep_back = Page::Home, prep_open({folder}, folder, false), prep_start();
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
    if (!g_rebuild_notice || g_rebuild_popup || !rebuild_from_home(false)) return;
    if (notice_pill(tr("launcher.rebuild.notice"), tr("launcher.home.rebuild"), !update_pending()))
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

// The main menu. In landscape: the island panel at the left (the emblem, the welcome, what the build holds and Play) and
// the list of the other actions at the right; stacked when narrow.
void page_home() {
    const bool valid = *g_build_problem == 0;
    // Rebuild (or Prepare again), the islands, mods and add-ons, Desktop, Change build folder, Set up again; Settings,
    // Online and Credits are the header's tabs.
    const bool can_rebuild = valid && setup_supported() &&
                             g_build.exe.rfind(g_build.data, 0) == 0 && g_build.exe.find("build") != std::string::npos;
    struct A {
        const char* id;
        int icon;
        ImU32 color;
        const char* title;
        const char* desc;
        bool enabled;
        int action;
        std::string note;  // what it holds now
    };
    std::vector<A> acts;
    const bool player = !player_beside().empty();  // a release: the folder is played as it is, nothing to rebuild
    if (setup_supported() && !player)
        acts.push_back({"##rebuild", nx::ui::kIconHammer, kYellow, tr("launcher.home.rebuild"),
                        tr(can_rebuild ? "launcher.home.rebuild.desc" : "launcher.home.rebuild.unavailable"),
                        can_rebuild && !update_pending(), 1});
    // The game folder's code built for another Project Horizons, or not for this computer: prepared again here, keeping the
    // rest (prepare/README.md: run again on the same folder).
    const std::string folder = settings().get("launcher.build");
    const bool again = player && prepare_built() && is_prepared_folder(folder) &&
                       ((valid && g_build_stale) || std::strcmp(g_build_problem, "launcher.reason.no_game_lib") == 0 ||
                        std::strcmp(g_build_problem, "launcher.reason.cpu_game_lib") == 0);
    if (!valid) {
        const std::string why = trf("launcher.home.missing", tr(g_build_problem));
        // Nothing to play: the first run's choices (prepare it, or choose another folder), unless preparing the same
        // folder again mends it
        if (!again) return page_welcome(tr("launcher.home.title_missing"), why.c_str());
        heading(tr("launcher.home.title_missing"), why.c_str());
    } else if (!g_banner.empty()) {
        heading("", "");
    }
    if (valid) {
        std::string island = tr("launcher.profiles.empty");
        for (const nx::save_profiles::ProfileInfo& p : g_save_profiles)
            if (p.id == g_save_profile_active && p.has_save && !p.island_name.empty()) island = p.island_name;
        size_t mods_on = 0;
        for (const nx::mod_manager::ModInfo& mod : g_mods) mods_on += mod.enabled;
        const size_t addons = contents().addons.size();
        acts.push_back({"##saves", nx::ui::kIconHouse, kOk, tr("launcher.home.saves"), tr("launcher.home.saves.desc"),
                        !update_pending(), 6, island});
        acts.push_back({"##mods", nx::ui::kIconPuzzle, kOk, tr("launcher.mods.title"), tr("launcher.home.mods.desc"), true, 7,
                        g_mods.empty() ? tr("launcher.mods.none")
                                       : std::to_string(mods_on) + " / " + std::to_string(g_mods.size())});
        acts.push_back({"##addons", nx::ui::kIconBox, kOk, tr("launcher.addons.title"), nullptr, true,
                        8, addons ? std::to_string(addons) : tr("launcher.addons.none")});
    }
#if defined(__APPLE__)
    acts.push_back({"##desktop", nx::ui::kIconMonitorDown, kOk, tr("launcher.home.install_app"),
                    tr("launcher.home.install_app.desc"), true, 3});
#else
    acts.push_back({"##desktop", nx::ui::kIconMonitorDown, kOk, tr("launcher.home.desktop"), tr("launcher.home.desktop.desc"),
                    true, 3});
#endif
    acts.push_back({"##change", nx::ui::kIconFolder, kBlue, tr(player ? "launcher.home.change_game" : "launcher.home.change"),
                    nullptr, true, 2});
    if (again)
        acts.push_back({"##again", nx::ui::kIconRefresh, kOk, tr("launcher.home.prepare_again"),
                        tr(valid ? "launcher.home.prepare_again.stale" : "launcher.home.prepare_again.desc"),
                        !update_pending(), 5});
    // The folder prepared again by this launcher's version, without the preparation's pages: what it brings (new game
    // code, shader lists) is made, the rest kept. The stale folder's own row above says the same.
    if (player && !again && prepare_built() && is_prepared_folder(folder))
        acts.push_back({"##rebuild", nx::ui::kIconRefresh, kBlue, tr("launcher.home.rebuild"),
                        tr("launcher.home.rebuild.desc"), !update_pending(), 9});
    if (!player)  // a release has no setup to start over
        acts.push_back({"##again_setup", nx::ui::kIconLeaf, kBlue, tr("launcher.home.start_over"),
                        nullptr, true, 4});

    const float avail = ImGui::GetContentRegionAvail().x, gap = S(26);
    const bool two = valid && !g_portrait && avail >= S(820);
    // Heights from the last frame: the panel is as tall as the list beside it, its content centred in it.
    static float list_h = 0, hero_h = 0;
    if (valid) {
        const float hero_w = two ? std::floor(avail * 0.47f) : avail;
        const float pad = S(g_portrait ? 18 : 26);
        float h = std::max(hero_h > 0 ? hero_h + 2 * pad : S(420), two ? list_h : 0.0f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, col4(kSand));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, S(28));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
        ImGui::BeginChild("##island", ImVec2(hero_w, std::floor(h)),
                          ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();
        const float room = ImGui::GetContentRegionAvail().y;
        if (hero_h > 0 && hero_h < room) ImGui::SetCursorPosY(std::floor(ImGui::GetCursorPosY() + (room - hero_h) * 0.5f));
        const float y0 = ImGui::GetCursorPosY();
        {
            float w = ImGui::GetContentRegionAvail().x, r = S(g_portrait ? 36 : 44);
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 c(p.x + w * 0.5f, p.y + r);
            nx::ui::theme_emblem(dl, c, r * 16 / 7);  // its tile is 2r wide (14 of its 16 units)
            ImGui::Dummy(ImVec2(w, 2 * r + S(12)));
        }
        centered(tr("launcher.home.title"), g_title, 1.1f, kInk);
        ImGui::Dummy(ImVec2(0, S(4)));
        const std::string& ver = contents().version;
        centered(ver.empty() ? tr("launcher.home.version_unknown") : trf("launcher.home.version", ver).c_str(), g_body, 1.0f,
                 kInkSoft);
        ImGui::Dummy(ImVec2(0, S(18)));
        {
            const float pw = std::min(ImGui::GetContentRegionAvail().x, S(380));
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::floor((ImGui::GetContentRegionAvail().x - pw) * 0.5f));
            play_button(pw, S(72));
        }
        hero_h = ImGui::GetCursorPosY() - y0;
        ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
        draw_stitch(ImGui::GetWindowDrawList(), ImVec2(wp.x + S(8), wp.y + S(8)),
                    ImVec2(wp.x + ws.x - S(8), wp.y + ws.y - S(8)), S(21), kSandDeep, S(2));
        ImGui::EndChild();
        if (two) ImGui::SameLine(0, gap);
        else ImGui::Dummy(ImVec2(0, S(10)));
    }
    ImGui::BeginGroup();
    const float y0 = ImGui::GetCursorPosY();
    float w = ImGui::GetContentRegionAvail().x;
    if (!valid) w = std::min(w, S(720)), ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (ImGui::GetContentRegionAvail().x - w) * 0.5f);
    const float x = ImGui::GetCursorPosX();
    for (const A& a : acts) {
        ImGui::SetCursorPosX(x);
        ImGui::PushID(a.id);
        const bool go = home_row(a.id, a.icon, a.color, a.title, a.note.empty() ? nullptr : a.note.c_str(), a.desc, a.enabled);
        ImGui::PopID();
        if (!go) continue;
        if (a.action == 1) start_setup(true);
        if (a.action == 2) pick(kPickBuild);
        if (a.action == 5) g_prep_back = Page::Home, prep_open({folder}, folder, false);
        if (a.action == 9) g_prep_back = Page::Home, prep_open({folder}, folder, false), prep_start();
        if (a.action == 3) {
            DesktopResult r = add_to_desktop();
            toast(r.ok ? trf("launcher.desktop.done", r.where)
                  : !r.kept.empty() ? trf("launcher.desktop.taken", r.kept)
                                    : std::string(tr("launcher.desktop.failed")));
        }
        if (a.action == 4) g_banner.clear(), g_page = Page::Welcome;
        if (a.action == 6) refresh_save_profiles(), g_saves_open = true, g_saves_since = ImGui::GetTime();
        if (a.action == 7) refresh_mods(), g_mods_open = true, g_mods_since = ImGui::GetTime();
        if (a.action == 8) contents(true), g_addons_open = true, g_addons_since = ImGui::GetTime();
    }
    list_h = ImGui::GetCursorPosY() - y0 - ImGui::GetStyle().ItemSpacing.y;
    ImGui::EndGroup();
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
void language_row() {
    Choices langs = {{"auto", tr("common.auto")}};
    for (const nx::ui::UiLanguage& l : nx::ui::ui_languages()) langs.push_back({l.code, l.native_name});
    choice_row(tr("ui.language"), nullptr, menu_language(), langs, set_language);
}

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

// A page of the catalogue as rows; its Special rows drawn by `special` (or left out).
void draw_settings(SettingsPage page, const std::function<void(const Setting&)>& special) {
    for (const Setting& s : nx::ui::settings_page(page)) {
        if (s.shown && !s.shown(game_setting)) continue;
        const char* desc_key = s.desc_of ? s.desc_of(game_setting) : s.desc;
        const char* label = s.label ? tr(s.label) : "";
        const char* desc = desc_key ? tr(desc_key) : nullptr;
        switch (s.kind) {
            case SettingKind::Section: section_line(tr(s.key)); break;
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

std::tm island_tm() {
    const std::time_t t = std::time_t(island_unix_seconds());
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    return tm;
}

int days_in_month(int year, int month) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return month == 2 && leap ? 29 : days[month - 1];
}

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
        tm.tm_mday = std::min(tm.tm_mday, days_in_month(tm.tm_year + 1900, tm.tm_mon + 1));  // 31 March -> February
        set_island_time(tm);
    });
    ImGui::PopID();
    return focused;
}

// The launcher's own settings (launcher.ini) and its shader build before play (config.ini); F1 shows them too.
void launcher_rows() {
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
    heading(tr("tab.game"), nullptr);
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
                bool focused = time_part("day", tm.tm_mday, 1, days_in_month(year, month), "%02d", part, h, &std::tm::tm_mday);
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
    heading("", nullptr);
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
    heading("", nullptr);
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
                if (button(text.c_str(), waiting ? kBlue : kMint, true, half)) g_capturing = k, g_capturing_alt = alt, g_captured = 0;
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
    heading(tr("tab.controls"), nullptr);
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
                nx::ui::hz_value(p, w, h, name.empty() ? tr("controls.none") : name.c_str(), kInk, false, g_scale, g_fonts);
                ImGui::Dummy(ImVec2(w, h));
                return false;
            });
        }
    });
}

void actions_settings() {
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
    if (button_row(account, desc.c_str(), tr(busy ? "online.rustendo.signing_in" : "online.rustendo.sign_in"), !busy))
        nx::rustendo::sign_in_start();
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
    heading("", nullptr);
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

// ---- credits: contributors and the project's references -------------------------------------------------------

// A credit as a row (setting_line): the name, what they did under it where it says; with a link, the whole row opens
// it and lights as a row does.
void credit_entry(const char* name, const char* desc, const char* url = nullptr) {
    ImGui::PushID(name);
    const float inset = S(26.67f), pitch = S(53.33f), bar = S(49.33f);
    const float w = ImGui::GetContentRegionAvail().x, arrow = url && *url ? S(30) : 0, inner = w - arrow;
    ImFont* f = g_fonts.large ? g_fonts.large : g_body;
    const float nfs = f->FontSize * ImGui::GetIO().FontGlobalScale, dfs = nfs * 0.784f;  // the footer explanation's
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
    ImGui::Dummy(ImVec2(w, h + S(2)));  // as setting_line's rows: no divider
}

// Report a problem, as F1's About page: the logs of the game's last two runs from here, config.ini and the
// computer's model in a .zip on the desktop (bug_report.h), written on a thread: zipping a long log takes a moment.
void report_rows() {
    static std::atomic<int> state{0};  // 0 none, 1 writing, 2 written, 3 failed
    static std::mutex lock;
    static std::string path;  // the .zip (or folder) written, or the error
    section_line(tr("report.title"));
    text_small(tr("launcher.report.desc"));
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
    if (button(tr("report.show"), kWhite)) {
        const auto dir = std::filesystem::u8path(shown).parent_path().u8string();
        open_folder(std::string(dir.begin(), dir.end()));
    }
    ImGui::SameLine();
    if (button(tr("report.github"), kWhite)) SDL_OpenURL("https://github.com/ProjectHorizons/Horizons/issues/new");
}

void page_credits() {
    heading(tr("launcher.credits"), nullptr);
    // The people: their GitHub names; only the creators and Project Dodo's say what they are
    credit_entry("SirOMGitsYOU", tr("launcher.credits.contrib.siromgitsyou"), "https://github.com/SirOMGitsYOU");
    credit_entry("Rafacasari", tr("launcher.credits.contrib.rafacasari"), "https://github.com/Rafacasari");
    credit_entry("Nycolazs", tr("launcher.credits.contrib.nycolazs"), "https://github.com/Nycolazs");
    credit_entry("erickgodev", nullptr, "https://github.com/erickgodev");
    credit_entry("vzeol", nullptr, "https://github.com/vzeol");
    credit_entry("YaBoi69er", nullptr, "https://github.com/YaBoi69er");
    credit_entry("RonyNjr", nullptr, "https://github.com/RonyNjr");
    credit_entry("cashcon57", nullptr, "https://github.com/cashcon57");

    section_line(tr("launcher.credits.references"));
    ImGui::Dummy(ImVec2(0, S(4)));
    credit_entry("SuperMarioWonderRecomp", tr("launcher.credits.ref.wonder"),
                 "https://github.com/BelmanteGu/SuperMarioWonderRecomp");
    credit_entry("Ryujinx / Ryubing", tr("launcher.credits.ref.ryujinx"),
                 "https://codeberg.org/Software_arch/Ryubing");
    credit_entry("Dear ImGui", tr("launcher.credits.ref.imgui"), "https://github.com/ocornut/imgui");
    credit_entry("MHGURecomp", tr("launcher.credits.ref.mhgu"), "https://github.com/morerokk/MHGURecomp");
    credit_entry("RenoDX", tr("launcher.credits.ref.renodx"), "https://github.com/clshortfuse/renodx");
    credit_entry("ACNH 60 FPS + SpeedFix", tr("launcher.credits.ref.speedfix"),
                 "https://github.com/tmouh/acnh-60fps");
    credit_entry("NookKit", tr("launcher.credits.ref.nookkit"), "https://github.com/acnhmodding/nookkit");
    credit_entry("SDL3, Capstone, libvpx, libvorbis, FSR 1", tr("launcher.credits.ref.libs"));
    credit_entry("Fredoka, Nunito, Lucide, IconFontCppHeaders", tr("launcher.credits.ref.fonts"));
    credit_entry("LASRecomp", tr("launcher.credits.ref.las"), "https://github.com/peiikai/LASRecomp");
    credit_entry("SwitchRecomp", tr("launcher.credits.ref.switchrecomp"), "https://github.com/bgyss/SwitchRecomp");
    credit_entry("uDPR", tr("launcher.credits.ref.udpr"), "https://github.com/shatter9652/uDPR");
    credit_entry(tr("launcher.credits.ref.ptbr.name"), tr("launcher.credits.ref.ptbr"));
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
    progress_bar(s.phase >= 2 ? 1.0f : s.phase == 1 ? 0.1f + 0.9f * part : 0.1f * part, failed);
    const char* what = s.phase == 0 ? "launcher.shaders.preparing" : "launcher.shaders.compiling";
    if (failed)
        ImGui::TextColored(col4(kDanger), "%s",
                           translate("launcher.shaders.failed", {std::to_string(s.exit_code)}, "").c_str());
    else if (!s.total)
        ImGui::TextUnformatted(tr("launcher.shaders.starting"));
    else
        ImGui::TextUnformatted(translate(what, {std::to_string(s.done), std::to_string(s.total)}, "").c_str());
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

void popups() {
    g_nav_section = 3;
    if (g_confirm_stop) ImGui::OpenPopup("stop");
    if (g_confirm_quit) ImGui::OpenPopup("quit");
    ImGui::SetNextWindowSize(ImVec2(std::min(ImGui::GetIO().DisplaySize.x * 0.9f, S(560)), 0));
    const bool preparing = prepare_running();
    // B or Escape, not the press that opened the question (B on Build / Preparing asks to stop).
    auto cancel_key = [] {
        return !ImGui::IsWindowAppearing() &&
               (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false));
    };
    if (ImGui::BeginPopupModal("stop", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
        ImGui::TextWrapped("%s", tr(preparing ? "launcher.prep.cancel_confirm" : "launcher.build.cancel_confirm"));
        ImGui::Dummy(ImVec2(0, S(6)));
        if (button(tr("launcher.stop"), kDanger)) {
            if (preparing)
                prepare_cancel();
            else
                setup_cancel();
            g_confirm_stop = false, ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        bool cancel = button(tr("common.no"), kWhite);
        ImGui::SetItemDefaultFocus();
        if (cancel || cancel_key()) g_confirm_stop = false, ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::SetNextWindowSize(ImVec2(std::min(ImGui::GetIO().DisplaySize.x * 0.9f, S(560)), 0));
    if (ImGui::BeginPopupModal("quit", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
        ImGui::TextWrapped("%s", tr(preparing ? "launcher.prep.quit_confirm" : "launcher.quit_confirm"));
        ImGui::Dummy(ImVec2(0, S(6)));
        if (button(tr("launcher.stop_quit"), kDanger)) {
            setup_cancel();
            prepare_cancel();
            g_quit_after_stop = true;
            g_confirm_quit = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        bool cancel = button(tr("common.no"), kWhite);
        ImGui::SetItemDefaultFocus();
        if (cancel || cancel_key()) g_confirm_quit = false, ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (g_quit_after_stop && !setup_state().running && !prepare_running()) g_exit = true;
    if (g_rebuild_popup && g_page == Page::Home && !g_confirm_quit && !g_shader_open && !g_addons_open &&
        !g_saves_open && !g_mods_open && rebuild_from_home(false))
        ImGui::OpenPopup("rebuild");
    ImGui::SetNextWindowSize(ImVec2(std::min(ImGui::GetIO().DisplaySize.x * 0.9f, S(560)), 0));
    if (ImGui::BeginPopupModal("rebuild", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
        ImGui::TextWrapped("%s", tr("launcher.rebuild.popup"));
        ImGui::Dummy(ImVec2(0, S(6)));
        if (button(tr("launcher.home.rebuild"), kOk, !update_pending())) {
            g_rebuild_popup = false, ImGui::CloseCurrentPopup();
            rebuild_from_home(true);
        }
        ImGui::SameLine();
        if (button(tr("launcher.rebuild.later"), kWhite) || cancel_key())
            g_rebuild_popup = false, ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    shader_popup();
    addons_popup();
    saves_popup();
    mods_popup();
    g_nav_section = -1;
}

}  // namespace

// ---- entry points ---------------------------------------------------------------------------------------------

void pages_init(SDL_Window* window, bool discord_join) {
    g_window = window;
    Ini& s = settings();
    g_install = s.get("launcher.install", default_install_dir());
    if (std::string g = s.get("files.game"); is_dir(g)) set_item(g_game, Kind::Game, g);
    g_shown_game = g_game.path, g_shown_install = g_install;
    std::string build = s.get("launcher.build");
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
        g_rebuild_popup = s.get("launcher.rebuild_notice") == "1";
    }
    g_rebuild_notice = s.get("launcher.rebuild_notice") == "1";
    // Started by RecompLauncher (recomplauncher.json): its game folder, not remembered over the player's own.
    // SDL_getenv: UTF-8 on Windows too.
    if (const char* root = SDL_getenv("NX_DATA_ROOT"); updated_elsewhere() && root && is_dir(root)) {
        set_build(root, false);
        load_game_ini();
        g_page = Page::Home;
    }
    // Tests: a card's search shown, a page directly (main.cpp).
    if (const char* q = std::getenv("NX_LAUNCHER_SEARCH"); q && std::strcmp(q, "game") == 0) search(kSlotGame);
    if (const char* p = std::getenv("NX_LAUNCHER_PAGE")) {
        std::string n = p;
        if (n == "welcome") g_page = Page::Welcome;
        if (n == "files") g_page = Page::Files;
        if (n == "source") g_page = Page::Source;
        if (n == "install") g_prereqs = check_prerequisites(g_install), g_page = Page::Install;
        if (n == "build") start_setup(false);
        if (n == "home") g_page = Page::Home;
        if (n == "addons") g_page = Page::Home, g_addons_open = true, g_addons_since = -1;  // the add-on panel open
        if (n == "saves") g_page = Page::Home, g_saves_open = true, g_saves_since = -1;  // the save files open
        if (n == "saves_import") g_page = Page::Home, g_saves_open = g_saves_import_open = true, g_saves_since = -1;
        if (n == "mods") g_page = Page::Home, refresh_mods(), g_mods_open = true, g_mods_since = -1;
        if (n == "mod_info")  // every mod with its details
            for (const auto& m : (g_page = Page::Home, refresh_mods(), g_mods_open = true, g_mods_since = -1, g_mods))
                g_mods_expanded.insert(m.id);
        if (n == "mod_consent")  // the question of the first with a script
            for (const auto& m : (g_page = Page::Home, refresh_mods(), g_mods_open = true, g_mods_since = -1, g_mods))
                if (g_mods_consent_id.empty() && m.has_luau) g_mods_consent_id = m.id;
        if (n == "mod_settings")  // of the first mod that has any
            for (const auto& m : (g_page = Page::Home, refresh_mods(), g_mods_open = true, g_mods_since = -1, g_mods))
                if (g_mods_settings_id.empty() && !m.settings.empty()) g_mods_settings_id = m.id;
        if (n == "settings" || n == "game") g_page = Page::Game;
        if (n == "video") g_page = Page::Video;
        if (n == "audio") g_page = Page::Audio;
        if (n == "controls") g_page = Page::Controls;
        if (n == "credits") g_page = Page::Credits;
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
            prep_open(list(std::getenv("NX_LAUNCHER_PREPARE_IN")), o ? o : "", false);
            g_prep.dlc = list(std::getenv("NX_LAUNCHER_PREPARE_DLC"));
            prep_probe();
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
}

void pages_key(int scancode) {
    if (g_capturing >= 0 && !g_captured) g_captured = scancode;
}

void pages_drop(const std::string& path, float x, float y) {
    g_dragging = false;
    if (g_page == Page::Build || g_page == Page::Preparing) return;
    // On a card it is that card's; elsewhere it goes where it looks like it belongs: on the prepare page the game's
    // files (or an add-on's, by its folder's name), in a release a folder is the game folder (prepared first when it
    // is not yet), else a game folder to the files page and another folder is taken for a build folder.
    int slot = slot_at(ImVec2(x, y));
    if (slot >= kSlotPrepKeys) return prep_pick(slot, path);
    if (g_page == Page::Prepare) {
        const bool addon = nx::prepare::dlc_index_from_path(path) >= 0 && !g_prep.inputs.empty();
        const std::string ext = lower_text(file_name(path));
        if (g_prep_packages && (ext.ends_with(".keys") || ext.ends_with(".txt"))) return prep_pick(kSlotPrepKeys, path);
        return prep_pick(addon ? kSlotPrepDlc : kSlotPrepGame, path);
    }
    if (!player_beside().empty() && is_dir(path) && (g_page == Page::Welcome || g_page == Page::Home))
        return use_build_folder(path);
    Kind k;
    if (slot >= 0) {
        k = slot_kind(slot, path);
    } else if (!classify_file(path, k)) {
        if (is_dir(path) && (g_page == Page::Welcome || g_page == Page::Home)) return use_build_folder(path);
        g_banner = trf("launcher.err.drop", file_name(path));
        return;
    }
    g_banner.clear();
    use_file(k, path);
    if (g_page != Page::Files && setup_supported()) g_page = Page::Files;
}

void pages_drag(bool over, float x, float y) {
    g_dragging = over;
    g_drag_pos = ImVec2(x, y);
}

void pages_close_requested() {
    if (update_progress().stage == UpdateStage::Installing) return;  // a moment: the files are being swapped
    if (setup_state().running || prepare_running())
        g_confirm_quit = true;
    else
        shader_build_cancel(), g_exit = true;  // the builder has saved what it compiled each minute
}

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

void go_back() {
    if (!back_label()) return;
    if (g_page == Page::Online && g_friends_view) return void(g_friends_view = false);  // the Friends view first
    const Page from = g_page;
    switch (g_page) {
        case Page::Welcome: case Page::Game: case Page::Video: case Page::Audio: case Page::Controls: case Page::Online:
        case Page::Credits:
            g_page = Page::Home;
            break;
        case Page::Files: case Page::Source: g_page = Page::Welcome; break;
        case Page::Install: g_page = Page::Files; break;
        case Page::Prepare: g_page = g_prep_back; break;
        case Page::Preparing:
            if (prepare_running()) g_confirm_stop = true;
            else g_page = Page::Prepare, prep_probe();
            break;
        case Page::Build:
            if (setup_state().running) g_confirm_stop = true;
            else g_page = g_rebuild ? Page::Home : Page::Install;
            break;
        default: break;
    }
    if (g_page != from) g_banner.clear();
}

// The footer, as F1's (docs/UI_DESIGN.md, The footer): from the right what A does, Back (B) where it leads somewhere,
// Quit (the controller's minus); at the left the lit row's explanation, else a notice. Returns how far a long one
// reaches above the footer: the page ends above it from the next frame.
float footer(const nx::ui::HzRect& in, float guide_y, float footer_top, bool controller) {
    const Keys k = keys(controller);
    float right = in.max.x - S(26.67f), w = 0;
    nx::ui::hz_key_guide(k.ok, choose_label().c_str(), ImVec2(right, guide_y), g_scale, g_fonts, &w);
    right -= w + S(6);
    if (const char* back = back_label()) {
        if (nx::ui::hz_key_guide(k.back, back, ImVec2(right, guide_y), g_scale, g_fonts, &w)) go_back();
        right -= w + S(6);
    }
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
    const bool popup_before = popup_last_frame || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) ||
                              g_confirm_stop || g_confirm_quit || g_shader_open || g_addons_open || g_saves_open ||
                              g_mods_open;
    auto direction = [](ImGuiKey dpad, ImGuiKey stick) {
        return ImGui::IsKeyPressed(dpad, true) || ImGui::IsKeyPressed(stick, true);
    };
    const int dx = int(direction(ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickRight)) -
                   int(direction(ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadLStickLeft));
    const int dy = int(direction(ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadLStickDown)) -
                   int(direction(ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadLStickUp));
    const bool popup_requested =
        g_confirm_stop || g_confirm_quit || g_shader_open || g_addons_open || g_saves_open || g_mods_open ||
        g_rebuild_popup;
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
    const float header_h = S(160);
    const nx::ui::HzRect in = nx::ui::hz_card(bg, ImVec2(0, 0), ds, header_h, scale, false);
    g_animating = true;  // its clouds drift
    if (!popup_before && ctx.ActiveId == 0) {  // the shoulder buttons (PgUp / PgDn) change the tab
        const std::vector<Page> pages = tab_pages();
        const auto at = std::find(pages.begin(), pages.end(), g_page);
        const int step = int(ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) || ImGui::IsKeyPressed(ImGuiKey_PageDown, false)) -
                         int(ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) || ImGui::IsKeyPressed(ImGuiKey_PageUp, false));
        if (at != pages.end() && step)
            open_tab(pages[size_t((int(at - pages.begin()) + step + int(pages.size())) % int(pages.size()))]);
    }
    card_header(in, header_h, connected);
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
    g_nav_items.clear();
    g_nav_section = 0;
    // The footer as F1's: its key guides' centre 33.3 px above the card's inner bottom, the page ending 33 px over it.
    const float guide_y = in.max.y - S(33.3f), footer_top = guide_y - S(33);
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
        const float list_w = panels ? w : std::min(S(853.33f), w - 2 * S(80));
        const float pad = std::max(S(24), (w - list_w) * 0.5f) - ImGui::GetStyle().WindowPadding.x + S(26.67f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, 0));
    }
    ImGui::BeginChild("##page", ImVec2(0, std::max(S(40), footer_top - footer_extra + grow - ImGui::GetCursorScreenPos().y)),
                      ImGuiChildFlags_NavFlattened | ImGuiChildFlags_AlwaysUseWindowPadding,
                      still ? ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoScrollbar : ImGuiWindowFlags_None);
    ImGui::PopStyleVar();
    if (still && ImGui::GetScrollY() != 0) ImGui::SetScrollY(0);
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, S(11.3f)));  // as F1's page: its first line 14 + 11.3 px under the header
    g_nav_section = 1;
    const int pi = int(g_page);
    // NX_LAUNCHER_UPDATE_AUTO=1 (tests, with NX_LAUNCHER_VERSION): the update installed at once, on any page
    static const bool auto_install = std::getenv("NX_LAUNCHER_UPDATE_AUTO") != nullptr;
    if (auto_install && update_progress().stage == UpdateStage::Idle && update_can_install()) update_install_start();
    // The update in place: the new launcher started at once, unless Play has started (the launcher quits then) or a
    // preparation or build would be stopped, or the save files are open (then once they close); the notice's Restart if
    // starting it fails.
    static bool restarted = false;
    if (!restarted && update_progress().stage == UpdateStage::Done && g_opening_since < 0 && !prepare_running() &&
        !setup_state().running && !g_saves_open)
        restarted = true, update_restart();
    if (g_page == Page::Home) update_notice(), rebuild_notice();  // above the page, which starts at the top
    switch (g_page) {
        case Page::Welcome: page_welcome(); break;
        case Page::Files: page_files(); break;
        case Page::Install: page_install(); break;
        case Page::Build: page_build(); break;
        case Page::Home: page_home(); break;
        case Page::Game: page_game(); break;
        case Page::Video: page_video(); break;
        case Page::Audio: page_audio(); break;
        case Page::Controls: page_controls(); break;
        case Page::Online: page_online(); break;
        case Page::Credits: page_credits(); break;
        case Page::Prepare: page_prepare(); break;
        case Page::Preparing: page_preparing(); break;
        case Page::Source: page_source(); break;
        case Page::Count: break;
    }
    switch (g_page) {  // the page's own buttons, at its end
        case Page::Files: actions_files(); break;
        case Page::Install: actions_install(); break;
        case Page::Build: actions_build(); break;
        case Page::Game: actions_settings(); break;
        case Page::Prepare: actions_prepare(); break;
        case Page::Preparing: actions_preparing(); break;
        default: break;
    }
    static const char* scroll = std::getenv("NX_LAUNCHER_SCROLL");  // tests: 0..1 of the page's scroll range
    if (scroll) ImGui::SetScrollY(ImGui::GetScrollMaxY() * float(std::atof(scroll)));
    {  // against the page's height without `grow`: else growing would undo itself the next frame
        const ImGuiWindow* page = ImGui::GetCurrentWindow();
        overflow[pi] = std::max(0.0f, page->DC.CursorMaxPos.y - page->DC.CursorStartPos.y - (page->InnerRect.GetHeight() - grow));
    }
    ImGui::EndChild();
    g_nav_section = 2;
    footer_extra = footer(in, guide_y, footer_top, connected);
    g_nav_section = -1;
    popups();
    const bool popup_active =
        g_confirm_stop || g_confirm_quit || g_shader_open || g_addons_open || g_saves_open || g_mods_open ||
        g_rebuild_popup;
    if (controller_navigation && popup_active && ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) &&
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
    } else if (controller_navigation && !popup_before && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) &&
        !g_confirm_stop && !g_confirm_quit && !g_shader_open && !g_addons_open && !g_saves_open && !g_mods_open &&
        drawn_page == g_page && !g_nav_items.empty()) {
        const bool page_changed = !nav_page_valid || nav_page != g_page;
        auto focused = std::find_if(g_nav_items.begin(), g_nav_items.end(), [&](const NavItem& item) { return item.id == ctx.NavId; });
        if (page_changed || focused == g_nav_items.end()) {
            const ImGuiID saved = saved_focus[int(g_page)];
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
    popup_last_frame = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) || g_confirm_stop || g_confirm_quit ||
                       g_shader_open ||
                       g_addons_open || g_saves_open || g_mods_open;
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
std::string log_file_path() { return launcher::g_build.data + "/nx_play.log"; }
}  // namespace nx
