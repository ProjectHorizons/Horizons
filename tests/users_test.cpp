// The players (runtime/src/users.cpp): the one a start boots into, as the settings screen's Players section picks it,
// and the users made for the island's residents. users.cpp reads its list once per process, so each case runs in a
// child process of its own, in a folder of its own.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "save_unlink.h"
#include "users.h"

namespace fs = std::filesystem;
using nx::save_unlink::Resident;

static fs::path g_root;
static std::map<std::string, std::vector<Resident>> g_islands;  // by device_save folder, relative to the data root

namespace nx {
void log(const char*, ...) {}
namespace plat {
std::string data_root() { return g_root.string(); }
}  // namespace plat
namespace save_unlink {
std::vector<Resident> residents(const std::string& device_save) {
    auto it = g_islands.find(fs::relative(fs::u8path(device_save), g_root).generic_string());
    return it == g_islands.end() ? std::vector<Resident>{} : it->second;
}
}  // namespace save_unlink
}  // namespace nx

static int failures = 0;
#define CHECK(c) ((c) ? void() : void((std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), failures++)))

static bool same(const nx::UserInfo& a, const nx::UserInfo& b) { return a.lo == b.lo && a.hi == b.hi; }
static bool same(const nx::UserInfo& a, const Resident& r) { return a.lo == r.lo && a.hi == r.hi; }

constexpr uint64_t kHi = 0x1234;
static Resident res(uint64_t lo, const char* name) { return {lo, kHi, name}; }
static std::string hex(uint64_t lo) {
    char b[40];
    std::snprintf(b, sizeof b, "%016llx%016llx", (unsigned long long)kHi, (unsigned long long)lo);
    return b;
}
// users.txt with users lo = 1..n, "Player <lo>".
static void write_users(int n) {
    std::ofstream f(g_root / "users.txt");
    for (int k = 1; k <= n; k++) f << hex(uint64_t(k)) << " Player " << k << "\n";
}
static void island(const std::string& dir, std::vector<Resident> r) {
    fs::create_directories(g_root / dir);
    g_islands[dir] = std::move(r);
}

static void basics() {
    const fs::path next = g_root / "user" / "next_user.txt";
    const nx::UserInfo first = nx::users_all().at(0);
    CHECK(nx::users_all().size() == 1 && same(nx::user_boot(), first));
    const nx::UserInfo second = nx::user_create();
    CHECK(second.valid() && !same(second, first) && same(nx::user_boot(), first));  // added, not picked

    nx::user_set_next(second.lo, second.hi);
    CHECK(fs::exists(next) && same(nx::user_boot(), second));
    CHECK(same(nx::user_last_opened(), second));  // nothing opened yet: the boot user
    nx::user_opened(first.lo, first.hi);          // who plays now stays, the next start changes
    CHECK(same(nx::user_last_opened(), first) && same(nx::user_boot(), second));

    std::ofstream(next, std::ios::trunc) << "00000000000000000000000000000099\n";  // a user no longer there
    CHECK(same(nx::user_boot(), first));
    std::ofstream(next, std::ios::trunc) << "";
    CHECK(same(nx::user_boot(), first));

    nx::user_set_next(second.lo, second.hi);
#if defined(_WIN32)
    _putenv_s("NX_USER", "1");
#else
    setenv("NX_USER", "1", 1);
#endif
    CHECK(same(nx::user_boot(), first));  // the environment wins
}

static void first_run_takes_residents() {
    island("user/device_save", {res(0xa, "Non"), res(0xb, "Jun")});
    const auto all = nx::users_all();
    CHECK(all.size() == 2 && same(all[0], res(0xa, "")) && same(all[1], res(0xb, "")));
    CHECK(all.size() == 2 && all[0].nickname == "Non" && all[1].nickname == "Jun");
    CHECK(same(nx::user_boot(), res(0xa, "")));
}

static void renames_owner() {
    std::ofstream(g_root / "users.txt") << hex(0xa) << " Old\n";
    island("user/device_save", {res(0xa, "Non")});
    const auto all = nx::users_all();
    CHECK(all.size() == 1 && all[0].nickname == "Non");
}

