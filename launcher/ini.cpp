// ini.h. Without SDL: tests/launcher/launcher_ini_test.cpp builds it alone.
#include "ini.h"

#include <filesystem>
#include <system_error>

#include "core/ini_file.h"
#include "saves/save_storage.h"
#include "util/files.h"

namespace launcher {

using nx::u8_path;

void Ini::load(const std::string& path) {
    path_ = path;
    entries_.clear();
    std::string text;
    unread_ = nx::read_ini(u8_path(path), text) == nx::IniRead::Failed;
    nx::ini_merge(text, entries_);
}

bool Ini::save() {
    if (unread_) {
        std::string text;
        if (nx::read_ini(u8_path(path_), text) != nx::IniRead::Ok) return false;
        const auto since = std::move(entries_);
        entries_.clear();
        nx::ini_merge(text, entries_);
        for (const auto& [k, v] : since) set(k, v);
        unread_ = false;
    }
    std::error_code ec;
    std::filesystem::create_directories(u8_path(path_).parent_path(), ec);
    return nx::save_storage::write_whole(u8_path(path_), nx::ini_text("Project Horizons settings", entries_));
}

std::string Ini::get(const std::string& key, const std::string& fallback) const {
    for (const auto& [k, v] : entries_)
        if (k == key) return v;
    return fallback;
}

void Ini::set(const std::string& key, const std::string& value) {
    for (auto& [k, v] : entries_)
        if (k == key) {
            v = value;
            return;
        }
    entries_.emplace_back(key, value);
}

void Ini::set_changed(const std::string& key, const std::string& value, std::string& shown) {
    if (value != shown) set(key, value), shown = value;
}

}  // namespace launcher
