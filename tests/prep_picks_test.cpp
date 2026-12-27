// The picks of a preparation (launcher/prep_picks.h) through launcher.ini: what is saved is what the next start reads.
#include "prep_picks.h"

#include <cstdio>
#include <filesystem>

using launcher::Ini;
using launcher::PrepPicks;

static int g_failed = 0;
#define CHECK(x) ((x) ? void() : (void)(g_failed++, std::printf("FAILED line %d: %s\n", __LINE__, #x)))

static Ini reopened(const std::string& path) {
    Ini ini;
    ini.load(path);
    return ini;
}

int main() {
    const std::string path = "prep_picks_test.ini";
    std::filesystem::remove(path);
    PrepPicks none;
    CHECK(!load_picks(reopened(path), none));

    PrepPicks p;
    p.inputs = {"D:/My games/base; v0 [x].nsp", "D:/jogos/atualiza\xc3\xa7\xc3\xa3o = 3.0.3.nsp", "D:/\xe3\x81\x82\xe3\x81\xa4\xe6\xa3\xae/#1.xci"};
    p.dlc = {"D:/My games/Happy Home, Paradise.nsp"};
    p.out = "E:/Project Horizons Game";
    p.prod_keys = "D:/keys/prod.keys", p.title_keys = "D:/keys/title.keys";
    p.in_place = true;
    {
        Ini ini = reopened(path);
        ini.set("launcher.language", "pt");
        save_picks(ini, p);
        CHECK(ini.save());
    }
    PrepPicks q;
    CHECK(load_picks(reopened(path), q));
    CHECK(q.inputs == p.inputs && q.dlc == p.dlc && q.out == p.out);
    CHECK(q.prod_keys == p.prod_keys && q.title_keys == p.title_keys);
    CHECK(q.in_place);

    // fewer files than before: none of the old ones comes back
    p.inputs.resize(1), p.dlc.clear();
    {
        Ini ini = reopened(path);
        save_picks(ini, p);
        CHECK(ini.save());
    }
    q = {};
    CHECK(load_picks(reopened(path), q) && q.inputs == p.inputs && q.dlc.empty());

    {
        Ini ini = reopened(path);
        clear_picks(ini);
        CHECK(ini.save());
    }
    CHECK(!load_picks(reopened(path), q));
    CHECK(reopened(path).get("launcher.language") == "pt");
    std::filesystem::remove(path);
    std::printf(g_failed ? "%d failed\n" : "ok\n", g_failed);
    return g_failed != 0;
}
