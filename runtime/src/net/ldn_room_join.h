// Joining an Eden room (ldn_room_join.cpp): the game's connection (ldn_room.cpp) and the launcher's test both start
// with it.
#pragma once
#include <enet/enet.h>

#include <string>

#include "net/ldn_room.h"

namespace nx {

struct RoomLogin {
    std::string address, nickname, password;
    int port = kRoomDefaultPort;
    bool operator==(const RoomLogin&) const = default;
};

// Connects to the room and asks to join, within ~10 s. Joined: out.state Joined with the room's name, its member count
// and this member's address, `members` their room addresses (the room sends them before the join's answer), and
// host / server stay open for the caller. Else out.state Failed with why, nothing open.
void room_handshake(const RoomLogin& login, RoomStatus& out, std::vector<uint32_t>& members, ENetHost*& host,
                    ENetPeer*& server);

// The i18n key (online.room.error.*) of a message by which the room refuses or sends away a member, else null.
const char* room_refusal(uint8_t type);

}  // namespace nx
