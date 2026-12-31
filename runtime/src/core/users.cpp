#include "core/users.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <utility>

#include <nx/runtime.h>

#include "platform/platform.h"
#include "saves/save_storage.h"
#include "saves/save_unlink.h"
#include "util/files.h"

namespace nx {

namespace {

// The user every earlier version had (kept so existing saves load unchanged).
constexpr uint64_t kFirstLo = 0x0000000000000001ull, kFirstHi = 0x4E58485553455231ull;

std::mutex g_users_mtx;
std::vector<UserInfo> g_users;
bool g_loaded = false;
UserInfo g_last;
bool g_have_last = false;
UserInfo g_representative;  // the user of the island's first resident, when there is one
std::vector<save_unlink::Resident> g_island;

std::filesystem::path users_path() { return u8_path(plat::data_root()) / "users.txt"; }
std::filesystem::path next_path() { return u8_path(plat::data_root()) / "user" / "next_user.txt"; }

std::string hex_uid(uint64_t lo, uint64_t hi) {
    char b[40];
    std::snprintf(b, sizeof b, "%016llx%016llx", (unsigned long long)hi, (unsigned long long)lo);
    return b;
}

void save_locked() {
    std::string text;
    for (auto& u : g_users) text += hex_uid(u.lo, u.hi) + ' ' + u.nickname + '\n';
    std::string why;
    if (!save_storage::write_whole(users_path(), text, &why)) log("users: %s", why.c_str());
}

// The first user's nickname: NX_USER_NAME, else the host account's name, else "Player" (at most 10 characters,
// what the console allows).
std::string default_user_name() {
    const char* n = std::getenv("NX_USER_NAME");
    if (!n || !*n) n = std::getenv("USER");
    if (!n || !*n) n = std::getenv("USERNAME");
    std::string s = n && *n ? n : "Player";
    if (s.size() > 10) s.resize(10);
    return s;
}

// Whether a resident of any island (the one in play, or a save profile's) belongs to the user.
bool owns_a_resident(const UserInfo& u, const std::vector<save_unlink::Resident>& island) {
    static const std::vector<save_unlink::Resident> others = [] {
        std::vector<save_unlink::Resident> all;
        std::error_code ec;
        for (const auto& p : std::filesystem::directory_iterator(save_storage::user_dir(plat::data_root()) / "profiles", ec))
            if (p.is_directory(ec))
                for (auto& r : save_unlink::residents(save_storage::path_utf8(p.path() / "device_save"))) all.push_back(r);
        return all;
    }();
    auto mine = [&](const save_unlink::Resident& r) { return r.lo == u.lo && r.hi == u.hi; };
    return std::any_of(island.begin(), island.end(), mine) || std::any_of(others.begin(), others.end(), mine);
}

// A user for each resident of the island in play, with the resident's own account Uid: the game then finds each
// resident linked already, instead of offering them as residents of users no longer on the system (a save brought over
// from a console or an emulator). A resident's user takes its name. With 8 users, users that own no resident on any
// island make room, the last ones first; the new users go in their places in the island's order.
void adopt_residents_locked(const std::vector<save_unlink::Resident>& island, bool& changed) {
    std::vector<const save_unlink::Resident*> missing;
    for (const auto& r : island) {
        auto u = std::find_if(g_users.begin(), g_users.end(), [&](const UserInfo& x) { return x.lo == r.lo && x.hi == r.hi; });
        if (u == g_users.end()) {
            missing.push_back(&r);
        } else if (!r.name.empty() && u->nickname != r.name) {
            log("users: %s renamed %s -> %s (its resident)", hex_uid(u->lo, u->hi).c_str(), u->nickname.c_str(),
                r.name.c_str());
            u->nickname = r.name;
            changed = true;
        }
    }
    // The user picked for the next start may be there to start a new resident; on a full island it can't be.
    std::string next;
    if (island.size() < kMaxUsers) std::ifstream(next_path()) >> next;
    std::vector<size_t> freed;
    for (size_t k = g_users.size(); k-- > 0 && g_users.size() + missing.size() - freed.size() > kMaxUsers;)
        if (hex_uid(g_users[k].lo, g_users[k].hi) != next && !owns_a_resident(g_users[k], island)) freed.push_back(k);
    std::sort(freed.begin(), freed.end());
    size_t m = 0;
    auto user_of = [](const save_unlink::Resident& r) { return UserInfo{r.lo, r.hi, r.name.empty() ? "Resident" : r.name}; };
    for (size_t k : freed) {
        log("users: %s %s replaced by resident %s", hex_uid(g_users[k].lo, g_users[k].hi).c_str(),
            g_users[k].nickname.c_str(), missing[m]->name.c_str());
        g_users[k] = user_of(*missing[m++]);
        changed = true;
    }
    for (; m < missing.size() && g_users.size() < kMaxUsers; m++) {
        g_users.push_back(user_of(*missing[m]));
        log("users: added resident %s", missing[m]->name.c_str());
        changed = true;
    }
    if (m < missing.size()) log("users: no room for %zu resident(s): every user owns one", missing.size() - m);
}

void load_locked() {
    if (g_loaded) return;
    g_loaded = true;
    std::ifstream f(users_path());
    std::string line;
    while (f && std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() < 33 || line[32] != ' ') continue;
        UserInfo u;
        try {
            u.hi = std::stoull(line.substr(0, 16), nullptr, 16);
            u.lo = std::stoull(line.substr(16, 16), nullptr, 16);
        } catch (...) {
            continue;
        }
        u.nickname = line.substr(33);
        if (u.nickname.size() > 31) u.nickname.resize(31);
        if (u.valid() && g_users.size() < kMaxUsers) g_users.push_back(u);
    }
    f.close();  // Windows won't rename the new users.txt over an open one
    const auto island = save_unlink::residents(save_storage::path_utf8(save_storage::device_dir(plat::data_root())));
    bool changed = false;
    if (g_users.empty() && island.empty()) {
        g_users.push_back({kFirstLo, kFirstHi, default_user_name()});
        changed = true;
        log("users: created %s/users.txt with the first user", plat::data_root().c_str());
    }
    adopt_residents_locked(island, changed);
    if (changed) save_locked();
    if (!island.empty()) g_representative = {island[0].lo, island[0].hi, island[0].name};
    g_island = island;
    for (auto& u : g_users) log("users: %s %s", hex_uid(u.lo, u.hi).c_str(), u.nickname.c_str());
}

}  // namespace

