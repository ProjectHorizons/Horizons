// The ring between the replay thread and the Vulkan recorder: every call arrives once, in order and whole, and
// nobody sleeps through a wake-up.
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#include "nvn/replay/nvn_call_ring.h"

using nx::nvn::CallRing;

namespace {

int fails = 0;
uint64_t next = 0, bad = 0;  // the recorder's
std::atomic<bool> stop{false};

struct Call {
    uint64_t number;
    uint32_t n;  // bytes behind it
};

void ran(const uint8_t* p) {
    Call c;
    std::memcpy(&c, p, sizeof c);
    bad += c.number != next++;
    for (uint32_t k = 0; k < c.n; k++) bad += p[sizeof c + k] != uint8_t(c.number + k);
}

void push(CallRing& r, uint64_t number, uint32_t n, bool submit) {
    uint8_t* p = r.reserve(ran, sizeof(Call) + n);
    Call c{number, n};
    std::memcpy(p, &c, sizeof c);
    for (uint32_t k = 0; k < n; k++) p[sizeof c + k] = uint8_t(number + k);
    r.publish(submit);
    if (submit) r.wake();
}

// The recorder gets to the last call by itself.
void arrives(const CallRing& r) {
    const auto t0 = std::chrono::steady_clock::now();
    while (r.tail.load(std::memory_order_acquire) != r.head.load(std::memory_order_relaxed)) {
        if (std::chrono::steady_clock::now() - t0 > std::chrono::seconds(10)) {
            std::printf("the recorder slept through a submit\n"), std::fflush(stdout);
            std::_Exit(1);  // it still sleeps: no join
        }
        std::this_thread::yield();
    }
}

}  // namespace

int main() {
    CallRing r;
    std::vector<uint64_t> memory(256 << 7);
    r.ring = reinterpret_cast<uint8_t*>(memory.data()), r.bytes = memory.size() * 8;
    std::thread recorder([&] { while (!stop) r.run(); });

    std::mt19937 rng(1);
    uint64_t number = 0;
    uint64_t slowest = 0;
    for (int frame = 0; frame < 20000; frame++) {
        // From one call (the recorder is asleep at 16 bytes waiting) to several laps of the ring.
        const int calls = frame % 50 == 0 ? 4000 : int(rng() % 40);
        for (int k = 0; k < calls; k++) push(r, number++, rng() % (rng() % 64 ? 200 : 9000), rng() % 100 == 0);
        const auto t0 = std::chrono::steady_clock::now();
        if (frame & 1) {
            r.drain();
        } else {  // a submit alone wakes the recorder: nothing else would
            push(r, number++, 0, true);
            arrives(r);
        }
        slowest = std::max(slowest, uint64_t((std::chrono::steady_clock::now() - t0).count()));
        if (next != number) fails++;
    }
    // Lone submits aimed at the moment the recorder falls asleep (fewer on a busy machine).
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    for (int k = 0; k < 400000 && std::chrono::steady_clock::now() < until; k++) {
        for (volatile int spin = int(rng() % 1500); spin > 0; spin = spin - 1) {}
        push(r, number++, 0, true);
        arrives(r);
    }
    stop = true;
    push(r, number++, 0, true);
    recorder.join();
    if (bad) std::printf("%llu calls out of order or damaged\n", (unsigned long long)bad), fails++;
    std::printf("%llu calls, slowest drain %.2f ms, %d failures\n", (unsigned long long)number, slowest / 1e6, fails);
    return fails != 0;
}
