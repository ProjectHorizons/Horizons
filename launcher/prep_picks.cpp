#include "prep_picks.h"

namespace launcher {

namespace {

const std::string kKey = "prepare.pending.";

// One key per path (a path may hold any separator), an empty one after the last.
void put(Ini& ini, const std::string& name, const std::vector<std::string>& paths) {
    size_t n = 0;
    for (const std::string& p : paths) ini.set(kKey + name + std::to_string(n++), p);
    if (!ini.get(kKey + name + std::to_string(n)).empty()) ini.set(kKey + name + std::to_string(n), "");
}

std::vector<std::string> take(const Ini& ini, const std::string& name) {
    std::vector<std::string> paths;
    for (std::string p; !(p = ini.get(kKey + name + std::to_string(paths.size()))).empty();) paths.push_back(p);
    return paths;
}

}  // namespace

void save_picks(Ini& ini, const PrepPicks& p) {
    put(ini, "input", p.inputs);
    put(ini, "dlc", p.dlc);
    ini.set(kKey + "out", p.out);
    ini.set(kKey + "prod_keys", p.prod_keys);
    ini.set(kKey + "title_keys", p.title_keys);
    ini.set(kKey + "in_place", p.in_place ? "1" : "0");
}

bool load_picks(const Ini& ini, PrepPicks& p) {
    const std::vector<std::string> inputs = take(ini, "input");
    if (inputs.empty()) return false;
    p.inputs = inputs;
    p.dlc = take(ini, "dlc");
    p.out = ini.get(kKey + "out");
    p.prod_keys = ini.get(kKey + "prod_keys"), p.title_keys = ini.get(kKey + "title_keys");
    p.in_place = ini.get(kKey + "in_place") == "1";
    return true;
}

void clear_picks(Ini& ini) { put(ini, "input", {}); }

}  // namespace launcher
