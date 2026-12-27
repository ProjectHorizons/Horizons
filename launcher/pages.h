// What the launcher's page files share (pages.cpp, library.cpp): the open page, the game folder, questions to the player
// and file dialogs.
#pragma once

#include "launcher.h"
#include "nav.h"
#include "save_profiles.h"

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

// File dialogs, answered in a later frame (apply_picks).
enum Target { kPickGame, kPickInstall, kPickBuild, kPickSaveImport, kPickSaveExport, kPickModImportFolder,
              kPickModImportZip, kPickPrepGame, kPickPrepDlc, kPickPrepOut, kPickPrepArchive, kPickPrepKeys,
              kPickPrepPackage, kPickPrepPackageDlc, kPickSaveImportZip, kPickAddOn };
void pick(Target t);

// An update being installed, or installed and the launcher about to restart into it: no Play till then.
inline bool update_pending() { return update_busy() || update_progress().stage == UpdateStage::Done; }

// ---- what is in the game folder (library.cpp) -----------------------------------------------------------------

extern std::vector<nx::save_profiles::ProfileInfo> g_save_profiles;
extern std::string g_save_profile_active;
extern bool g_profiles_notice;  // g_banner says something about the islands: it stays till another is chosen

void refresh_mods();
void import_mod_file(const std::string& path);  // a .zip, a folder or a NookKit .json
void refresh_save_profiles();
bool select_save_profile(const std::string& id, bool start_empty = false);  // false: refused, or asks the player first
void import_new_save(const std::string& from);  // a folder or a .zip
std::string island_in_play();
const BuildContents& contents(bool refresh = false);

void open_page(Page p);  // and reads what it shows
void page_mods();
void page_mod();
void page_saves();
void page_save();
void page_save_import();
void page_backups();
void page_addons();
bool test_page(const std::string& name);  // NX_LAUNCHER_PAGE's (pages_init), false when it is none of these

}  // namespace launcher
