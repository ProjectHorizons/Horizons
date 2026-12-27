// The launcher in the Android app (Launcher.java, SDL's activity): what the pages ask of the phone.
#pragma once

#include "launcher.h"

#include <string>

namespace launcher {

void android_start();        // first thing in main: SDL's activity is there, and runs main again if it is made again
void android_end();          // last thing in main
void android_first_frame();  // the page is on the screen: Java's cover over the black surface goes

// Why the app was opened, once: "" (its icon), "play" (straight into the game: the game's own restart), "pick" (the
// icon's Change game folder) or "error:" and why the game could not go on.
std::string android_opened_for();

// The game folder of the last time (data_root.txt, which the game reads too), "" when none.
std::string saved_game_folder();
void save_game_folder(const std::string& folder);
// Whether the app may read `path`: its own folders always, the phone's storage and cards with all-files access.
bool can_read(const std::string& path);
std::vector<std::string> app_folders();  // the app's own, on the phone and on memory cards

// The system's picker for Target `t`, answered in picked(). A path that needs all-files access asks for it first.
enum class PickKind { Folder, GameFiles, Keys, Copy };  // Copy: one file, copied where the app can read it
void android_pick(int t, PickKind kind);
void android_use(int t, const std::string& path);  // `path` as if picked: asks for the access it needs

// The game loads on a thread of its own (launch_game); why it did not, once. The activity ends when it did.
bool launch_failed(std::string& why);

void to_background();   // Back on Home
void prepare_begin();   // the service that keeps the phone awake: it calls prepare_run() when the tools are ready

}  // namespace launcher
