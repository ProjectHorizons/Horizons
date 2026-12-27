// Which folders the Android launcher takes as a game to play (launcher/game_folder.h).
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "game_folder.h"

namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(failures++, std::printf("line %d: %s\n", __LINE__, #x)))

static void put(const fs::path& p) {
    fs::create_directories(p.parent_path());
    std::ofstream(p) << "x";
}

int main() {
    const fs::path top = fs::temp_directory_path() / "nx_android_folder_test";
    fs::remove_all(top);
    using launcher::android_game_library;
    const fs::path prepared = top / "prepared", pushed = top / "pushed", half = top / "half", computer = top / "computer";
    put(prepared / "game/android-arm64/libacnh_game.so"), put(prepared / "analysis/main.bin");
    put(pushed / "libacnh_game.so"), put(pushed / "analysis/main.bin");
    const fs::path stopped = top / "stopped";  // a second preparation did not finish
    put(stopped / "game/android-arm64/libacnh_game.so"), put(stopped / "analysis/main.bin"), put(stopped / ".import/lock");
    put(prepared / ".import/complete");
    put(half / "game/android-arm64/libacnh_game.so");
    put(computer / "game/windows-x64/acnh_game.dll"), put(computer / "analysis/main.bin");
    CHECK(android_game_library(prepared) == prepared / "game/android-arm64/libacnh_game.so");
    CHECK(android_game_library(pushed) == pushed / "libacnh_game.so");
    CHECK(android_game_library(half).empty());
    CHECK(android_game_library(stopped).empty());
    CHECK(android_game_library(computer).empty());
    CHECK(android_game_library(top / "none").empty());
    fs::remove_all(top);
    return failures != 0;
}
