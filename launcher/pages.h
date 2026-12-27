// What the launcher's page files share (pages.cpp, library.cpp): the open page, the game folder, questions to the player
// and file dialogs.
#pragma once

#include "launcher.h"
#include "nav.h"

#include <functional>
#include <string>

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
              kPickPrepPackage, kPickPrepPackageDlc };
void pick(Target t);

// An update being installed, or installed and the launcher about to restart into it: no Play till then.
inline bool update_pending() { return update_busy() || update_progress().stage == UpdateStage::Done; }

}  // namespace launcher
