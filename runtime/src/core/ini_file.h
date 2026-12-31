// The settings files (config.cpp, the launcher's Ini, mod_manager.cpp): reading one, its settings, and its text again.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#include "core/ini_key.h"
#include "util/files.h"
#include "util/text.h"

namespace nx {

// One that is there but can't be read isn't an empty one: writing that back would lose the player's other settings.
enum class IniRead { Ok, Missing, Failed };

// The whole file, with lines of any length (up to 64 MiB: no settings file is that long). `text` is "" unless Ok. From
// one handle to its end, and not by a size asked for before: another program may replace the file meanwhile (by a
// rename, as all of these do), and the size of the old one would cut the new one.
inline IniRead read_ini(const std::filesystem::path& path, std::string& text) {
    namespace fs = std::filesystem;
    constexpr size_t kMost = size_t(64) << 20;
    text.clear();
    std::error_code ec;
    const fs::file_status st = fs::status(path, ec);
    if (st.type() == fs::file_type::not_found) return IniRead::Missing;
    if (ec || !fs::is_regular_file(st)) return IniRead::Failed;  // nor a pipe, which could be waited on for ever
    const File f = open_file(path, "rb");
    if (!f) return IniRead::Failed;
    char buf[4096];
    size_t n;
    while (text.size() <= kMost && (n = std::fread(buf, 1, sizeof buf, f.get())) > 0) text.append(buf, n);
    const bool ok = !std::ferror(f.get()) && text.size() <= kMost;
    if (!ok) text.clear();
    return ok ? IniRead::Ok : IniRead::Failed;
}

// Adds `text`'s settings, by their full keys and in its order, to `entries` (a vector of {key, value}), or changes them
// there: the last one of a key counts.
template <class Entries>
void ini_merge(const std::string& text, Entries& entries) {
    std::istringstream f(text);
    std::string section, line;
    while (std::getline(f, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        if (line.front() == '[' && line.back() == ']') {
            section = trim(line.substr(1, line.size() - 2));
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        bool legacy = false;
        const std::string k = ini_full_key(section, trim(line.substr(0, eq)), &legacy);
        std::string v = trim(line.substr(eq + 1));
        bool there = false;
        for (auto& [key, value] : entries)
            if (key == k) {
                if (!legacy) value = v;
                there = true;
                break;
            }
        if (!there) entries.push_back({k, v});
    }
}

// The file's text: `entries` grouped by section, the sections in first-seen order, under the comment `title`.
template <class Entries>
std::string ini_text(const char* title, const Entries& entries) {
    std::vector<std::string> sections;
    for (const auto& [key, value] : entries) {
        const std::string s = key.substr(0, key.find('.'));
        if (std::find(sections.begin(), sections.end(), s) == sections.end()) sections.push_back(s);
    }
    std::string text = std::string("# ") + title + "\n";
    for (const std::string& s : sections) {
        text += "\n[" + s + "]\n";
        for (const auto& [key, value] : entries)
            if (key.compare(0, s.size() + 1, s + ".") == 0) text += key.substr(s.size() + 1) + " = " + value + "\n";
    }
    return text;
}

}  // namespace nx
