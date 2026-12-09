// The game's update rate (docs/FRAME_RATE.md). A game made for 30 updates a second runs k of them in each 1/30 s of
// real time; what it does once per update is scaled where it is applied: an amount per update / k, a count of updates
// x k, and whole systems that must keep the console's pace run on one update of each 1/30 s only. k changes only
// between two updates, on the game's main thread. The generated code reads it too (recompiler rules), so this header
// is part of the game library's ABI (CMakeLists.txt, NX_GAME_ABI).
#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>

namespace nx::fps {

// Written by the main thread between updates, read by any (pool jobs, the present thread): relaxed loads, plain ones
// on x86 and arm64
struct State {
    std::atomic<uint32_t> k{1};     // updates per 1/30 s
    std::atomic<uint64_t> tick{0};  // the update running now, counted from boot
};
// The runtime's (fps.cpp); a game library on Windows gets it through nx_game_bind (game_abi.cpp)
extern State* g_state;

inline int k() { return int(g_state->k.load(std::memory_order_relaxed)); }
inline int rate() { return 30 * k(); }  // updates per second: 30, 60, 120
inline uint64_t tick() { return g_state->tick.load(std::memory_order_relaxed); }
inline bool first_tick() { return tick() % uint64_t(k()) == 0; }  // the first update of each 1/30 s
inline bool last_tick() { return tick() % uint64_t(k()) == uint64_t(k() - 1); }  // the last one
inline uint32_t frames(uint32_t n) { return n * uint32_t(k()); }  // a count of 30 Hz updates in updates
inline float step(float v) { return v / float(k()); }   // an amount per 30 Hz update, per update
// A share r of what is left, taken each 30 Hz update (x += (target - x) * r), per update: the same curve
inline float chase(float r) { return k() == 1 ? r : 1 - std::pow(1 - r, 1.0f / float(k())); }
// A factor r applied each 30 Hz update (x *= r), per update
inline float decay(float r) { return k() == 1 ? r : std::pow(r, 1.0f / float(k())); }

}  // namespace nx::fps
