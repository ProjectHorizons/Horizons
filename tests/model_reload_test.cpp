// Models of mods that change while the game runs: when a change is told, which files the game can load, and what holds
// each model (runtime/src/model_files.h, nookkit::model_problem, acnh/model_reload.h)
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <zstd.h>

#include "model_files.h"
#include "model_reload.h"
#include "nookkit.h"

namespace nx {
void log(const char*, ...) {}
// The glue's (nookkit_install) dependencies, unused here
std::string read_game_file(const std::string&) { return {}; }
void add_virtual_file(const std::string&, std::string) {}
static std::filesystem::path g_mod = std::filesystem::temp_directory_path() / "model_reload_test";
std::vector<std::string> romfs_mod_roots() { return {g_mod.string()}; }
static int g_rescans;
void rescan_mod_files() { g_rescans++; }
namespace ui {
static std::string g_notice;
void ui_notice(const std::string& text, float) { g_notice = text; }
}  // namespace ui
}  // namespace nx

using namespace nx;

static int failures = 0;
#define CHECK(c)                                                         \
    do {                                                                 \
        if (!(c)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), failures++; \
    } while (0)

static void put(std::string& d, size_t at, uint32_t v) { std::memcpy(&d[at], &v, 4); }

static std::string packed(const std::string& d) {
    std::string out(ZSTD_compressBound(d.size()), '\0');
    out.resize(ZSTD_compress(out.data(), out.size(), d.data(), d.size(), 3));
    return out;
}

// A SARC with one file, output.bfres: a header, 0x40 bytes and a relocation table
static std::string archive() {
    std::string fres(0x80, '\x01');
    fres.replace(0, 8, "FRES    ");
    put(fres, 0x18, 0x60);
    put(fres, 0x1C, uint32_t(fres.size()));
    fres.replace(0x60, 4, "_RLT");

    std::string d(0x40, '\0');
    d.replace(0, 4, "SARC");
    d[4] = 0x14, d[6] = char(0xFF), d[7] = char(0xFE);
    put(d, 0x8, uint32_t(d.size() + fres.size()));
    put(d, 0xC, uint32_t(d.size()));
    d.replace(0x14, 4, "SFAT");
    d[0x18] = 0xC, d[0x1A] = 1;
    put(d, 0x20 + 0xC, uint32_t(fres.size()));  // its node's end; a file without a name
    d.replace(0x30, 4, "SFNT");
    return d + fres;
}

static void files() {
    const std::string good = archive();
    CHECK(nookkit::model_problem(packed(good)).empty());

    const std::string zs = packed(good);
    CHECK(!nookkit::model_problem("").empty());
    CHECK(!nookkit::model_problem(zs.substr(0, zs.size() / 2)).empty());
    CHECK(!nookkit::model_problem(std::string(200, 'x')).empty());
    CHECK(!nookkit::model_problem(packed(std::string(200, 'x'))).empty());
    CHECK(!nookkit::model_problem(packed(good.substr(0, good.size() - 0x10))).empty());

    // A tool may leave room after the model
    std::string padded = good + std::string(0x40, '\0');
    put(padded, 0x8, uint32_t(padded.size()));
    put(padded, 0x20 + 0xC, 0x80 + 0x40);
    CHECK(nookkit::model_problem(packed(padded)).empty());

    // The archive is whole and the model in it is not
    std::string bad = good;
    put(bad, 0x40 + 0x1C, 0x1000);
    CHECK(!nookkit::model_problem(packed(bad)).empty());
    bad = good;
    put(bad, 0x40 + 0x18, 0xFFFFFFF0);
    CHECK(!nookkit::model_problem(packed(bad)).empty());
    bad = good;
    bad.replace(0x40 + 0x60, 4, 4, '\0');  // its end was never written
    CHECK(!nookkit::model_problem(packed(bad)).empty());
}

