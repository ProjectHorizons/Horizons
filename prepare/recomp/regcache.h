// ACNHRecomp's recomp/regcache.py: keeps a function's guest registers (general, vector, NZCV) in C++ locals instead of
// the CPU context, synced around everything that can see the context (calls, syscalls, setjmp, traps, returns).
#pragma once

#include <string>
#include <vector>

#include "clobbers.h"
#include "liveness.h"

namespace rc {

// lines: the function's source lines (the header at header_index); returns the rewritten lines. clobbers: what direct
// calls may change (null: not analyzed, anything). live: which scratch registers and flags calls and returns must
// write to the context (null: not analyzed, all), for the function at start.
std::vector<std::string> regcache_apply(std::vector<std::string> lines, size_t header_index, const Clobbers* clobbers,
                                        const Liveness* live = nullptr, uint64_t start = 0);

}  // namespace rc
