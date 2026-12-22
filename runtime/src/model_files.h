// The mods' model files (romfs/Model) that change while the game runs, with mods.reload: what acnh/model_reload.cpp
// shows without a restart.
#pragma once

#include <map>
#include <string>
#include <vector>

namespace nx {

// What the mods have, against what the game was last told
struct ModelFiles {
    using Files = std::map<std::string, std::string>;  // "Model/X.Nin_NX_NVN" -> what changes with the file
    Files told, last;

    // The names added, changed or taken away, once two looks are the same: an editor may write several, or one in parts
    std::vector<std::string> settled(Files now) {
        std::vector<std::string> names;
        if (now != last) {
            last = std::move(now);
            return names;
        }
        for (const auto& [name, stamp] : now)
            if (const auto it = told.find(name); it == told.end() || it->second != stamp) names.push_back(name);
        for (const auto& [name, stamp] : told)
            if (!now.count(name)) names.push_back(name);
        told = std::move(now);
        return names;
    }
};

inline std::string model_title(const std::string& name) { return name.substr(6, name.rfind('.') - 6); }  // "X"

// mods.cpp's watch thread: first as it starts, then each time it looks
void model_files_watch();

// The names that changed since the last call. None while one of the mods' changed files is broken
std::vector<std::string> take_changed_models();

// Whether none of them is broken or being written now: models that are loaded again are all read from the files as
// they are, and the game crashes on one cut short
bool model_files_whole();

// hle_fs.cpp: looks again at which files the mods have
void rescan_mod_files();

}  // namespace nx