static void changes() {
    using Names = std::vector<std::string>;
    ModelFiles f{{{"a", "1"}, {"b", "1"}}, {{"a", "1"}, {"b", "1"}}};
    CHECK(f.settled({{"a", "1"}, {"b", "1"}}).empty());
    CHECK(f.settled({{"a", "2"}, {"b", "1"}}).empty());  // being written
    CHECK(f.settled({{"a", "3"}, {"b", "1"}}).empty());
    CHECK((f.settled({{"a", "3"}, {"b", "1"}}) == Names{"a"}));
    CHECK(f.settled({{"a", "3"}, {"b", "1"}}).empty());  // once
    CHECK(f.settled({{"a", "3"}, {"c", "1"}}).empty());
    CHECK((f.settled({{"a", "3"}, {"c", "1"}}) == Names{"c", "b"}));  // added, taken away
    f.told["a"].clear();  // it could not be read
    CHECK((f.settled({{"a", "3"}, {"c", "1"}}) == Names{"a"}));
}

// The watcher itself, on a mod's folder
static void watched() {
    namespace fs = std::filesystem;
    using Names = std::vector<std::string>;
    fs::remove_all(g_mod);
    fs::create_directories(g_mod / "Model");
    const std::string good = packed(archive()), bad = good.substr(0, good.size() / 2);
    int saves = 0;
    auto path = [](const char* name) { return g_mod / "Model" / (std::string(name) + ".Nin_NX_NVN.zs"); };
    auto save = [&](const char* name, const std::string& file) {
        std::ofstream(path(name), std::ios::binary) << file;
        fs::last_write_time(path(name), fs::file_time_type::clock::now() + std::chrono::seconds(++saves));
    };
    auto look = [] {
        model_files_watch();
        CHECK(!model_files_whole() && take_changed_models().empty());  // it may be half written
        model_files_watch();
    };
    model_files_watch();

    save("A", good);
    look();
    CHECK(model_files_whole() && take_changed_models() == Names{"Model/A.Nin_NX_NVN"} && g_rescans == 1);

    // One that is broken holds the good ones, also those told before it, and the screen says which with each save
    save("B", bad);
    look();
    CHECK(!model_files_whole() && ui::g_notice.starts_with("B is "));
    ui::g_notice.clear();
    save("A", good);
    look();
    CHECK(!model_files_whole() && take_changed_models().empty() && ui::g_notice.starts_with("B is ") && g_rescans == 1);
    save("B", good);
    look();
    CHECK(model_files_whole() && (take_changed_models() == Names{"Model/A.Nin_NX_NVN", "Model/B.Nin_NX_NVN"}));

    save("B", bad);
    look();
    fs::remove(path("B"));
    look();
    CHECK(model_files_whole() && take_changed_models() == Names{"Model/B.Nin_NX_NVN"});

    save("._A", bad);  // macOS's, beside a file it copied
    model_files_watch();
    model_files_watch();
    CHECK(model_files_whole() && take_changed_models().empty());
    fs::remove_all(g_mod);
}

static void holders() {
    using namespace model_reload;
    auto of = [](const char* name) { return holders_of("Model/" + std::string(name) + ".Nin_NX_NVN"); };
    CHECK(of("FtrMokugyo") == kFurniture && of("RugSquareWoodS00") == kFurniture);
    CHECK(of("NpcNmlCat13") == kVillagers && of("NpcNmlHelperBoneCat") == kVillagers);
    CHECK(of("NpcNmlTopsCatTshirtsL") == kTops && of("PlayerTopsTopOuterL") == kTops && of("TopsTexTopOuterLTree0") == kTops);
    CHECK(of("CapHatCasquette4") == kCap && of("PlayerHairCap09") == kCap);
    CHECK(of("PlayerBottomsPantsWide") == kBottoms && of("ShoesKneeAntique1") == kShoes && of("SocksTexBorder0") == kSocks);
    CHECK(of("AccessoryGlassOval6") == kAccessory && of("BagBackpackQuilt6") == kBag);
    CHECK(of("PlayerBody") == 0 && of("PlayerHair09") == 0 && of("NpcSpBoc") == 0 && of("FishAji") == 0);
}

int main() {
    files();
    changes();
    watched();
    holders();
    if (!failures) std::printf("model_reload: ok\n");
    return failures != 0;
}
