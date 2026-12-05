// Animal Crossing: New Horizons (01006F8002326000): what the shared runtime needs to know about the game.
// Made for update 3.0.3; the addresses below are its main's. The hooks run in main recompiled with games/acnh/hooks.txt,
// and what runs without a hook is applied only when main is 3.0.3's.
// The game draws through NVN; what we know about it is in docs/ACNH.md.
#include <atomic>
#include <cstdlib>
#include <cstring>

#include <nx/game.h>
#include <nx/guest.h>
#include <nx/runtime.h>

#include "acnh_types.h"
#include "modkit_libs.h"
#include "mods.h"

namespace nx {

void resource_sizes_install(const LoadedModule& main);  // resource_sizes.cpp
void play_report_wait_install(uint64_t main);  // play_report_wait.cpp

const game::Info game::kInfo = {"acnh", "Animal Crossing: New Horizons", 0x01006F8002326000ull,
                                "io.github.projecthorizons", "private/acnh",
                                0 /* main.npdm: no system resource */,
                                // guiTouchManager::update (main+31c3b60) moves every touch 15 up: the UI then hits
                                // what the mouse points at.
                                15};

namespace {

// The engine splits its memory into fixed budgets, a table in main's read-only data (main+0x404d658):
// cSys, cGfx, cRes, cSnd, cScene, cOthers (the last one is created with size 0: whatever is left).
// cSys runs out here before the title (an allocation from AppSysHeap, created last in cSys with "the rest", fails at
// main+1450630): the engine creates task heaps in cSys with "the rest" too and trims them when the task is done, and
// our threads do not run in the console's order, so a heap is created while another is not trimmed yet. 64 MiB move
// from cOthers (a remainder) to cSys. Applied only where the table holds 3.0.3's values and main's code is 3.0.3's
// (budget_build), which also gates the clear-on-bind fix (bind_clears).
struct BudgetTable {
    const char* version;
    uint64_t offset;      // in main
    uint64_t values[6];   // cSys, cGfx, cRes, cSnd, cScene, cOthers
    const char* skip_clear_at;   // clear-on-bind sites whose clears are dropped (lr of the clear call), bind_clears
    const char* clear_once_at;   // and those kept once per frame for each target
    uint64_t code_at;            // the table alone does not tell 3.0.3 from 3.0.2: a word of main's code there
    uint32_t code_word;
};
// The model animation's fmul s8, s1, s0 tells 3.0.3 from 3.0.2, which has the same table at the same address.
constexpr BudgetTable kBudget303 = {"3.0.3", 0x404d658, {0xa8df000, 0x9900000, 0x4a271f8, 0x900000, 0x23d00000,
                                                         0x65e00000},
                                    "37fb50c", "37fb754", 0x38b2b44, 0x1e200828};
constexpr uint64_t kSysExtra = 64ull << 20;

uint64_t main_base() {
    const LoadedModule* m = module_at(find_symbol("nnMain"));
    return m ? m->base : 0;
}

// 3.0.3's budget table when it is in place (read before widen_sys_budget changes it), else null.
const BudgetTable* budget_build() {
    static const BudgetTable* found = [] {
        const LoadedModule* m = module_at(find_symbol("nnMain"));
        if (!m) return static_cast<const BudgetTable*>(nullptr);
        const BudgetTable& b = kBudget303;
        if (b.offset + sizeof b.values > m->size) return static_cast<const BudgetTable*>(nullptr);
        bool same = std::memcmp(as<void>(m->base + b.offset), b.values, sizeof b.values) == 0 &&
                    ld<uint32_t>(m->base + b.code_at) == b.code_word;
        return same ? &b : static_cast<const BudgetTable*>(nullptr);
    }();
    return found;
}

void widen_sys_budget(const BudgetTable& b) {
    auto* table = as<uint64_t>(main_base() + b.offset);
    table[0] = b.values[0] + kSysExtra;
    table[5] = b.values[5] - kSysExtra;
    log("acnh %s: cSys budget %#llx -> %#llx (from cOthers)", b.version, (unsigned long long)b.values[0],
        (unsigned long long)(b.values[0] + kSysExtra));
}

}  // namespace

// The engine's "clear on bind" clears a render target every time a pass binds it: colour from main+37fb50c,
// depth/stencil from main+37fb754 (the lr of each clear call). It keeps a "cleared" bit per target; on the console
// the bit is reset by state the GPU keeps, here every re-bind clears again:
//  - a re-bind of the HDR target wipes the UI captures drawn into it (a black screen): those colour clears are
//    dropped (NX_SKIP_CLEAR_AT);
//  - a re-bind of the scene's depth wipes the depth pre-pass, and the colour pass (depth EQUAL) draws the back wall
//    over the characters: only the first depth clear of each target in a frame is kept (NX_CLEAR_ONCE_AT,
//    runtime/src/nvn/nvn_cmd.cpp).
// Either variable set by hand (empty: off) overrides these.
void bind_clears(const BudgetTable& b) {
#if defined(_WIN32)
    if (!std::getenv("NX_SKIP_CLEAR_AT")) _putenv_s("NX_SKIP_CLEAR_AT", b.skip_clear_at);
    if (!std::getenv("NX_CLEAR_ONCE_AT")) _putenv_s("NX_CLEAR_ONCE_AT", b.clear_once_at);
#else
    setenv("NX_SKIP_CLEAR_AT", b.skip_clear_at, 0);
    setenv("NX_CLEAR_ONCE_AT", b.clear_once_at, 0);
#endif
}

// The job workers (sead threads made by the factory at main+6c5b20, vtable main+4816770) register with Havok on a
// message (calc_, main+6d6514): if the Phive singleton exists (main+5a05378), they call its system's thread setup
// ([[[g]+8]+8]->vtable[0x20]) and keep the answer at this+0x18c (-1 until then, so the next message retries). The
// main thread publishes the singleton (main+3dfc120, in main+3dfc044) and only then builds the system (g->init,
// main+3dfc2a8: the 32 MB PhiveSystemHeap and Havok's memory router) and stores it at g+8. A worker that wakes in
// between loads g+8 = null and faults on address 8. The wakeups come from the job queue (TrySendMessageQueue at
// main+3e42c08: the main thread and the workers wake idle workers); on the console the workers own cores 1 and 2 and
// a stale wakeup is handled at once, here a host thread under load is woken late and lands in that window. Hooked on
// the null check (cbz x8 at main+6d659c, x8 = g): a half-built singleton counts as no singleton, as the game's own
// physics step already does (main+3e01a98 tests g+8).
static void phive_half_built(CPU& c) {
    if (c.x[8] && !as<acnh::Phive>(c.x[8])->system) {
        c.x[8] = 0;
        static std::atomic<int> seen{0};
        if (seen++ < 4) log("acnh: a job worker woke while the Phive singleton is half built: its Havok setup waits");
    }
}
NX_HOOK(0x6d659c, phive_half_built);

void game::after_init() {
    const BudgetTable* b = budget_build();
    if (b) widen_sys_budget(*b);
    else log("acnh: main is not 3.0.3's: its memory budget table is left alone");
    if (b) bind_clears(*b);
    else log("acnh: main is not 3.0.3's: the clear-on-bind fix is left out");
    if (b) play_report_wait_install(main_base());
    else log("acnh: main is not 3.0.3's: the play report wait keeps its half-second sleeps");
    resource_sizes_install(*module_at(main_base()));
    mods_load(b ? b->version : "unknown", main_base(), kModkitLibs, sizeof kModkitLibs / sizeof *kModkitLibs);
}
void game::renderer_start() {}
void game::first_frame() {}

}  // namespace nx
