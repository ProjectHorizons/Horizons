// The local Switch users: a list kept in <data root>/users.txt, one "<32 hex digits of the uid> <nickname>" per line.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "types/account.h"

namespace nx {

constexpr size_t kMaxUsers = 8;  // the Switch's limit

struct UserInfo {
    uint64_t lo = 0, hi = 0;  // account::Uid { u64[2] }
    std::string nickname;
    bool valid() const { return lo || hi; }
};

std::vector<UserInfo> users_all();
bool user_find(uint64_t lo, uint64_t hi, UserInfo* out = nullptr);
// A new user ("Player 2", "Player 3", ...) saved to users.txt; an invalid UserInfo when 8 users exist already.
UserInfo user_create();
// The user the game boots into: NX_USER=<n> (1 = the first), else the one chosen in the settings screen
// (user/next_user.txt), else the user of the island's representative, else the first. The list holds a user for each
// resident of the island in play (users.cpp adopt_residents_locked).
UserInfo user_boot();
void user_set_next(uint64_t lo, uint64_t hi);  // the user the next start boots into
void user_opened(uint64_t lo, uint64_t hi);    // remember it as the last opened user
UserInfo user_last_opened();                   // else the boot user
// Play as this user now, without starting the game again: the game takes it at its next frame (acnh/switch_player.cpp)
void user_request_switch(uint64_t lo, uint64_t hi);
bool user_switch_pending();
bool user_take_switch(UserInfo* out);  // the game thread: the user asked for, once
// The save folder of a user, relative to the data root's "user" folder: "save" for the first user (the one every
// earlier version used), "save_<uid hex>" for the others.
std::string user_save_dir(uint64_t lo, uint64_t hi);

}  // namespace nx
