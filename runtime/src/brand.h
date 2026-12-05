// The project's name as players see it: Project Horizons, "New Horizons Recomp" (formerly ACNHRecomp). Shown text only:
// window titles, dialogs, shortcuts, the bug report, the launcher's file. The other executables, the app id io.github.acnhrecomp, the data and
// config folders and the release assets keep their acnhrecomp names, so installed copies and saves keep working. The
// launcher's updater takes releases from ProjectHorizons/Horizons alone (launcher/update_url.h).
#pragma once

#include <string>

#define NX_PRODUCT_NAME "Project Horizons"
#define NX_PRODUCT_TAGLINE "New Horizons Recomp"

// The game's window: "Project Horizons — Animal Crossing: New Horizons" (the dash as UTF-8 bytes, whatever the compiler's
// source code page).
inline std::string nx_game_window_title(const char* game) { return std::string(NX_PRODUCT_NAME " \xE2\x80\x94 ") + game; }