static void adds_missing() {
    write_users(1);
    island("user/device_save", {res(0xa, "Non"), res(0xb, "Jun")});
    const auto all = nx::users_all();
    CHECK(all.size() == 3 && all[0].lo == 1 && same(all[1], res(0xa, "")) && same(all[2], res(0xb, "")));
    CHECK(same(nx::user_boot(), res(0xa, "")));  // nothing picked: the representative
    std::stringstream saved;
    saved << std::ifstream(g_root / "users.txt").rdbuf();
    CHECK(saved.str().find(hex(0xb) + " Jun\n") != std::string::npos);
}

static void replaces_unowned_when_full() {
    write_users(8);
    std::vector<Resident> r;
    for (int k = 0; k < 8; k++) r.push_back(res(0xa + k, "R"));
    island("user/device_save", r);
    fs::create_directories(g_root / "user");
    std::ofstream(g_root / "user" / "next_user.txt") << hex(2) << "\n";  // Player 2, replaced
    const auto all = nx::users_all();
    CHECK(all.size() == 8);
    for (size_t k = 0; k < all.size() && k < 8; k++) CHECK(same(all[k], r[k]));
    CHECK(same(nx::user_boot(), r[0]));
}

static void keeps_owner_elsewhere() {
    write_users(8);
    island("user/profiles/p/device_save", {res(8, "Mine")});  // Player 8 plays on another island
    island("user/device_save", {res(0xa, "Non")});
    const auto all = nx::users_all();
    CHECK(all.size() == 8 && same(all[6], res(0xa, "")) && all[7].lo == 8);
}

static void keeps_next_user_on_a_partial_island() {
    write_users(8);
    island("user/device_save", {res(0xa, "Non")});
    fs::create_directories(g_root / "user");
    std::ofstream(g_root / "user" / "next_user.txt") << hex(8) << "\n";  // picked: maybe for a new resident
    const auto all = nx::users_all();
    CHECK(all.size() == 8 && all[7].lo == 8 && same(all[6], res(0xa, "")));
    CHECK(nx::user_boot().lo == 8);
}

static void keeps_first_user_owning_a_resident() {
    write_users(1);
    island("user/device_save", {res(0xa, "Non"), res(1, "Mine")});  // user 1 linked a later resident in game
    const auto all = nx::users_all();
    CHECK(all.size() == 2 && all[0].nickname == "Mine");
    CHECK(nx::user_boot().lo == 1);
}

static void none_replaceable() {
    write_users(8);
    std::vector<Resident> mine;
    for (int k = 1; k <= 8; k++) mine.push_back(res(uint64_t(k), "Mine"));
    island("user/profiles/p/device_save", mine);
    island("user/device_save", {res(0xa, "Non")});
    const auto all = nx::users_all();
    CHECK(all.size() == 8);
    for (size_t k = 0; k < all.size(); k++) CHECK(all[k].lo == k + 1);
}

int main(int argc, char** argv) {
    struct Case {
        const char* name;
        void (*run)();
    };
    static const Case cases[] = {{"basics", basics},
                                 {"first_run_takes_residents", first_run_takes_residents},
                                 {"renames_owner", renames_owner},
                                 {"adds_missing", adds_missing},
                                 {"replaces_unowned_when_full", replaces_unowned_when_full},
                                 {"keeps_owner_elsewhere", keeps_owner_elsewhere},
                                 {"keeps_next_user_on_a_partial_island", keeps_next_user_on_a_partial_island},
                                 {"keeps_first_user_owning_a_resident", keeps_first_user_owning_a_resident},
                                 {"none_replaceable", none_replaceable}};
    if (argc > 1) {
        for (const Case& c : cases)
            if (std::strcmp(argv[1], c.name) == 0) {
                g_root = fs::temp_directory_path() / (std::string("nx_users_test_") + c.name);
                fs::remove_all(g_root);
                fs::create_directories(g_root);
                c.run();
                fs::remove_all(g_root);
                return failures ? 1 : 0;
            }
        std::printf("no case %s\n", argv[1]);
        return 1;
    }
    int failed = 0;
    for (const Case& c : cases) {
        std::string cmd = "\"" + std::string(argv[0]) + "\" " + c.name;
#if defined(_WIN32)
        cmd = "\"" + cmd + "\"";  // cmd.exe drops the outer quotes
#endif
        if (std::system(cmd.c_str()) != 0) std::printf("case %s failed\n", c.name), failed++;
    }
    if (failed) std::printf("%d case(s) failed\n", failed);
    return failed ? 1 : 0;
}
