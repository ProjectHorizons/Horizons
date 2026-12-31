// The mods' hooks on the game's functions (mods.h). A mod may be loaded while the game runs: a new map takes the place of
// one that threads may read, which is kept.
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <unordered_map>

#include <nx/runtime.h>

#include "mods/mods.h"
#include "platform/platform.h"

namespace nx {

namespace {
struct Detour {
    DetourFn fn;
    Fn original;
    int slot;
};
using Detours = std::unordered_map<uint64_t, Detour>;
std::atomic<const Detours*> g_detours{new Detours};
thread_local uint64_t t_past_detour = 0;  // the function call_past_detour is calling
}  // namespace

bool set_detour(uint64_t address, DetourFn fn, int slot) {
    const LoadedModule* lm = module_at(address);
    if (!lm) return false;

    const ModuleInfo* mi = lm->info;
    const uint64_t off = address - lm->base;
    const FuncEntry* end = mi->funcs + mi->func_count;
    auto from = [&](uint64_t offset) {
        return std::lower_bound(mi->funcs, end, offset, [](const FuncEntry& e, uint64_t o) { return e.offset < o; });
    };
    const FuncEntry* f = from(off);
    if (f == end || f->offset != off) return false;

    auto* all = new Detours(*g_detours.load());
    (*all)[address] = {fn, f->fn, slot};
    g_detours.store(all, std::memory_order_release);
    const uint64_t block = off / mi->hooked_block;
    mi->hooked[block][f - from(block * mi->hooked_block)] = 1;
    return true;
}

bool has_detour(uint64_t address) { return g_detours.load(std::memory_order_acquire)->contains(address); }

void call_past_detour(CPU& c, uint64_t address, Fn fn) {
    t_past_detour = address;
    fn(c);
}

void call_past_gate(CPU& c, uint64_t address) {
    if (g_detours.load(std::memory_order_acquire)->contains(address)) t_past_detour = address;
    call(c, address);
}

}  // namespace nx

// Called by the generated code at the start of a function with its hooked flag on: true when the detour ran instead.
NX_GAME_API bool nx_detour(nx::CPU& c, uint64_t pc) {
    if (nx::t_past_detour == pc) {
        nx::t_past_detour = 0;
        return false;
    }
    const nx::Detours& all = *nx::g_detours.load(std::memory_order_acquire);
    const auto d = all.find(pc);
    if (d == all.end()) return false;  // its flag was seen before it was
    d->second.fn(c, pc, d->second.original, d->second.slot);
    return true;
}
