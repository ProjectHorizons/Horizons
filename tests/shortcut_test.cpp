// Which shortcuts "Add to desktop" may replace or remove (launcher/shortcut.h).
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <random>

#ifndef _WIN32
#include <unistd.h>
#endif
#ifdef __linux__
#include <sys/resource.h>

#include <csignal>
#endif

#include "shortcut.h"

namespace fs = std::filesystem;
using namespace launcher;

static int g_failed = 0;
#define CHECK(x) \
    do { \
        if (!(x)) std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x), g_failed++; \
    } while (0)

static void write(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }
static std::string read(const fs::path& p) {
    if (!fs::is_regular_file(p)) return "";  // reading a folder throws
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

static void windows_links() {
    const std::wstring exe = L"C:\\Games\\Horizons\\Project Horizons Launcher.exe";
    CHECK(is_our_shortcut({true, exe, L"", L"Project Horizons"}));
    CHECK(is_our_shortcut({true, L"D:\\old place\\Project Horizons Launcher.exe", L"", L"Project Horizons"}));  // moved
    CHECK(is_our_shortcut({true, L"c:\\games\\PROJECT HORIZONS LAUNCHER.EXE", L"", L"Project Horizons"}));
    // the player's own
    CHECK(!is_our_shortcut({true, exe, L"", L""}));
    CHECK(!is_our_shortcut({true, exe, L"", L"My island"}));
    CHECK(!is_our_shortcut({true, exe, L"", L"Project Horizons "}));
    CHECK(!is_our_shortcut({true, exe, L"", L"project horizons"}));
    CHECK(!is_our_shortcut({true, exe, L"--mine", L"Project Horizons"}));
    CHECK(!is_our_shortcut({true, exe, L" ", L"Project Horizons"}));
    CHECK(!is_our_shortcut({true, L"C:\\Games\\ACNH", L"", L"Project Horizons"}));
    CHECK(!is_our_shortcut({true, L"C:\\Games\\acnh.exe", L"", L"Project Horizons"}));
    CHECK(!is_our_shortcut({true, L"C:\\Games\\My Project Horizons Launcher.exe", L"", L"Project Horizons"}));
    CHECK(!is_our_shortcut({true, L"C:\\Project Horizons Launcher.exe\\other.exe", L"", L"Project Horizons"}));
    // not readable
    CHECK(!is_our_shortcut({}));
    CHECK(!is_our_shortcut({false, exe, L"", L"Project Horizons"}));
    CHECK(!is_our_shortcut({true, L"", L"", L"Project Horizons"}));
}

static void desktop_entries() {
    const std::string now = desktop_entry("Project Horizons", "/home/a b/x/");
    CHECK(is_our_desktop_entry(now));
    CHECK(now == "[Desktop Entry]\nType=Application\nName=Project Horizons\nComment=Animal Crossing: New Horizons, "
                 "recompiled\nExec=\"/home/a b/x/Project Horizons Launcher\"\nPath=/home/a b/x/\n"
                 "Icon=io.github.projecthorizons\nTerminal=false\nCategories=Game;\n"
                 "StartupWMClass=io.github.projecthorizons\n");
    auto with = [&](const std::string& a, const std::string& b) {
        std::string s = now;
        return s.replace(s.find(a), a.size(), b);
    };
    CHECK(!is_our_desktop_entry(""));
    CHECK(!is_our_desktop_entry("[Desktop Entry]\nName=Project Horizons\nPath="));
    CHECK(!is_our_desktop_entry(desktop_entry("My island", "/home/a b/x/")));
    CHECK(!is_our_desktop_entry(with("Exec=", "Exec=env MANGOHUD=1 ")));
    CHECK(!is_our_desktop_entry(with("Launcher\"", "Launcher\" --mine")));
    CHECK(!is_our_desktop_entry(with("Name=Project Horizons", "Name=My island")));
    CHECK(!is_our_desktop_entry(with("Exec=\"/home/a b/x/", "Exec=\"/elsewhere/")));
    CHECK(!is_our_desktop_entry(now + "Hidden=true\n"));
}

// What is replaced, kept and removed, with files: "ours" is what a file says.
static void placing(const fs::path& dir) {
    const fs::path now = dir / "now";
    auto ours = [](const fs::path& p) { return read(p) == "ours"; };
    auto make = [](const fs::path& p) { return write(p, "ours"), Placed::Made; };
    auto fail = [](const fs::path&) { return Placed::Failed; };
    CHECK(place_shortcut(now, ours, fail) == Placed::Failed && !fs::exists(now));
    CHECK(place_shortcut(now, ours, make) == Placed::Made && read(now) == "ours");
    CHECK(place_shortcut(now, ours, make) == Placed::Made && read(now) == "ours");  // ours again: replaced
    write(now, "the player's");
    CHECK(place_shortcut(now, ours, make) == Placed::Taken && read(now) == "the player's");
    fs::remove(now), fs::create_directory(now);
    CHECK(place_shortcut(now, ours, make) == Placed::Taken && fs::is_directory(now));
}

#ifndef _WIN32
// What cannot be reached is not "taken", and what is there but cannot be read stays. (Root reads everything.)
static void no_access(const fs::path& dir) {
    if (geteuid() == 0) return;
    const fs::path shut = dir / "shut", item = dir / "item";
    auto ours = [](const fs::path& p) { return std::ifstream(p).good() && read(p) == "ours"; };
    auto make = [](const fs::path& p) { return write(p, "ours"), Placed::Made; };
    for (bool holds : {false, true}) {
        fs::remove_all(shut), fs::create_directories(shut);
        if (holds) write(shut / "now", "the player's");
        fs::permissions(shut, fs::perms::none);
        CHECK(place_shortcut(shut / "now", ours, make) == Placed::Failed);
        CHECK(place_alias(shut, "/Applications/ProjectHorizons.app", dir) == Placed::Failed);
        fs::permissions(shut, fs::perms::owner_all);
        CHECK(fs::exists(shut / "now") == holds && (!holds || read(shut / "now") == "the player's"));
    }
    write(item, "ours"), fs::permissions(item, fs::perms::none);
    CHECK(place_shortcut(item, ours, make) == Placed::Taken);
    fs::permissions(item, fs::perms::owner_all);
    CHECK(read(item) == "ours");
}
#endif

#ifndef _WIN32  // symlinks need a privilege there, and only Macs have the alias
static void mac_aliases(const fs::path& home) {
    const fs::path desk = home / "Desktop", now = desk / "Project Horizons";
    const fs::path app = "/Applications/ProjectHorizons.app", own = home / "Applications" / "ProjectHorizons.app";
    auto clear = [&] { fs::remove_all(desk), fs::create_directories(desk); };
    fs::create_directories(home / "code" / "Horizons");
    // nothing there, then ours to either place (neither app has to exist), then again
    clear();
    CHECK(place_alias(desk, app, home) == Placed::Made && fs::read_symlink(now) == app);
    CHECK(place_alias(desk, own, home) == Placed::Made && fs::read_symlink(now) == own);
    CHECK(place_alias(desk, app, home) == Placed::Made && fs::read_symlink(now) == app);
    // the player's link, folder and file under that name: kept
    clear(), fs::create_symlink(home / "code" / "Horizons", now);
    CHECK(place_alias(desk, app, home) == Placed::Taken && fs::read_symlink(now) == home / "code" / "Horizons");
    clear(), fs::create_directory(now);
    CHECK(place_alias(desk, app, home) == Placed::Taken && fs::is_directory(now));
    clear(), write(now, "notes");
    CHECK(place_alias(desk, app, home) == Placed::Taken && read(now) == "notes");
    // almost ours: another user's copy, into the app, a relative link
    for (const char* to : {"/Users/other/Applications/ProjectHorizons.app", "/Applications/ProjectHorizons.app/Contents",
                           "/Applications/ProjectHorizons.app/", "../Applications/ProjectHorizons.app"}) {
        clear(), fs::create_symlink(to, now);
        CHECK(place_alias(desk, app, home) == Placed::Taken && fs::read_symlink(now) == fs::path(to));
    }
    // no desktop folder: not made, and said so
    fs::remove_all(desk);
    CHECK(place_alias(desk, app, home) == Placed::Failed);
}
#endif

#ifdef __linux__
static void publishing(const fs::path& dir) {
    fs::create_directories(dir);
    const fs::path to = dir / "app.desktop";
    const std::string now = desktop_entry("Project Horizons", "/opt/horizons/");
    const std::string old = desktop_entry("Project Horizons", "/opt/old/");
    auto ours = [](const fs::path& p) { return fs::is_regular_file(fs::symlink_status(p)) && is_our_desktop_entry(read(p)); };
    auto make = [&](const fs::path& p) { return publish_file(p, now, ours); };
    auto files = [&] { return std::distance(fs::directory_iterator(dir), fs::directory_iterator()); };
    // The disk fills up after 40 bytes (a limit on a file's size gives the same short write, then an error): nothing
    // is left to be taken for another's, and the next try makes it. What was there before is whole.
    std::signal(SIGXFSZ, SIG_IGN);
    rlimit was{};
    getrlimit(RLIMIT_FSIZE, &was);
    auto full = [&](bool on) {
        rlimit l = was;
        if (on) l.rlim_cur = 40;
        setrlimit(RLIMIT_FSIZE, &l);
    };
    full(true);
    const Placed first = place_shortcut(to, ours, make);
    full(false);
    CHECK(first == Placed::Failed && files() == 0);
    CHECK(place_shortcut(to, ours, make) == Placed::Made && read(to) == now && files() == 1);
    CHECK((fs::status(to).permissions() & fs::perms::mask) == fs::perms(0755));
    write(to, old);
    full(true);
    const Placed over = place_shortcut(to, ours, make);
    full(false);
    CHECK(over == Placed::Failed && read(to) == old && files() == 1);
    CHECK(place_shortcut(to, ours, make) == Placed::Made && read(to) == now && files() == 1);
    // Another's, there only by the time the new file is ready: changed, put there, or a symlink
    int asked = 0;
    auto changes = [&](const fs::path& p) {
        if (asked++ == 1) write(p, "the player's");
        return ours(p);
    };
    CHECK(place_shortcut(to, changes, [&](const fs::path& p) { return publish_file(p, now, changes); }) == Placed::Taken);
    CHECK(asked == 2 && read(to) == "the player's" && files() == 1);
    fs::remove(to);
    auto appears = [&](const fs::path& p) {
        write(p, "the player's");
        return publish_file(p, now, ours);
    };
    CHECK(place_shortcut(to, ours, appears) == Placed::Taken && read(to) == "the player's" && files() == 1);
    write(dir / "new", now);
    CHECK(!rename_new((dir / "new").c_str(), to.c_str()) && errno == EEXIST && read(to) == "the player's");
    CHECK(read(dir / "new") == now);
    fs::remove(to), fs::create_symlink(dir / "new", to);
    CHECK(publish_file(to, now, ours) == Placed::Taken && fs::is_symlink(to) && files() == 2);
    CHECK(publish_file(dir / "missing" / "x", now, ours) == Placed::Failed);
}
#endif

int main() {
    const fs::path tmp = fs::temp_directory_path() / ("shortcut_test-" + std::to_string(std::random_device{}()));
    fs::create_directories(tmp / "place");
    windows_links();
    desktop_entries();
    placing(tmp / "place");
#ifndef _WIN32
    mac_aliases(tmp / "home");
    no_access(tmp / "place");
#endif
#ifdef __linux__
    publishing(tmp / "publish");
#endif
    fs::remove_all(tmp);
    if (!g_failed) std::puts("shortcut: ok");
    return g_failed ? 1 : 0;
}
