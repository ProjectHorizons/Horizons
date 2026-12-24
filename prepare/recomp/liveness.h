// Which registers and flags are still read after a function is called or returns, decided on its code, so that calls and
// returns write only those to the context (regcache.cpp). Two kinds are followed:
// - SCRATCH, x8-x17 and NZCV: a compiler passes nothing in them (x8: where a result goes), but the linker's outlined
//   functions do;
// - OWN, the callee-saved x19-x28 and v8-v15: a function saves its caller's and restores them, which here only copies
//   them through the context and the guest's stack: its caller's are in locals. Again an outlined function may read or
//   change them. So a function's OWN registers are its own: no callee, hook or mod finds a caller's in the context,
//   and a hook in the middle of a function may read that function's but not change them.
#pragma once
#include <cstdint>
#include <unordered_map>

#include "analysis.h"
#include "clobbers.h"

namespace rc {

// Masks as clobbers.h's; bit 18 (x18, the platform's, never followed) for NZCV. Everything outside TRACKED always
// counts as live: hooks and mods may read any argument or result.
constexpr uint64_t NZCV = 1ull << 18, SCRATCH = 0x3FF00ull | NZCV, OWN = 0x1FF80000ull | 0xFFull << 40;
constexpr uint64_t TRACKED = SCRATCH | OWN;

struct Live {
    uint64_t in = 0;       // read by the function, or by what it calls or returns to, before being written
    uint64_t out = 0;      // SCRATCH a direct caller reads after the function returns
    uint64_t call = 0;     // live after some indirect call of the function
    uint64_t changed = 0;  // OWN the function may leave changed (clobbers.h)
    uint64_t private_ = 0; // OWN whose saves in the frame keep a value nobody reads
};
using Liveness = std::unordered_map<uint64_t, Live>;  // by function start: every function

// jobs: its threads (0: one per processor), same result with any
Liveness analyze_liveness(const Analysis& an, const Clobbers& clobbers, const Saves& saves, unsigned jobs = 0);

}  // namespace rc
