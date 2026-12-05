// The project's name as players see it: Project Horizons, "New Horizons Recomp". Window titles, dialogs, shortcuts,
// the bug report, the launcher's file; the app id is io.github.projecthorizons, the folders and release assets
// ProjectHorizons. The launcher's updater takes releases from ProjectHorizons/Horizons alone (launcher/update_url.h).
#pragma once

#include <string>

#define NX_PRODUCT_NAME "Project Horizons"
#define NX_PRODUCT_TAGLINE "New Horizons Recomp"

// The game's window: "Project Horizons — Animal Crossing: New Horizons" (the dash as UTF-8 bytes, whatever the compiler's
// source code page).
inline std::string nx_game_window_title(const char* game) { return std::string(NX_PRODUCT_NAME " \xE2\x80\x94 ") + game; }
