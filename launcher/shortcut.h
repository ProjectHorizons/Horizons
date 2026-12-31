// Which shortcuts "Add to desktop" (desktop.cpp) may replace: only those the launcher made itself, under its name
// (Project Horizons), told by what they hold and never by their file name. Anything else under that name is the
// player's: it stays, and the launcher says so.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>

#if defined(__linux__)
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#endif

#include "util/brand.h"

namespace launcher {

// What a Windows .lnk holds; read is false when it could not be loaded or any of it could not be read.
struct ShortcutInfo {
    bool read = false;
    std::wstring target, arguments, description;
};

// A .lnk as the launcher makes them: to a launcher, in whichever folder (the player may have moved it since), with no
// arguments.
inline bool is_our_shortcut(const ShortcutInfo& s) {
    if (!s.read || !s.arguments.empty() || s.description != L"" NX_PRODUCT_NAME) return false;
    std::wstring file = s.target.substr(s.target.find_last_of(L"\\/") + 1);
    for (wchar_t& c : file)  // Windows names: the case does not matter
        if (c >= L'A' && c <= L'Z') c = wchar_t(c + 32);
    return file == L"project horizons launcher.exe";
}

// A Mac's alias on the desktop: a symlink to exactly one of the two places the app is installed in.
inline bool is_our_alias(const std::filesystem::path& alias, const std::filesystem::path& home) {
    std::error_code ec;
    const std::filesystem::path to = std::filesystem::read_symlink(alias, ec);  // an error for anything but a symlink
    return !ec && (to.native() == std::filesystem::path("/Applications/ProjectHorizons.app").native() ||
                   (!home.empty() && to.native() == (home / "Applications" / "ProjectHorizons.app").native()));
}

// The Linux .desktop file for the launcher in `dir` (its folder, ending in '/').
inline std::string desktop_entry(std::string_view name, const std::string& dir) {
    return "[Desktop Entry]\nType=Application\nName=" + std::string(name) +
           "\nComment=Animal Crossing: New Horizons, recompiled\n"
           "Exec=\"" + dir + NX_PRODUCT_NAME " Launcher\"\nPath=" + dir + "\nIcon=io.github.projecthorizons\n"
           "Terminal=false\nCategories=Game;\nStartupWMClass=io.github.projecthorizons\n";
}

// Whether a .desktop file's text is that one, whole, for whichever folder: one the player changed (an option or
// a variable before the program, another icon) is not.
inline bool is_our_desktop_entry(const std::string& text) {
    const std::string_view key = "\nPath=";
    const size_t at = text.find(key), end = at == std::string::npos ? at : text.find('\n', at + key.size());
    if (end == std::string::npos) return false;
    const std::string dir = text.substr(at + key.size(), end - at - key.size());
    return text == desktop_entry(NX_PRODUCT_NAME, dir);
}

// Taken: something is there that cannot be told to be the launcher's (another's, changed, or not readable); it stays.
// Failed: anything else, also when it cannot be told whether something is there.
enum class Placed { Made, Taken, Failed };

// Makes the shortcut `now`. ours(path): whether the launcher made what is there; make(path), a Placed: makes it,
// replacing one of ours. Unless it is Made nothing is changed.
template <class Ours, class Make>
Placed place_shortcut(const std::filesystem::path& now, Ours ours, Make make) {
    std::error_code ec;
    const std::filesystem::file_type there = std::filesystem::symlink_status(now, ec).type();
    if (there == std::filesystem::file_type::none) return Placed::Failed;  // an error: no access to the folder, ...
    if (there != std::filesystem::file_type::not_found && !ours(now)) return Placed::Taken;
    return make(now);
}

// The alias of the installed app on a Mac's desktop, in `desktop`.
inline Placed place_alias(const std::filesystem::path& desktop, const std::filesystem::path& installed,
                          const std::filesystem::path& home) {
    return place_shortcut(
        desktop / NX_PRODUCT_NAME,
        [&](const std::filesystem::path& p) { return is_our_alias(p, home); },
        [&](const std::filesystem::path& p) {
            std::error_code ec;
            if (is_our_alias(p, home)) std::filesystem::remove(p, ec);
            std::filesystem::create_symlink(installed, p, ec);  // fails if anything is there
            return ec ? Placed::Failed : Placed::Made;
        });
}

#if defined(__linux__)
// Renames `from` to `to`, which must not exist; false (with errno, EEXIST if it does) and nothing changed otherwise.
inline bool rename_new(const char* from, const char* to) {
    if (renameat2(AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE) == 0) return true;
    if (errno != EINVAL && errno != ENOSYS) return false;
    if (link(from, to) != 0) return false;  // a file system without it: link() replaces nothing either
    unlink(from);
    return true;
}

// Writes an executable text file whole or not at all: to a new file beside it, which takes the name once it is all on
// the disk. What has the name by then is replaced only if ours(path) says so. On an error only the new file goes.
template <class Ours>
Placed publish_file(const std::filesystem::path& to, std::string_view text, Ours ours) {
    std::string tmp = (to.parent_path() / ("." + to.filename().string() + ".XXXXXX")).string();
    const int fd = mkostemp(tmp.data(), O_CLOEXEC);  // O_EXCL: never something already there
    if (fd < 0) return Placed::Failed;
    bool ok = true;
    for (size_t at = 0; ok && at < text.size();) {
        const ssize_t n = write(fd, text.data() + at, text.size() - at);
        if (n > 0) at += size_t(n);
        else ok = n < 0 && errno == EINTR;
    }
    ok = ok && fchmod(fd, 0755) == 0 && fsync(fd) == 0;
    ok = close(fd) == 0 && ok;
    Placed placed = Placed::Failed;
    if (ok) {
        std::error_code ec;
        const std::filesystem::file_type there = std::filesystem::symlink_status(to, ec).type();
        if (there == std::filesystem::file_type::not_found) {
            if (rename_new(tmp.c_str(), to.c_str())) return Placed::Made;
            if (errno == EEXIST) placed = Placed::Taken;  // made by another just now
        } else if (there != std::filesystem::file_type::none) {
            if (!ours(to)) placed = Placed::Taken;
            else if (rename(tmp.c_str(), to.c_str()) == 0) return Placed::Made;
        }
    }
    unlink(tmp.c_str());
    return placed;
}
#endif

}  // namespace launcher
