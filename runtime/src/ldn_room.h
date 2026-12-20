// Local play through an Eden (yuzu, Citra) multiplayer room (ldn_room.cpp, docs/LOCAL_PLAY.md): an ENet connection
// to the room server, which relays LDN packets (the search, the join, the NetworkInfo) and the game's UDP between its
// members. Each member has a room-given address (192.168.x.y); the game is given that one.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "types/ldn.h"

namespace nx {

// online.room: an Eden room's address is set, so local play goes through it instead of the local network.
bool room_wanted();
// Joins the room of online.room / room_port / room_name / room_password, unless already in it: whether this member is
// in it (within ~10 s). Held until room_leave (the Online page's button, or the game's end), across local play sessions.
bool room_connect();
void room_join_start();  // room_connect on a thread of its own (the Online page's button): room_status shows how it goes
void room_leave();
void room_leave_start();  // room_leave on a thread of its own, when in a room (F1's room settings changed)
bool room_session();   // joined (even if the room has gone since, until room_leave or the next room_connect)
uint32_t room_own_ip();  // this member's room address (host byte order), 0 when not in a room

// The link (ldn_link.cpp's functions, which come here during a room session) over the room.
void room_link_host_start();
void room_link_stop();
void room_link_push_info();
int room_link_scan(ldn::NetworkInfo* out, int max, const uint8_t* filter);
int room_link_join(const uint8_t* bssid, ldn::NodeInfo* node, ldn::NetworkInfo* info);
int room_link_players();
bool room_link_hosting();

// The game's UDP over the room (hle_vsock.cpp): sent as one of Eden's proxy packets.
void room_send_udp(uint32_t from_ip, uint16_t from_port, uint32_t to_ip, uint16_t to_port, bool broadcast,
                   const void* data, size_t n);

enum class RoomState { Off, Joining, Joined, Failed };
struct RoomStatus {
    RoomState state = RoomState::Off;
    std::string error;  // why it failed or ended: an i18n key (online.room.error.*)
    std::string name;   // the room's
    uint32_t own_ip = 0;
    int members = 0;
};
RoomStatus room_status();

// What the Online pages say of a status: an i18n key, and the text for its {} (Joined: the room, address, members).
inline const char* room_status_key(const RoomStatus& s, std::string& arg) {
    arg.clear();
    switch (s.state) {
    case RoomState::Off: return "online.room.off";
    case RoomState::Joining: return "online.room.joining";
    case RoomState::Failed: return s.error.c_str();
    case RoomState::Joined: break;
    }
    const uint32_t ip = s.own_ip;
    arg = s.name + " (" + std::to_string(ip >> 24) + "." + std::to_string(ip >> 16 & 255) + "." +
          std::to_string(ip >> 8 & 255) + "." + std::to_string(ip & 255) + ", " + std::to_string(s.members) + ")";
    return "online.room.joined";
}

// The launcher's test of the settings (it holds no connection for the game): joins and leaves at once, in the
// background. room_test_result: Joining while it runs, then Joined (with the room's name and members) or Failed.
void room_test_start(const std::string& address, int port, const std::string& nickname, const std::string& password);
RoomStatus room_test_result();

// ---- Eden's room protocol (src/network/room.h, room_member.cpp, packet.cpp): each ENet packet starts with a message
// type; integers are big-endian, strings and byte vectors a u32 length then the bytes, an address its 4 bytes a.b.c.d.

constexpr uint16_t kRoomDefaultPort = 24872;
constexpr uint32_t kRoomNetworkVersion = 1;

enum RoomMessage : uint8_t {
    kRoomJoinRequest = 1,
    kRoomJoinSuccess = 2,
    kRoomInformation = 3,
    kRoomSetGameInfo = 4,
    kRoomProxyPacket = 5,
    kRoomLdnPacket = 6,
    kRoomChatMessage = 7,
    kRoomNameCollision = 8,
    kRoomIpCollision = 9,
    kRoomVersionMismatch = 10,
    kRoomWrongPassword = 11,
    kRoomClose = 12,
    kRoomIsFull = 13,
    kRoomStatusMessage = 14,
    kRoomHostKicked = 15,
    kRoomHostBanned = 16,
    kRoomJoinSuccessAsMod = 24,
};

// Network::LDNPacketType: the same steps as ldn_mitm's, and the two a node sends when it leaves.
enum RoomLdnType : uint8_t {
    kRoomScan = 0,
    kRoomScanResp = 1,
    kRoomConnect = 2,
    kRoomSyncNetwork = 3,
    kRoomDisconnect = 4,
    kRoomDestroyNetwork = 5,
};

constexpr uint8_t kRoomDomainInet = 1;  // Network::Domain::INET
constexpr uint8_t kRoomProtocolUdp = 4;  // Network::Protocol::UDP

struct RoomWriter {
    std::vector<uint8_t> b;
    RoomWriter& u8(uint8_t v) { return b.push_back(v), *this; }
    RoomWriter& u16(uint16_t v) { return u8(uint8_t(v >> 8)).u8(uint8_t(v)); }
    RoomWriter& u32(uint32_t v) { return u16(uint16_t(v >> 16)).u16(uint16_t(v)); }
    RoomWriter& u64(uint64_t v) { return u32(uint32_t(v >> 32)).u32(uint32_t(v)); }
    RoomWriter& ip(uint32_t v) { return u32(v); }  // a.b.c.d in that order: a host-order address written big-endian
    RoomWriter& bytes(const void* p, size_t n) {
        u32(uint32_t(n));
        const auto* c = static_cast<const uint8_t*>(p);
        b.insert(b.end(), c, c + n);
        return *this;
    }
    RoomWriter& str(const std::string& s) { return bytes(s.data(), s.size()); }
};

// Reads in order; a read past the end leaves ok false and zeros.
struct RoomReader {
    const uint8_t* p;
    size_t n, at = 0;
    bool ok = true;
    RoomReader(const uint8_t* data, size_t size) : p(data), n(size) {}
    bool has(size_t k) { return ok = ok && at + k <= n; }
    uint8_t u8() { return has(1) ? p[at++] : 0; }
    // Each half read in its own statement: the operands of | are evaluated in no set order.
    uint16_t u16() {
        const uint16_t hi = u8();
        return uint16_t(hi << 8 | u8());
    }
    uint32_t u32() {
        const uint32_t hi = u16();
        return hi << 16 | u16();
    }
    uint64_t u64() {
        const uint64_t hi = u32();
        return hi << 32 | u32();
    }
    uint32_t ip() { return u32(); }
    std::vector<uint8_t> bytes() {
        const uint32_t k = u32();
        if (!has(k)) return {};
        std::vector<uint8_t> v(p + at, p + at + k);
        at += k;
        return v;
    }
    std::string str() {
        const std::vector<uint8_t> v = bytes();
        return std::string(v.begin(), v.end());
    }
};

// A RoomInformation after its type (Room::RoomImpl::BroadcastRoomInformation): the room's name and its members' room
// addresses. Whether it read whole.
inline bool room_read_information(RoomReader& r, std::string& name, std::vector<uint32_t>& members) {
    name = r.str();
    r.str();  // description
    r.u32();  // member slots
    r.u16();  // port
    r.str();  // preferred game
    r.str();  // host's username
    const uint32_t n = r.u32();
    members.clear();
    for (uint32_t i = 0; i < n && r.ok && i < 256; i++) {
        r.str();  // nickname
        members.push_back(r.ip());
        r.str(), r.u64(), r.str();  // the game's name, id and version
        r.str(), r.str(), r.str();  // web services username, display name, avatar
    }
    return r.ok;
}

// A member's nickname as the room takes it: 4 to 20 of letters, digits, space, '.', '_', '-' (Room::IsValidNickname).
inline bool room_nickname_valid(const std::string& s) {
    if (s.size() < 4 || s.size() > 20) return false;
    for (const char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '.' ||
              c == '_' || c == '-'))
            return false;
    return true;
}

}  // namespace nx
