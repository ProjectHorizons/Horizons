// The ping overlay's reading (host_ping.h).
#include "host_ping.h"

#include "ldn_net.h"

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

#if defined(_WIN32)
#include <iphlpapi.h>
#include <icmpapi.h>
#pragma comment(lib, "iphlpapi.lib")
#endif

#include <nx/runtime.h>

#include "config.h"
#include "hle_ldn.h"

namespace nx {

namespace {

std::atomic<uint32_t> g_online_host{0};
std::atomic<int> g_ms{kPingNotVisiting};

// One echo to `ip` (host byte order): the round trip in ms, or kPingNoAnswer with why in `why` (for the log: the
// platform's status or error number, 0 for a timeout).
#if defined(_WIN32)
int icmp_echo(uint32_t ip, int timeout_ms, unsigned& why) {
    static const HANDLE h = IcmpCreateFile();
    why = GetLastError();
    if (h == INVALID_HANDLE_VALUE) return kPingNoAnswer;
    char data[16] = "ProjectHorizons";
    alignas(ICMP_ECHO_REPLY) char reply[sizeof(ICMP_ECHO_REPLY) + sizeof data + 8];
    if (!IcmpSendEcho(h, htonl(ip), data, WORD(sizeof data), nullptr, reply, DWORD(sizeof reply), DWORD(timeout_ms))) {
        why = GetLastError();
        if (why == IP_REQ_TIMED_OUT) why = 0;
        return kPingNoAnswer;
    }
    const auto* r = reinterpret_cast<const ICMP_ECHO_REPLY*>(reply);
    why = r->Status == IP_REQ_TIMED_OUT ? 0 : r->Status;
    return r->Status == IP_SUCCESS ? int(r->RoundTripTime) : kPingNoAnswer;
}
#else
// An unprivileged ICMP socket (Linux: net.ipv4.ping_group_range, which Android opens to apps; macOS). Linux hands back
// the ICMP message alone and sets the identifier itself; macOS includes the IP header.
int icmp_echo(uint32_t ip, int timeout_ms, unsigned& why) {
    why = 0;
    const sock_t s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP);
    if (s == kBadSock) {
        why = unsigned(errno);
        static std::once_flag once;
        std::call_once(once, [] { log("ping: no ICMP socket (errno %d): the ping overlay shows no reading", errno); });
        return kPingNoAnswer;
    }
    static std::atomic<uint16_t> seq{0};
    const uint16_t n = ++seq;
    uint8_t pkt[24] = {8, 0, 0, 0, 0x50, 0x48, uint8_t(n >> 8), uint8_t(n)};  // echo request, id "PH"
    uint32_t sum = 0;
    for (size_t i = 0; i < sizeof pkt; i += 2) sum += uint32_t(pkt[i] << 8 | pkt[i + 1]);
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    pkt[2] = uint8_t(~sum >> 8), pkt[3] = uint8_t(~sum);
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = htonl(ip);
    using clock = std::chrono::steady_clock;
    const auto start = clock::now(), deadline = start + std::chrono::milliseconds(timeout_ms);
    int result = kPingNoAnswer;
    if (::sendto(s, pkt, sizeof pkt, 0, reinterpret_cast<sockaddr*>(&to), sizeof to) != ssize_t(sizeof pkt)) {
        why = unsigned(errno);
    } else {
        for (auto now = start; now < deadline && result == kPingNoAnswer; now = clock::now()) {
            pollfd p{s, POLLIN, 0};
            const int wait = int(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count()) + 1;
            if (::poll(&p, 1, wait) <= 0) break;
            uint8_t buf[256];
            const ssize_t got = ::recv(s, buf, sizeof buf, 0);
            if (got <= 0) break;
            size_t at = (buf[0] >> 4) == 4 ? size_t(buf[0] & 0xF) * 4 : 0;  // macOS: past the IP header
            if (size_t(got) >= at + 8 && buf[at] == 0 && (buf[at + 6] << 8 | buf[at + 7]) == n) {
                const auto us = std::chrono::duration_cast<std::chrono::microseconds>(clock::now() - start).count();
                result = int((us + 500) / 1000);
            }
        }
    }
    sock_close(s);
    return result;
}
#endif

// Each change between answers and no answer, with the host's network (its address without the last part: the log
// is shared in reports, and the network says whether it is the host's router, a LAN or a relay).
void log_outcome(uint32_t ip, int ms, unsigned why) {
    static uint32_t last_ip = 0;
    static int last = 0;  // 1 answers, -1 no answer
    const int now = ms >= 0 ? 1 : -1;
    if (ip == last_ip && now == last) return;
    last_ip = ip, last = now;
    const unsigned a = ip >> 24, b = ip >> 16 & 0xFF, c = ip >> 8 & 0xFF;
    if (ms >= 0) log("ping: the host on %u.%u.%u.x answers: %d ms", a, b, c, ms);
    else if (why) log("ping: no answer from the host on %u.%u.%u.x (error %u)", a, b, c, why);
    else log("ping: no answer from the host on %u.%u.%u.x within 1 s: it or its router drops pings", a, b, c);
}

void ping_thread() {
    for (;;) {
        const auto start = std::chrono::steady_clock::now();
        int ms = kPingNotVisiting;
        if (config_show_ping()) {
            uint32_t ip = g_online_host.load();
            if (!ip) ip = ldn_visited_host_ip();
            unsigned why = 0;
            if (ip) ms = icmp_echo(ip, 1000, why), log_outcome(ip, ms, why);
        }
        g_ms = ms;
        std::this_thread::sleep_until(start + std::chrono::seconds(1));
    }
}

}  // namespace

void host_ping_set_online_host(uint32_t ip) {
    if (g_online_host.exchange(ip) != ip) log("ping: %s", ip ? "visiting an island: pinging its host" : "not visiting");
}

int host_ping_ms() {
    static std::once_flag once;
    std::call_once(once, [] {
        net_init();
        std::thread(ping_thread).detach();
    });
    return g_ms.load();
}

bool config_show_ping() {
    thread_local uint64_t gen = ~0ull;
    thread_local bool on = false;
    if (const uint64_t g = config_generation(); g != gen) gen = g, on = config_get("online.show_ping", "0") == "1";
    return on;
}

}  // namespace nx
