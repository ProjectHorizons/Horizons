// The float-store probe (debug): with code recompiled by `acnh_recomp --probe-fstores`, each 32-bit float store calls
// nx_probe_fstore first (not stores to the stack). Per store instruction it counts the stores, those that overwrite
// its own store there in the update before (not a buffer other code shares, or one this code fills for one object
// after another), and, over those with plain floats, how far they moved the value and the value's size, and every 5 s writes the totals to NX_FSTORE_PROBE (a file path; the probe is off without it), from
// NX_FSTORE_FROM seconds after the first store. tools/profile/fps_probe.py compares two runs: a step taken every update but
// not scaled to the rate moves its value as far per store at 120 as at 30, a scaled one a quarter as far.
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include <nx/cpu.h>
#include <nx/fps.h>

namespace {

struct Site {
    std::atomic<uint64_t> pc{0};  // 0: empty
    std::atomic<uint64_t> n{0};
    std::atomic<uint64_t> own{0};
    std::atomic<double> moved{0}, size{0};
};
constexpr size_t kSites = size_t(1) << 20;  // open addressing: a few hundred thousand float stores in main
constexpr size_t kLast = size_t(1) << 23;   // address -> the instruction and update of its last float store
const char* const g_path = std::getenv("NX_FSTORE_PROBE");
std::atomic<bool> g_on{false};

void dump(const Site* sites) {
    const std::string tmp = std::string(g_path) + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "w");
    if (!f) return;
    std::fprintf(f, "# pc stores own moved size\n");
    for (size_t k = 0; k < kSites; k++)
        if (const uint64_t pc = sites[k].pc.load(std::memory_order_relaxed))
            std::fprintf(f, "%llx %llu %llu %.9g %.9g\n", (unsigned long long)pc,
                         (unsigned long long)sites[k].n.load(std::memory_order_relaxed),
                         (unsigned long long)sites[k].own.load(std::memory_order_relaxed),
                         sites[k].moved.load(std::memory_order_relaxed), sites[k].size.load(std::memory_order_relaxed));
    std::fclose(f);
    std::remove(g_path);
    std::rename(tmp.c_str(), g_path);
}

struct Last {
    std::atomic<uint64_t> key{0};   // address << 32 ^ pc, 0 none
    std::atomic<uint64_t> tick{0};  // nx::fps::tick() of that store
};
Last* last_writer() {  // direct-mapped by address; a racing or colliding store only drops a move
    static Last* const t = new Last[kLast];
    return t;
}

Site* sites() {  // made on the first store, with the thread that starts counting and writes the totals
    static Site* const s = [] {
        Site* t = new Site[kSites];
        const char* from = std::getenv("NX_FSTORE_FROM");
        const auto wait = std::chrono::milliseconds(int64_t((from ? std::atof(from) : 0) * 1000));
        std::thread([t, wait] {
            std::this_thread::sleep_for(wait);
            g_on.store(true, std::memory_order_relaxed);
            for (;;) std::this_thread::sleep_for(std::chrono::seconds(5)), dump(t);
        }).detach();
        return t;
    }();
    return s;
}

}  // namespace

void nx_probe_fstore(uint64_t pc, uint64_t a, uint32_t v) {
    if (!g_path) return;
    Site* const all = sites();
    if (!g_on.load(std::memory_order_relaxed)) return;
    // pc < 2^32 (main's offsets), so address and pc pack in one word; a colliding address only drops a move
    const uint64_t key = a << 32 ^ pc;
    const uint64_t tick = nx::fps::tick();
    Last& l = last_writer()[(a >> 2) & (kLast - 1)];
    const bool own = l.key.exchange(key, std::memory_order_relaxed) == key &&
                     l.tick.exchange(tick, std::memory_order_relaxed) + 1 == tick;
    if (!own) l.tick.store(tick, std::memory_order_relaxed);
    const float was = std::bit_cast<float>(nx::ld<uint32_t>(a)), now = std::bit_cast<float>(v);
    const bool plain = std::fabs(was) < 1e6f && std::fabs(now) < 1e6f;  // NaN fails too
    for (size_t k = (pc >> 2) * 0x9E3779B97F4A7C15ull >> 44;; k = (k + 1) & (kSites - 1)) {
        Site& s = all[k];
        uint64_t have = s.pc.load(std::memory_order_relaxed);
        if (have == 0 && s.pc.compare_exchange_strong(have, pc, std::memory_order_relaxed)) have = pc;
        if (have != pc) continue;
        s.n.fetch_add(1, std::memory_order_relaxed);
        if (own) s.own.fetch_add(1, std::memory_order_relaxed);
        if (own && plain) {
            s.moved.fetch_add(std::fabs(double(now) - double(was)), std::memory_order_relaxed);
            s.size.fetch_add(std::fabs(double(was)), std::memory_order_relaxed);
        }
        return;
    }
}
