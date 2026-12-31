// ldn_room_join.h, and the launcher's test of the room settings (ldn_room.h), which joins and leaves at once.
#include "net/ldn_room_join.h"

#include <chrono>
#include <cstdlib>
#include <mutex>
#include <thread>

#include "net/rustendo_client.h"

namespace nx {

namespace {

constexpr int kConnectMs = 5000, kJoinMs = 5000, kLeaveMs = 1000;

void send(ENetHost* host, ENetPeer* server, const RoomWriter& w) {
    enet_peer_send(server, 0, enet_packet_create(w.b.data(), w.b.size(), ENET_PACKET_FLAG_RELIABLE));
    enet_host_flush(host);
}

}  // namespace

const char* room_refusal(uint8_t type) {
    switch (type) {
    case kRoomNameCollision: return "online.room.error.name_taken";
    case kRoomIpCollision: return "online.room.error.other";
    case kRoomVersionMismatch: return "online.room.error.version";
    case kRoomWrongPassword: return "online.room.error.password";
    case kRoomIsFull: return "online.room.error.full";
    case kRoomClose: return "online.room.error.closed";
    case kRoomHostKicked: return "online.room.error.kicked";
    case kRoomHostBanned: return "online.room.error.banned";
    default: return nullptr;
    }
}

namespace {

void close(ENetHost*& host, ENetPeer*& server) {
    if (server) enet_peer_reset(server);
    if (host) enet_host_destroy(host);
    host = nullptr, server = nullptr;
}

std::mutex g_test_lock;
RoomStatus g_test;
int g_test_generation = 0;

}  // namespace

void room_handshake(const RoomLogin& login, RoomStatus& out, std::vector<uint32_t>& members, ENetHost*& host,
                    ENetPeer*& server) {
    out = {};
    members.clear();
    out.state = RoomState::Failed;
    host = nullptr, server = nullptr;
    if (!room_nickname_valid(login.nickname)) return void(out.error = "online.room.error.name_invalid");
    static const bool ready = enet_initialize() == 0;
    ENetAddress a{};
    if (!ready || login.port < 1 || login.port > 65535 || login.address.empty() ||
        enet_address_set_host(&a, login.address.c_str()))
        return void(out.error = "online.room.error.address");
    a.port = uint16_t(login.port);
    host = enet_host_create(nullptr, 1, 1, 0, 0);
    server = host ? enet_host_connect(host, &a, 1, 0) : nullptr;
    ENetEvent ev;
    if (!server || enet_host_service(host, &ev, kConnectMs) <= 0 || ev.type != ENET_EVENT_TYPE_CONNECT) {
        close(host, server);
        return void(out.error = "online.room.error.no_answer");
    }
    RoomWriter join;
    join.u8(kRoomJoinRequest).str(login.nickname).ip(0xFFFFFFFFu).u32(kRoomNetworkVersion);  // any address it gives
    join.str(login.password).str("");                                                         // no web services token
    send(host, server, join);
    RoomWriter game;  // what the room's member list shows this member playing
    game.u8(kRoomSetGameInfo).str("Animal Crossing: New Horizons").u64(rustendo::kAcnhTitleId);
    game.str(rustendo::game_version_string());
    send(host, server, game);
    out.error = "online.room.error.no_answer";
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(kJoinMs);
    while (std::chrono::steady_clock::now() < end) {
        const int r = enet_host_service(host, &ev, 50);
        if (r < 0 || (r > 0 && ev.type == ENET_EVENT_TYPE_DISCONNECT)) break;
        if (r == 0 || ev.type != ENET_EVENT_TYPE_RECEIVE) continue;
        RoomReader in(ev.packet->data, ev.packet->dataLength);
        const uint8_t type = in.u8();
        if (type == kRoomInformation) {  // comes before the join's answer
            room_read_information(in, out.name, members);
            out.members = int(members.size());
        } else if (type == kRoomJoinSuccess || type == kRoomJoinSuccessAsMod) {
            out.own_ip = in.ip();
            if (in.ok) {
                enet_packet_destroy(ev.packet);
                out.state = RoomState::Joined;
                out.error.clear();
                return;
            }
        } else if (const char* why = room_refusal(type)) {
            out.error = why;
            enet_packet_destroy(ev.packet);
            break;
        }
        enet_packet_destroy(ev.packet);
    }
    close(host, server);
}

void room_test_start(const std::string& address, int port, const std::string& nickname, const std::string& password) {
    int generation;
    {
        std::lock_guard lk(g_test_lock);
        generation = ++g_test_generation;
        g_test = {};
        g_test.state = RoomState::Joining;
    }
    std::thread([=] {
        RoomStatus s;
        std::vector<uint32_t> members;
        ENetHost* host;
        ENetPeer* server;
        room_handshake({address, nickname, password, port}, s, members, host, server);
        if (server) {  // in: out again at once
            enet_peer_disconnect(server, 0);
            ENetEvent ev;
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(kLeaveMs);
            for (int r = 0; r >= 0 && std::chrono::steady_clock::now() < end;) {
                if ((r = enet_host_service(host, &ev, 50)) <= 0) continue;
                if (ev.type == ENET_EVENT_TYPE_RECEIVE) enet_packet_destroy(ev.packet);
                if (ev.type == ENET_EVENT_TYPE_DISCONNECT) server = nullptr, r = -1;
            }
            close(host, server);
        }
        std::lock_guard lk(g_test_lock);
        if (generation == g_test_generation) g_test = s;
    }).detach();
}

RoomStatus room_test_result() {
    std::lock_guard lk(g_test_lock);
    return g_test;
}

}  // namespace nx
