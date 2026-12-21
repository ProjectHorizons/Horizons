#include "model_files.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <set>

#include <nx/runtime.h>

#include "nookkit.h"
#include "ui/ui.h"

namespace nx {

namespace {

namespace fs = std::filesystem;

std::mutex g_lock;
std::set<std::string> g_changed;

struct Look {
    ModelFiles::Files files;
    std::map<std::string, fs::path> paths;
};

// Of a name several mods have, the first mod's: the one the game reads
Look look() {
    Look v;
    for (const std::string& root : romfs_mod_roots()) {
        std::error_code ec;
        for (fs::directory_iterator it(fs::u8path(root) / "Model", ec), end; !ec && it != end; it.increment(ec)) {
            const auto file = it->path().filename().u8string();
            std::string name(file.begin(), file.end());
            if (!name.ends_with(".Nin_NX_NVN.zs")) continue;  // all the game's are

            name = "Model/" + name.substr(0, name.size() - 3);
            std::error_code gone;
            const auto time = it->last_write_time(gone).time_since_epoch().count();
            if (v.paths.emplace(name, it->path()).second)
                v.files[name] = root + " " + std::to_string(static_cast<long long>(time)) + " " +
                                std::to_string(static_cast<unsigned long long>(it->file_size(gone)));
        }
    }
    return v;
}

}  // namespace

void model_files_watch() {
    static std::optional<ModelFiles> files;
    static std::set<std::string> ready, broken;
    Look now = look();
    if (!files) {
        files = ModelFiles{now.files, now.files};
        return;
    }

    const std::vector<std::string> names = files->settled(now.files);
    if (names.empty()) return;
    bool locked = false;
    for (const std::string& name : names) {
        std::string problem;
        if (const auto path = now.paths.find(name); path != now.paths.end()) {  // else taken away: the game's own shows
            std::ifstream file(path->second, std::ios::binary);
            if (!file) {  // a program still has it: looked at again next time
                files->told[name].clear();
                locked = true;
                continue;
            }
            const std::string all{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
            problem = nookkit::model_problem(all);
        }
        if (problem.empty()) {
            broken.erase(name);
            ready.insert(name);
            continue;
        }
        broken.insert(name);
        log("mods: %s changed and is %s: the models stay as they are", name.c_str(), problem.c_str());
        ui::ui_notice(name.substr(6, name.rfind('.') - 6) + " is " + problem, 5);
    }
    if (locked || !broken.empty()) return;

    rescan_mod_files();
    std::lock_guard lk(g_lock);
    g_changed.merge(ready);
    ready.clear();
}

std::vector<std::string> take_changed_models() {
    std::lock_guard lk(g_lock);
    std::vector<std::string> names(g_changed.begin(), g_changed.end());
    g_changed.clear();
    return names;
}

}  // namespace nx
