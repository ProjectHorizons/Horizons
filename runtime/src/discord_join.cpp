// discord_join.h. Discord limits a join secret and a party id to 128 characters each.
#include "discord_join.h"

#include <cstdint>
#include <cstdio>

#include "nextendo.h"
#include "rustendo.h"

namespace nx::discord {

namespace {

constexpr size_t kMost = 127;

bool code_ok(std::string_view code) {
    if (code.size() != 5 || code == "XXXXX") return false;  // 'XXXXX': the gate is not open yet (acnh/online.cpp)
    for (char c : code)
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z'))) return false;
    return true;
}

bool network_ok(std::string_view n) {
    if (n == "nextendo" || n == "rustendo") return true;
    if (n.substr(0, 9) != "rustendo@" || n.size() == 9) return false;
    for (char c : n.substr(9))
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-' ||
              c == ':'))
            return false;
    return true;
}

}  // namespace

std::string join_network() {
    switch (nextendo::mode()) {
    case nextendo::Mode::Local: return {};
    case nextendo::Mode::Nextendo: return "nextendo";
    case nextendo::Mode::Rustendo: break;
    }
    if (!rustendo::custom()) return "rustendo";
    std::string host = rustendo::api();  // http(s)://host[:port][/...]
    if (size_t scheme = host.find("://"); scheme != std::string::npos) host.erase(0, scheme + 3);
    if (size_t path = host.find('/'); path != std::string::npos) host.resize(path);
    return "rustendo@" + host;
}

std::string make_secret(const std::string& network, const std::string& code) { return "ph1:" + network + ":" + code; }

std::optional<Secret> parse_secret(std::string_view s) {
    if (s.size() > kMost || s.substr(0, 4) != "ph1:") return std::nullopt;
    const size_t last = s.rfind(':');
    Secret out{std::string(s.substr(4, last - 4)), std::string(s.substr(last + 1))};
    if (last < 4 || !network_ok(out.network) || !code_ok(out.code)) return std::nullopt;
    return out;
}

std::string party_id(const std::string& network, const std::string& code) {
    uint64_t hash = 0xcbf29ce484222325;
    for (char c : network + ":" + code) hash = (hash ^ uint8_t(c)) * 0x100000001b3;
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", (unsigned long long)hash);
    return hex;
}

std::string party_json(const OnlineHost& h, const std::string& privacy, const std::string& network) {
    if ((privacy != "invite" && privacy != "public") || !h.hosting || h.gate != 4 || !code_ok(h.code) ||
        !network_ok(network))
        return {};
    const std::string secret = make_secret(network, h.code);
    if (secret.size() > kMost) return {};
    return ",\"party\":{\"id\":\"" + party_id(network, h.code) + "\",\"size\":[" + std::to_string(h.members) + "," +
           std::to_string(h.max) + "],\"privacy\":" + (privacy == "public" ? "1" : "0") + "},\"secrets\":{\"join\":\"" +
           secret + "\"}";
}

}  // namespace nx::discord
