// What the game thread and Discord's thread share about online play: the player's own session, as the game thread
// reads it each frame, and a join waiting for the game to make it.
#pragma once

#include <chrono>
#include <optional>
#include <string>

namespace nx {

struct OnlineHost {
    bool hosting = false;   // the player's gate is open, by Dodo Code
    bool visiting = false;  // the player is on someone else's island
    int gate = 0, members = 0, max = 0;
    std::string code;  // the Dodo Code while hosting
};

void online_publish_host(const OnlineHost& h);  // game thread, each frame
OnlineHost online_host();                       // any thread

// A join by Dodo Code (any thread); replaces one already waiting. It waits at most 5 minutes for the game to take it.
void online_post_join(const std::string& code, std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
std::optional<std::string> online_take_join(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
bool online_join_pending(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

}  // namespace nx
