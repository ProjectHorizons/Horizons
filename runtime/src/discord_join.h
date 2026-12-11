// Joining a friend's island from Discord: the join secret a host's activity carries and its party. The secret is
// "ph1:<network>:<Dodo Code>", so a joiner on another online service is told instead of searching in vain.
#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "online_join.h"

namespace nx::discord {

constexpr const char* kClientId = "1578181248260505620";  // the Project Horizons Discord application

// The online service a join goes through: "nextendo", "rustendo", "rustendo@<host>" for a custom server; "" in local
// play, where there is none
std::string join_network();

std::string make_secret(const std::string& network, const std::string& code);
struct Secret {
    std::string network, code;
};
std::optional<Secret> parse_secret(std::string_view s);  // what make_secret writes, nothing else

std::string party_id(const std::string& network, const std::string& code);  // a hash: the code itself stays out of it

// The activity's ,"party":{...},"secrets":{...} while the gate is open to anyone with the Dodo Code and `privacy`
// (discord.join: private, invite or public) lets people join; else ""
std::string party_json(const OnlineHost& h, const std::string& privacy, const std::string& network);

// The first "key":"value" of a JSON text, unescaped (\uXXXX in the Basic Multilingual Plane, as UTF-8)
std::optional<std::string> json_string(std::string_view json, std::string_view key);

// A frame Discord sent is the ACTIVITY_JOIN event (not the reply to its SUBSCRIBE, which names it too)
bool is_join_event(std::string_view frame);

// Whether a join Discord gave can be made here: the secret's network is the one this game is online through, the
// player is signed in to it, and not hosting or visiting already
enum class JoinCheck { Ok, BadSecret, OtherNetwork, SignedOut, Busy };
JoinCheck check_join(std::string_view secret, const std::string& network, bool signed_in, bool hosting_or_visiting);

}  // namespace nx::discord
