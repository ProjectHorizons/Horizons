// Models of mods that change while the game runs: when a change is told, which files the game can load, and what holds
// each model (runtime/src/model_files.h, nookkit::model_problem, acnh/model_reload.h)
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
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
std::vector<std::string> romfs_mod_roots() { return {}; }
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
    holders();
    if (!failures) std::printf("model_reload: ok\n");
    return failures != 0;
}
