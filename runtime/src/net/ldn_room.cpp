// Local play through an Eden multiplayer room (docs/LOCAL_PLAY.md), as Eden's own LDN does it
// (src/core/hle/service/ldn/lan_discovery.cpp, src/core/internal_network/socket_proxy.cpp): one ENet connection to the
// room server, which relays each LDN packet and each of the game's datagrams to the member at its room address, or to
// every other member for a broadcast.
//
// A station sends Scan to everyone and keeps the ScanResp answers for a second; it joins with Connect (its NodeInfo) to
// the host's room address and is in once a SyncNetwork from the host holds its node. A host answers Scan with its
// NetworkInfo, takes each Connect into a free node and sends SyncNetwork to every station at each change. Leaving:
// Disconnect (station) or DestroyNetwork (host). A member that leaves the room leaves the network too.
//
// The game's UDP goes in proxy packets: the sender's and the receiver's room address and port, zstd-compressed data.
//
// Threads: one service thread owns the ENet host; other threads queue packets for it. It calls into hle_ldn.cpp, so it
// never holds g_link then, and a game thread that holds hle_ldn.cpp's lock (Connect) only waits for what needs no lock.
#include <zstd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <nx/runtime.h>

#include "core/config.h"
#include "hle/hle_ldn.h"
#include "net/ldn_room_join.h"

