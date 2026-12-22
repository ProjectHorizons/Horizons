#include "model_files.h"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <set>

#include <nx/runtime.h>

#include "nookkit.h"

namespace nx {

namespace ui {
void ui_notice(const std::string& text, float seconds);  // ui.h, which needs Vulkan's headers: a test has this file
}

namespace {

namespace fs = std::filesystem;

std::mutex g_lock;
std::set<std::string> g_changed;
std::atomic<bool> g_whole = true;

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
            if (!name.ends_with(".Nin_NX_NVN.zs") || name[0] == '.') continue;  // all the game's are; "._X": macOS's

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
    static std::set<std::string> ready;
    static std::map<std::string, std::string> broken;  // and why
    Look now = look();
    if (!files) {
        files = ModelFiles{now.files, now.files};
        return;
    }

    const bool writing = now.files != files->last;
    const std::vector<std::string> names = files->settled(now.files);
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
        broken[name] = problem;
        log("mods: %s changed and is %s: the models stay as they are", name.c_str(), problem.c_str());
    }
    g_whole = !writing && !locked && broken.empty();
    if (names.empty()) return;
    if (!broken.empty())
        ui::ui_notice(model_title(broken.begin()->first) + " is " + broken.begin()->second + ": no changed model shows until it is", 5);
    if (!g_whole) return;

    rescan_mod_files();
    std::lock_guard lk(g_lock);
    g_changed.merge(ready);
    ready.clear();
}

bool model_files_whole() { return g_whole; }

std::vector<std::string> take_changed_models() {
    std::lock_guard lk(g_lock);
    std::vector<std::string> names(g_changed.begin(), g_changed.end());
    g_changed.clear();
    return names;
}

}  // namespace nx