std::vector<UserInfo> users_all() {
    std::lock_guard lk(g_users_mtx);
    load_locked();
    return g_users;
}

bool user_find(uint64_t lo, uint64_t hi, UserInfo* out) {
    for (auto& u : users_all())
        if (u.lo == lo && u.hi == hi) {
            if (out) *out = u;
            return true;
        }
    return false;
}

UserInfo user_create() {
    std::lock_guard lk(g_users_mtx);
    load_locked();
    if (g_users.size() >= kMaxUsers) return {};
    uint64_t next_lo = 0;
    for (auto& u : g_users) next_lo = std::max(next_lo, u.lo);
    UserInfo n;
    n.lo = next_lo + 1;
    n.hi = kFirstHi;
    for (size_t k = g_users.size() + 1;; k++) {
        std::string name = "Player " + std::to_string(k);
        bool used = false;
        for (auto& u : g_users) used |= u.nickname == name;
        if (!used) {
            n.nickname = name;
            break;
        }
    }
    g_users.push_back(n);
    save_locked();
    log("users: created user %s %s", hex_uid(n.lo, n.hi).c_str(), n.nickname.c_str());
    return n;
}

namespace {
}  // namespace

UserInfo user_boot() {
    auto all = users_all();
    if (const char* e = std::getenv("NX_USER")) {
        int n = std::atoi(e);
        if (n >= 1 && size_t(n) <= all.size()) return all[size_t(n) - 1];
    }
    std::ifstream f(next_path());
    std::string uid;
    if (f >> uid)
        for (auto& u : all)
            if (hex_uid(u.lo, u.hi) == uid) return u;
    // The island's representative, unless the first user plays a resident of its own there already.
    UserInfo rep;
    {
        std::lock_guard lk(g_users_mtx);
        rep = g_representative;
        for (auto& r : g_island)
            if (r.lo == all.front().lo && r.hi == all.front().hi) rep = {};
    }
    if (rep.valid() && user_find(rep.lo, rep.hi, &rep)) return rep;
    return all.front();
}

void user_set_next(uint64_t lo, uint64_t hi) {
    std::error_code ec;
    std::filesystem::create_directories(next_path().parent_path(), ec);
    std::ofstream(next_path(), std::ios::trunc) << hex_uid(lo, hi) << '\n';
}

void user_opened(uint64_t lo, uint64_t hi) {
    UserInfo u;
    if (!user_find(lo, hi, &u)) return;
    std::lock_guard lk(g_users_mtx);
    g_last = u;
    g_have_last = true;
}

namespace {
std::mutex g_switch_mtx;
UserInfo g_switch;
}  // namespace

void user_request_switch(uint64_t lo, uint64_t hi) {
    UserInfo u;
    if (!user_find(lo, hi, &u)) return;
    std::lock_guard lk(g_switch_mtx);
    g_switch = u;
}

bool user_switch_pending() {
    std::lock_guard lk(g_switch_mtx);
    return g_switch.valid();
}

bool user_take_switch(UserInfo* out) {
    std::lock_guard lk(g_switch_mtx);
    if (!g_switch.valid()) return false;
    *out = std::exchange(g_switch, {});
    return true;
}

UserInfo user_last_opened() {
    {
        std::lock_guard lk(g_users_mtx);
        if (g_have_last) return g_last;
    }
    return user_boot();
}

std::string user_save_dir(uint64_t lo, uint64_t hi) {
    if (lo == kFirstLo && hi == kFirstHi) return "save";
    return "save_" + hex_uid(lo, hi);
}

}  // namespace nx
