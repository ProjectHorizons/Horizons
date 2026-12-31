// What the launcher's page files share (pages.cpp, library.cpp): the open page, the game folder, questions to the player
// and file dialogs.
#pragma once

#include "launcher.h"
#include "nav.h"
#include "prepare_job.h"
#include "saves/save_profiles.h"
#include "ui/settings_catalog.h"

#include <functional>
#include <string>
#include <vector>

namespace launcher {

extern Page g_page;
extern Build g_build;
extern const char* g_build_problem;  // "" when g_build is valid
extern Ini g_game_ini;               // the game's config.ini
void load_game_ini();

// A question over the page, one at a time: `yes` does it, Cancel (or `no`) has the focus first.
struct Ask {
    std::string title, text, yes;
    std::function<void()> then;
    bool danger = false;  // it deletes: in red
    std::string no = {};
};
void ask(Ask a);
void ask_stop();  // the preparation, or the setup

// File dialogs, answered in a later frame (apply_picks).
enum Target { kPickGame, kPickInstall, kPickBuild, kPickSaveImport, kPickSaveImportZip, kPickSaveExport, kPickModImportFolder,
              kPickModImportZip, kPickGameFiles, kPickGameFolder, kPickPrepKeys, kPickPrepDlc, kPickPrepOut, kPickAddOn,
              kPickAddOnFiles };
void pick(Target t);
void picked(int target, std::vector<std::string> paths);  // a dialog's answer, on any thread; no paths: cancelled
void pick_refused(const std::string& why);

// An update being installed, or installed and the launcher about to restart into it: no Play till then.
inline bool update_pending() { return update_busy() || update_progress().stage == UpdateStage::Done; }

inline constexpr const char* kDiscordUrl = "https://discord.gg/BfkxwynZBM";
void language_row();

void use_build_folder(const std::string& folder);  // the game folder to play, prepared first when it is not yet
void game_built(std::string folder);               // ready to play: Home
void game_prepared(const std::string& folder);

// ---- the first run and a checkout's setup (first_run.cpp) -----------------------------------------------------

struct Item {
    std::string path;
    FileCheck check;
};
extern Item g_game;          // a checkout: the game folder the game is built from
extern std::string g_install;  // and where to
extern std::vector<Prereq> g_prereqs;
void search_again();  // the games in the player's folders
void use_game_folder(const std::string& path);
void save_files();

void source_rows();  // where the player's own game comes from
void page_welcome(const char* title = nullptr, const char* text = nullptr);  // Home's own when its game folder is gone
void page_files();
void page_install();
void page_build();
void start_setup(bool rebuild);
void setup_back();

// A long job's page: what is running, how far, Stop and its log. True when Try again is pressed.
struct JobView {
    std::string title, text, what, time, log_path;
    std::vector<std::string> errors;
    float fraction = 0;
    bool running = false, failed = false;
    const std::vector<std::string>* lines = nullptr;
};
bool job_page(const JobView& v);

// ---- the preparation (prepare_page.cpp) -----------------------------------------------------------------------

// The page with these files; `out` "": where the last one went. Back leads to `from`.
void prep_open(const std::vector<std::string>& inputs, const std::string& out, bool in_place, Page from);
void prep_take(const std::vector<std::string>& paths);  // files or folders the player gives: each is told by its name
void prep_take_addon(const std::string& folder);
void prep_take_out(const std::string& folder);
// A folder chosen as the game folder that is not one yet (a release): the files of a game the player extracted are
// prepared where they are; a folder prepared without this computer's code (or for another Project Horizons) is prepared
// again, keeping what is right. False when it is neither.
bool prep_offer(const std::string& folder);
bool prep_resume();  // at the start: the picks of a preparation that did not finish
void prep_start();
void prep_back();
// What runs and how far, or how it ended: a line for the phone's notification.
std::string prepare_summary(const PrepareState& s);
bool is_game_file(const std::string& path);  // an NSP, XCI, NX or NUP file
void page_prepare();
void page_preparing();

// ---- what is in the game folder (library.cpp) -----------------------------------------------------------------

extern std::vector<nx::save_profiles::ProfileInfo> g_save_profiles;
extern std::string g_save_profile_active;
extern bool g_profiles_notice;  // g_banner says something about the islands: it stays on Home and the saves' pages

void refresh_mods();
void import_mod_file(const std::string& path);  // a .zip, a folder or a NookKit .json
void refresh_save_profiles();
bool select_save_profile(const std::string& id, bool start_empty = false);  // false: refused, or asks the player first
void import_new_save(const std::string& from);  // a folder or a .zip
std::string island_in_play();
const BuildContents& contents(bool refresh = false);
void library_reset();  // a launcher started again in the same process (Android)
extern bool g_can_add;  // Add-ons: the folder can be prepared again here, with one more

// ---- the frame (pages.cpp) ------------------------------------------------------------------------------------

extern SDL_Window* g_window;
extern bool g_portrait, g_exit;
extern std::string g_build_folder;  // the last one given to set_build, valid or not
extern bool g_build_stale;          // the game folder's library is another Project Horizons'
extern bool g_rebuild_popup, g_rebuild_notice;  // the launcher was updated and the game folder not rebuilt since

std::string menu_language();
void set_language(const std::string& code);
bool quick_play_on();
bool field_row(const char* label, const char* desc, const char* id, const char* key, char* buf, size_t n);
void save_game_ini(const char* key, const std::string& value);

// ---- Home and Play (home_page.cpp) ----------------------------------------------------------------------------

extern double g_opening_since;  // when Play started the game; -1: it has not
extern bool g_shader_open, g_shaders_ready;

void play();
bool needs_preparing();
bool rebuild_from_home(bool start);
void launch_refused(const std::string& why);
void opening_overlay();
void update_notice();
void rebuild_notice();
void shader_popup();
void page_home();
void home_rows(bool valid, bool again);  // what is beside Play: a phone's Game files page too

// ---- the settings (settings_pages.cpp) ------------------------------------------------------------------------

// The settings tabs, as F1's (runtime/src/ui/settings_catalog.h).
inline constexpr Page kSettingsTabs[] = {Page::Game, Page::Video, Page::Audio, Page::Controls, Page::Online};

extern bool g_show_advanced;
extern int g_capturing, g_captured, g_capture_ended;  // the keyboard binding waiting for its key (pages_key)

void store_setting(const std::string& key, const std::string& value);
void settings_title(const char* name, bool own_heading = false);
void draw_settings(nx::ui::SettingsPage page, const std::function<void(const nx::ui::Setting&)>& special);
void page_game();
void page_video();
void page_audio();
void page_controls();
void page_settings_list();
void page_game_files();
void actions_settings();

// ---- online and the credits (online_page.cpp, credits_page.cpp) -----------------------------------------------

extern bool g_friends_view;
void page_online();
void page_credits();
void page_report();

// ---- what is in the game folder, page by page (library.cpp) ---------------------------------------------------

void open_page(Page p);  // and reads what it shows
void go_back();
bool can_go_back();  // inside another page, or a step of the setup
void page_mods();
void page_mod();
void page_saves();
void page_save();
void page_save_import();
void page_backups();
void page_addons();
bool test_page(const std::string& name);  // NX_LAUNCHER_PAGE's (pages_init), false when it is none of these

}  // namespace launcher
