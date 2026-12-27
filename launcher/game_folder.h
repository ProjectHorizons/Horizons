// The game's library for Android in a game folder.
#pragma once

#include <filesystem>
#include <system_error>

namespace launcher {

// game/android-arm64/libacnh_game.so (prepare/), or at the top of a folder tools/android/push_android.sh filled; empty
// when there is none, or not the game's executable with it, or while a preparation of the folder has not finished
// (.import without complete: its RomFS may be half written).
inline std::filesystem::path android_game_library(const std::filesystem::path& folder) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(folder / "analysis/main.bin", ec)) return {};
    if (std::filesystem::is_directory(folder / ".import", ec) && !std::filesystem::exists(folder / ".import/complete", ec)) return {};
    for (const char* lib : {"game/android-arm64/libacnh_game.so", "libacnh_game.so"})
        if (std::filesystem::is_regular_file(folder / lib, ec)) return folder / lib;
    return {};
}

}  // namespace launcher
