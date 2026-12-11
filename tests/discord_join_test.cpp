// Discord join (runtime/src/discord_join.cpp): the secret carries the online network and the Dodo Code and is read back
// strictly; a party is published only while the gate is open to anyone with the code and joining is allowed.
#include <cstdio>
#include <string>

#include "discord_join.h"
#include "nextendo.h"
#include "rustendo.h"

namespace nx {
static nextendo::Mode g_mode = nextendo::Mode::Rustendo;
static bool g_custom = false;
nextendo::Mode nextendo::mode() { return g_mode; }
bool rustendo::custom() { return g_custom; }
std::string rustendo::api() { return g_custom ? "http://127.0.0.1:8090/" : "https://rustendo.network"; }
}  // namespace nx

using namespace nx;

static int failures = 0;
#define CHECK(c) ((c) ? void() : void((std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), failures++)))

static OnlineHost hosting(const char* code = "4BYHL", int gate = 4) {
    OnlineHost h;
    h.hosting = true, h.gate = gate, h.members = 2, h.max = 8, h.code = code;
    return h;
}

static void secret_round_trip() {
    for (const char* network : {"nextendo", "rustendo", "rustendo@127.0.0.1:8090"}) {
        const auto s = discord::parse_secret(discord::make_secret(network, "4BYHL"));
        CHECK(s && s->network == network && s->code == "4BYHL");
    }
}

static void secret_rejects() {
    CHECK(!discord::parse_secret("ph2:rustendo:4BYHL"));
    CHECK(!discord::parse_secret("ph1:rustendo:4byhl"));
    CHECK(!discord::parse_secret("ph1:rustendo:4BYH"));
    CHECK(!discord::parse_secret("ph1:rustendo:4BYHLX"));
    CHECK(!discord::parse_secret("ph1:dodo:4BYHL"));
    CHECK(!discord::parse_secret("ph1:rustendo@:4BYHL"));
    CHECK(!discord::parse_secret("ph1:rustendo@a b:4BYHL"));
    CHECK(!discord::parse_secret("ph1:rustendo@" + std::string(120, 'a') + ":4BYHL"));
    CHECK(!discord::parse_secret(""));
}

static void join_network_by_mode() {
    g_mode = nextendo::Mode::Local;
    CHECK(discord::join_network().empty());
    g_mode = nextendo::Mode::Nextendo;
    CHECK(discord::join_network() == "nextendo");
    g_mode = nextendo::Mode::Rustendo, g_custom = false;
    CHECK(discord::join_network() == "rustendo");
    g_custom = true;
    CHECK(discord::join_network() == "rustendo@127.0.0.1:8090");
    g_custom = false;
}

static void party_private_empty() { CHECK(discord::party_json(hosting(), "private", "rustendo").empty()); }

static void party_needs_gate_4() { CHECK(discord::party_json(hosting("4BYHL", 5), "public", "rustendo").empty()); }

static void party_public() {
    const std::string j = discord::party_json(hosting(), "public", "rustendo");
    CHECK(j.find("\"size\":[2,8]") != std::string::npos);
    CHECK(j.find("\"privacy\":1") != std::string::npos);
    CHECK(j.find("\"join\":\"ph1:rustendo:4BYHL\"") != std::string::npos);
    const std::string id = discord::party_id("rustendo", "4BYHL");
    CHECK(id.size() == 16 && id.find("4BYHL") == std::string::npos);
    CHECK(j.find("\"id\":\"" + id + "\"") != std::string::npos);
    CHECK(discord::party_id("rustendo", "4BYHM") != id);
}

static void party_invite() {
    const std::string j = discord::party_json(hosting(), "invite", "nextendo");
    CHECK(j.find("\"privacy\":0") != std::string::npos);
    CHECK(j.find("\"join\":\"ph1:nextendo:4BYHL\"") != std::string::npos);
}

static void party_not_hosting_empty() {
    OnlineHost h = hosting();
    h.hosting = false;
    CHECK(discord::party_json(h, "public", "rustendo").empty());
    CHECK(discord::party_json(hosting(), "public", "").empty());  // local play: no network to join through
}

static void party_code_placeholder_empty() {
    CHECK(discord::party_json(hosting("XXXXX"), "public", "rustendo").empty());
    CHECK(discord::party_json(hosting(""), "public", "rustendo").empty());
}

int main() {
    secret_round_trip();
    secret_rejects();
    join_network_by_mode();
    party_private_empty();
    party_needs_gate_4();
    party_public();
    party_invite();
    party_not_hosting_empty();
    party_code_placeholder_empty();
    if (!failures) std::printf("discord_join: ok\n");
    return failures != 0;
}