namespace nx {

namespace {

constexpr int kScanWaitMs = 1000, kHandshakeMs = 3000, kLeaveMs = 1000;
constexpr size_t kMaxDatagram = 0x10000;
constexpr int kMaxFound = 64;

std::mutex g_mu;  // the status, the members, the queue
std::condition_variable g_cv;
RoomStatus g_status;
std::vector<uint32_t> g_members;      // the members' room addresses, from the last RoomInformation
std::vector<std::vector<uint8_t>> g_out;  // for the service thread to send

ENetHost* g_host = nullptr;  // the service thread's while it runs
ENetPeer* g_server = nullptr;
std::thread g_thread;
std::atomic<bool> g_stop{false}, g_session{false}, g_joining_async{false};
std::mutex g_connect_mu;  // one join or leave at a time: the game's, or the Online page's button
std::atomic<uint32_t> g_own_ip{0};
RoomLogin g_login;  // the settings of the room joined (g_connect_mu)

// The link over the room (g_link).
std::mutex g_link;
std::condition_variable g_link_cv;
bool g_hosting = false;
uint32_t g_station_ip[ldn::kNodeCountMax] = {};  // host: each node's room address
struct Found {
    ldn::NetworkInfo info;
    uint32_t from;
};
bool g_scanning = false;
std::vector<Found> g_found;
// Station: the host's room address, this node as sent, and the handshake's result.
uint32_t g_host_ip = 0;
ldn::NodeInfo g_me{};
bool g_joining = false, g_joined = false;
int g_got_node = -1;
ldn::NetworkInfo g_got_info{};

void queue(RoomWriter&& w) {
    std::lock_guard lk(g_mu);
    g_out.push_back(std::move(w.b));
}

void send_ldn(uint8_t type, uint32_t to, bool broadcast, const void* data = nullptr, size_t n = 0) {
    RoomWriter w;
    w.u8(kRoomLdnPacket).u8(type).ip(g_own_ip).ip(to).u8(broadcast).bytes(data, n);
    queue(std::move(w));
}

void fail(const char* key) {  // g_mu held
    g_status.state = RoomState::Failed;
    g_status.error = key;
    g_cv.notify_all();
}

// Whether that kind of event from that address is worth a line: the first 3 of each.
bool worth_logging(uint32_t ip, uint8_t kind) {
    static std::mutex lock;
    static std::vector<std::pair<uint64_t, int>> seen;
    std::lock_guard lk(lock);
    const uint64_t key = uint64_t(ip) << 8 | kind;
    for (auto& [k, n] : seen)
        if (k == key) return ++n <= 3;
    if (seen.size() >= 256) return false;
    seen.push_back({key, 1});
    return true;
}

// The room relays a packet as its member wrote it, sender's address included (Room::RoomImpl::HandleLdnPacket,
// HandleProxyPacket): one from an address no member has is forged.
bool from_member(uint32_t ip) {
    std::lock_guard lk(g_mu);
    return std::find(g_members.begin(), g_members.end(), ip) != g_members.end();
}

// ---- LDN packets, on the service thread

void on_scan(uint32_t from) {
    {
        std::lock_guard lk(g_link);
        if (!g_hosting) return;
    }
    ldn::NetworkInfo info;
    if (!ldn_link_info(&info)) return;
    send_ldn(kRoomScanResp, from, false, &info, sizeof info);
    if (worth_logging(from, kRoomScan)) log("room: Scan from %s answered", ip_text(from).c_str());
}

void on_connect(uint32_t from, const std::vector<uint8_t>& data) {
    if (data.size() != sizeof(ldn::NodeInfo)) return;
    ldn::NodeInfo node;
    std::memcpy(&node, data.data(), sizeof node);
    if (!node.ipv4_address) node.ipv4_address = from;
    int old = -1;
    {
        std::lock_guard lk(g_link);
        if (!g_hosting) return;
        for (int i = 1; i < ldn::kNodeCountMax; i++)
            if (g_station_ip[i] == from) old = i, g_station_ip[i] = 0;
    }
    if (old > 0) ldn_link_remove_node(old);  // its Connect again: one node per member
    const int n = ldn_link_add_node(node, 0);
    if (n < 1) {
        log("room: Connect from %s refused: the island is full or closed", ip_text(from).c_str());
        return;
    }
    {
        std::lock_guard lk(g_link);
        g_station_ip[n] = from;
    }
    log("room: node %d joined from %s", n, ip_text(from).c_str());
    room_link_push_info();
}

void remove_station(uint32_t from, const char* why) {
    int n = -1;
    {
        std::lock_guard lk(g_link);
        if (!g_hosting) return;
        for (int i = 1; i < ldn::kNodeCountMax; i++)
            if (g_station_ip[i] == from) n = i, g_station_ip[i] = 0;
    }
    if (n < 1) return;
    log("room: node %d (%s) left: %s", n, ip_text(from).c_str(), why);
    ldn_link_remove_node(n);
    room_link_push_info();
}

void on_sync(uint32_t from, std::vector<uint8_t>& data) {
    if (data.size() != sizeof(ldn::NetworkInfo)) return;
    auto& info = *reinterpret_cast<ldn::NetworkInfo*>(data.data());
    if (!ldn_info_valid(info)) return;
    bool joined;
    {
        std::lock_guard lk(g_link);
        if (from != g_host_ip) return;
        if (g_joining && g_got_node < 0)
            for (int i = 1; i < ldn::kNodeCountMax; i++) {
                const ldn::NodeInfo& n = info.ldn.nodes[i];
                if (!n.is_connected || std::memcmp(n.mac_address, g_me.mac_address, 6) ||
                    n.ipv4_address != g_me.ipv4_address)
                    continue;
                g_got_node = i;
                g_got_info = info;
                g_link_cv.notify_all();
            }
        joined = g_joined;
    }
    if (joined) ldn_link_set_info(info);
}

void host_lost(const char* why) {
    {
        std::lock_guard lk(g_link);
        if (!g_joined) return;
        g_joined = false;
        g_host_ip = 0;
    }
    log("room: the host is gone (%s)", why);
    ldn_link_lost();
}

void on_ldn(RoomReader& r) {
    const uint8_t type = r.u8();
    const uint32_t from = r.ip();
    r.ip();  // to: the room delivered it here
    r.u8();  // broadcast
    std::vector<uint8_t> data = r.bytes();
    if (!r.ok) return;
    if (!from_member(from)) {
        if (worth_logging(from, 0xFF)) log("room: LDN packet %u from %s, not a member: dropped", unsigned(type),
                                           ip_text(from).c_str());
        return;
    }
    switch (type) {
    case kRoomScan: on_scan(from); break;
    case kRoomScanResp:
        if (data.size() == sizeof(ldn::NetworkInfo)) {
            std::lock_guard lk(g_link);
            if (g_scanning && g_found.size() < kMaxFound) {
                Found f{{}, from};
                std::memcpy(&f.info, data.data(), sizeof f.info);
                g_found.push_back(f);
            }
        }
        break;
    case kRoomConnect: on_connect(from, data); break;
    case kRoomDisconnect: remove_station(from, "Disconnect"); break;
    case kRoomSyncNetwork: on_sync(from, data); break;
    case kRoomDestroyNetwork: {
        bool ours;
        {
            std::lock_guard lk(g_link);
            ours = from == g_host_ip;
        }
        if (ours) host_lost("DestroyNetwork");
        break;
    }
    default: break;
    }
}

void on_proxy(RoomReader& r) {
    r.u8();
    const uint32_t src_ip = r.ip();
    const uint16_t src_port = r.u16();
    r.u8();
    r.ip();
    const uint16_t dst_port = r.u16();
    const uint8_t protocol = r.u8();
    r.u8();  // broadcast: every socket at the port takes it, as from the local network
    const std::vector<uint8_t> packed = r.bytes();
    if (!r.ok || protocol != kRoomProtocolUdp) return;
    if (!from_member(src_ip)) {
        if (worth_logging(src_ip, 0xFE)) log("room: datagram from %s, not a member: dropped", ip_text(src_ip).c_str());
        return;
    }
    {
        // Not a node yet: the game has no socket for this network, and Connect holds hle_ldn.cpp's lock, which
        // vsock_room_receive takes.
        std::lock_guard lk(g_link);
        if (g_joining) return;
    }
    const unsigned long long size = ZSTD_getFrameContentSize(packed.data(), packed.size());
    if (size == ZSTD_CONTENTSIZE_ERROR || size == ZSTD_CONTENTSIZE_UNKNOWN || size > kMaxDatagram) return;
    std::vector<uint8_t> data(static_cast<size_t>(size));
    if (ZSTD_decompress(data.data(), data.size(), packed.data(), packed.size()) != size) return;
    vsock_room_receive(src_ip, src_port, dst_port, data.data(), data.size());
}

void on_information(RoomReader& r) {
    RoomStatus s;
    std::vector<uint32_t> members;
    if (!room_read_information(r, s.name, members)) return;
    {
        std::lock_guard lk(g_mu);
        g_status.name = s.name;
        g_status.members = int(members.size());
        g_members = members;
    }
    // A member gone from the room is gone from the network: nothing else would tell (a crash sends no Disconnect).
    uint32_t stations[ldn::kNodeCountMax], host;
    {
        std::lock_guard lk(g_link);
        std::copy(g_station_ip, g_station_ip + ldn::kNodeCountMax, stations);
        host = g_joined ? g_host_ip : 0;
    }
    for (const uint32_t ip : stations)
        if (ip && std::find(members.begin(), members.end(), ip) == members.end()) remove_station(ip, "left the room");
    if (host && std::find(members.begin(), members.end(), host) == members.end()) host_lost("left the room");
}

void on_receive(const ENetPacket* p) {
    if (!p->dataLength) return;
    RoomReader r(p->data, p->dataLength);
    const uint8_t type = r.u8();
    switch (type) {
    case kRoomInformation: return on_information(r);
    case kRoomLdnPacket: return on_ldn(r);
    case kRoomProxyPacket: return on_proxy(r);
    default: break;
    }
    const char* key = room_refusal(type);
    if (!key) return;  // chat, status and moderation messages: not used here
    log("room: the room said %s (message %u)", key, unsigned(type));
    {
        std::lock_guard lk(g_mu);
        fail(key);
    }
    host_lost("this member is out of the room");
}

void send_queued() {
    std::vector<std::vector<uint8_t>> out;
    {
        std::lock_guard lk(g_mu);
        out.swap(g_out);
    }
    if (!g_server) return;
    for (const std::vector<uint8_t>& b : out)
        enet_peer_send(g_server, 0, enet_packet_create(b.data(), b.size(), ENET_PACKET_FLAG_RELIABLE));
    enet_host_flush(g_host);
}

void service() {
    while (!g_stop) {
        ENetEvent ev;
        for (int r = enet_host_service(g_host, &ev, 5); r > 0; r = enet_host_check_events(g_host, &ev)) {
            if (ev.type == ENET_EVENT_TYPE_RECEIVE) {
                on_receive(ev.packet);
                enet_packet_destroy(ev.packet);
            } else if (ev.type == ENET_EVENT_TYPE_DISCONNECT) {
                g_server = nullptr;
                log("room: the connection to the room ended");
                {
                    std::lock_guard lk(g_mu);
                    if (g_status.state != RoomState::Failed) fail("online.room.error.lost");
                }
                host_lost("the room is gone");
            }
        }
        send_queued();
    }
    send_queued();  // the leaving node's Disconnect or DestroyNetwork
    if (!g_server) return;
    enet_peer_disconnect(g_server, 0);
    ENetEvent ev;
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(kLeaveMs);
    for (int r = 0; r >= 0 && std::chrono::steady_clock::now() < end;) {
        if ((r = enet_host_service(g_host, &ev, 50)) <= 0) continue;
        if (ev.type == ENET_EVENT_TYPE_RECEIVE) enet_packet_destroy(ev.packet);
        if (ev.type == ENET_EVENT_TYPE_DISCONNECT) return void(g_server = nullptr);
    }
    enet_peer_reset(g_server);
    g_server = nullptr;
}

void close_host() {
    if (g_thread.joinable()) {
        g_stop = true;
        g_thread.join();
    }
    if (g_server) enet_peer_reset(g_server);
    g_server = nullptr;
    if (g_host) enet_host_destroy(g_host);
    g_host = nullptr;
    g_own_ip = 0;
    std::lock_guard lk(g_mu);
    g_out.clear();
    g_members.clear();
}

void reset_link() {  // g_link held
    g_hosting = g_scanning = g_joining = g_joined = false;
    std::fill(g_station_ip, g_station_ip + ldn::kNodeCountMax, 0u);
    g_found.clear();
    g_host_ip = 0;
    g_got_node = -1;
}

void leave_locked() {  // g_connect_mu held
    if (!g_session && !g_thread.joinable() && !g_host) return;
    room_link_stop();
    close_host();
    const bool was = g_session.exchange(false);
    std::lock_guard lk(g_mu);
    if (g_status.state == RoomState::Joined) g_status = {};
    if (was) log("room: left");
}

}  // namespace

bool room_wanted() { return !config_get("online.room").empty(); }
bool room_session() { return g_session; }
uint32_t room_own_ip() { return g_own_ip; }

RoomStatus room_status() {
    std::lock_guard lk(g_mu);
    return g_status;
}

bool room_connect() {
    std::lock_guard connecting(g_connect_mu);
    RoomLogin login{config_get("online.room"), config_get("online.room_name"), config_get("online.room_password")};
    login.port = std::atoi(config_get("online.room_port", std::to_string(kRoomDefaultPort)).c_str());
    {
        std::lock_guard lk(g_mu);
        if (g_session && g_status.state == RoomState::Joined && login == g_login) return true;
    }
    leave_locked();  // a connection that ended, or other settings: a new one
    {
        std::lock_guard lk(g_mu);
        g_status = {};
        g_status.state = RoomState::Joining;
    }
    RoomStatus s;
    std::vector<uint32_t> members;
    room_handshake(login, s, members, g_host, g_server);
    {
        std::lock_guard lk(g_mu);
        g_status = s;
        g_members = members;
    }
    if (s.state != RoomState::Joined) {
        log("room: could not join %s port %d as \"%s\": %s", login.address.c_str(), login.port, login.nickname.c_str(),
            s.error.c_str());
        return false;
    }
    log("room: joined \"%s\" (%d members) as %s", s.name.c_str(), s.members, ip_text(s.own_ip).c_str());
    g_own_ip = s.own_ip;
    g_login = login;
    {
        std::lock_guard lk(g_link);
        reset_link();
    }
    static const int at_exit = std::atexit(room_leave);  // the service thread ends before the program does
    (void)at_exit;
    g_stop = false;
    g_thread = std::thread(service);
    g_session = true;
    return true;
}

void room_join_start() {
    if (g_joining_async.exchange(true)) return;
    std::thread([] {
        room_connect();
        g_joining_async = false;
    }).detach();
}

void room_leave() {
    std::lock_guard connecting(g_connect_mu);
    leave_locked();
}

void room_leave_start() {
    if (g_session) std::thread(room_leave).detach();
}

void room_link_host_start() {
    std::lock_guard lk(g_link);
    reset_link();
    g_hosting = true;
    log("room: hosting as %s", ip_text(g_own_ip).c_str());
}

void room_link_stop() {
    std::lock_guard lk(g_link);
    if (g_hosting)
        for (const uint32_t ip : g_station_ip)
            if (ip) send_ldn(kRoomDestroyNetwork, ip, false);
    if (g_joined || g_joining) send_ldn(kRoomDisconnect, g_host_ip, false, &g_me, sizeof g_me);
    reset_link();
    g_link_cv.notify_all();
}

void room_link_push_info() {
    ldn::NetworkInfo info;
    if (!ldn_link_info(&info)) return;
    std::lock_guard lk(g_link);
    for (const uint32_t ip : g_station_ip)
        if (ip) send_ldn(kRoomSyncNetwork, ip, false, &info, sizeof info);
}

int room_link_scan(ldn::NetworkInfo* out, int max, const uint8_t* filter) {
    {
        std::lock_guard lk(g_link);
        g_found.clear();
        g_scanning = true;
    }
    send_ldn(kRoomScan, 0, true);
    std::this_thread::sleep_for(std::chrono::milliseconds(kScanWaitMs));  // as Eden waits for the answers
    int count = 0;
    std::string answers;
    std::lock_guard lk(g_link);
    g_scanning = false;
    std::vector<Found> kept;
    for (size_t i = 0; i < g_found.size(); i++) {
        Found& f = g_found[i];
        bool seen = false;
        for (size_t j = 0; j < i; j++) seen |= !std::memcmp(g_found[j].info.common.bssid, f.info.common.bssid, 6);
        if (seen) continue;
        const bool ours =
            !std::memcmp(&f.info.network_id.intent_id.local_communication_id, filter, 8) && ldn_info_valid(f.info);
        answers += (answers.empty() ? "" : ", ") + ip_text(f.from);
        answers += ours ? " \"" + ldn_island_name(f.info) + "\"" : " (another game's)";
        if (!ours || count >= max) continue;
        kept.push_back(f);
        out[count++] = f.info;
    }
    g_found = kept;
    log("room: Scan: %s", answers.empty() ? "no answer" : ("answers from " + answers).c_str());
    return count;
}

int room_link_join(const uint8_t* bssid, ldn::NodeInfo* node, ldn::NetworkInfo* info) {
    std::unique_lock lk(g_link);
    const auto it = std::find_if(g_found.begin(), g_found.end(),
                                 [&](const Found& f) { return !std::memcmp(f.info.common.bssid, bssid, 6); });
    if (it == g_found.end() || !g_own_ip) return -1;
    // The host's node holds its room address (Eden's LANDiscovery::Connect sends there too).
    g_host_ip = it->info.ldn.nodes[0].ipv4_address ? it->info.ldn.nodes[0].ipv4_address : it->from;
    node->ipv4_address = g_own_ip;
    g_me = *node;
    g_joining = true;
    g_joined = false;
    g_got_node = -1;
    send_ldn(kRoomConnect, g_host_ip, false, node, sizeof *node);
    g_link_cv.wait_for(lk, std::chrono::milliseconds(kHandshakeMs), [] { return g_got_node >= 0 || !g_joining; });
    const int got = g_joining ? g_got_node : -1;
    g_joining = false;
    if (got < 0) {
        log("room: the host at %s took no node for this member in %d ms", ip_text(g_host_ip).c_str(), kHandshakeMs);
        g_host_ip = 0;
        return -1;
    }
    g_joined = true;
    *info = g_got_info;
    log("room: joined the host at %s as node %d", ip_text(g_host_ip).c_str(), got);
    return got;
}

int room_link_players() {
    std::lock_guard lk(g_link);
    return int(std::count_if(g_station_ip, g_station_ip + ldn::kNodeCountMax, [](uint32_t ip) { return ip != 0; }));
}

bool room_link_hosting() {
    std::lock_guard lk(g_link);
    return g_hosting;
}

void room_send_udp(uint32_t from_ip, uint16_t from_port, uint32_t to_ip, uint16_t to_port, bool broadcast,
                   const void* data, size_t n) {
    std::vector<uint8_t> packed(ZSTD_compressBound(n));
    const size_t k = ZSTD_compress(packed.data(), packed.size(), data, n, ZSTD_CLEVEL_DEFAULT);
    if (ZSTD_isError(k)) return;
    RoomWriter w;
    w.u8(kRoomProxyPacket);
    w.u8(kRoomDomainInet).ip(from_ip).u16(from_port);
    w.u8(kRoomDomainInet).ip(to_ip).u16(to_port);
    w.u8(kRoomProtocolUdp).u8(broadcast).bytes(packed.data(), k);
    queue(std::move(w));
}

}  // namespace nx
