// Animal Crossing: New Horizons (01006F8002326000): what the runtime needs to know about the game.
// Made for update 3.0.3; the addresses below are its main's. The hooks run in main recompiled with acnh/hooks.txt,
// and what runs without a hook is applied only when main is 3.0.3's.
// The game draws through NVN; what we know about it is in docs/ACNH.md.
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>

#include <nx/game.h>
#include <nx/guest.h>
#include <nx/runtime.h>

#include "acnh_types.h"
#include "core/config.h"
#include "modkit_libs.h"
#include "mods/mods.h"

namespace nx {

void resource_sizes_install(const LoadedModule& main);  // resource_sizes.cpp
void added_icons_install(uint64_t main);       // added_icons.cpp
void play_report_wait_install(uint64_t main);  // play_report_wait.cpp
void font_swap_install(uint64_t main);         // font_swap.cpp
void edit_mouse_install(uint64_t main);        // edit_mouse.cpp
void actor_stages_install(uint64_t main);      // actor_stages.cpp
void furniture_cells_install(uint64_t main);   // furniture_cells.cpp
void player_actions_install(uint64_t main);    // fps.cpp
void smaa_install(uint64_t main);              // smaa.cpp
void online_install(uint64_t main);            // online.cpp
void audio_mute_install(uint64_t main);        // audio_mute.cpp
void switch_player_install(uint64_t main);     // switch_player.cpp
void text_entry_install(uint64_t main);        // text_entry.cpp
void load_waits_install(uint64_t main);        // load_waits.cpp
void structure_area_install(uint64_t main);    // structure_area.cpp
void load_trace_install(uint64_t main);        // load_trace.cpp
void sdk_crypto_install();                     // runtime/src/sdk_crypto.cpp
namespace nvn {
void uw_install(uint64_t main);  // nvn_ultrawide.cpp
}

const game::Info game::kInfo = {"acnh", "Animal Crossing: New Horizons", 0x01006F8002326000ull};

namespace {

// The engine splits its memory into fixed budgets, a table in main's read-only data (main+0x404d658):
// cSys, cGfx, cRes, cSnd, cScene, cOthers (the last one is created with size 0: whatever is left).
// cSys runs out here before the title (an allocation from AppSysHeap, created last in cSys with "the rest", fails at
// main+1450630): the engine creates task heaps in cSys with "the rest" too and trims them when the task is done, and
// our threads do not run in the console's order, so a heap is created while another is not trimmed yet. 64 MiB move
// from cOthers (a remainder) to cSys. Applied only where the table holds 3.0.3's values and main's code is 3.0.3's
// (budget_build).
struct BudgetTable {
    const char* version;
    uint64_t offset;      // in main
    uint64_t values[6];   // cSys, cGfx, cRes, cSnd, cScene, cOthers
    uint64_t code_at;            // the table alone does not tell 3.0.3 from 3.0.2: a word of main's code there
    uint32_t code_word;
};
// The model animation's fmul s8, s1, s0 tells 3.0.3 from 3.0.2, which has the same table at the same address.
constexpr BudgetTable kBudget303 = {"3.0.3", 0x404d658, {0xa8df000, 0x9900000, 0x4a271f8, 0x900000, 0x23d00000,
                                                         0x65e00000},
                                    0x38b2b44, 0x1e200828};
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

// The game's own resolution table (3.0.3: main+0x4076728): {width, height} floats, 960x540, 1280x720, 1600x900,
// 1920x1080, 2560x1440, 3840x2160. It renders handheld at entry 1 and docked at entry 3 (main+1527ebc), and its
// render targets, the frame's crop and the window follow them. With the Metal backend ([video] backend = metal) the
// Vulkan path's own scaling (nvn_ultrawide.cpp) is not there, so video.resolution's rows ("540") go in these two
// entries instead: the game draws fewer pixels itself and nxnative scales its picture up to the screen.
constexpr uint64_t kResolutionTable = 0x4076728;

void metal_render_rows(uint64_t main) {  // 3.0.3 only
    const char* be = std::getenv("NX_GPU_BACKEND");
    if (!be || std::strcmp(be, "metal") != 0) return;
    const int rows = std::atoi(config_get("video.resolution").c_str());
    if (rows < 360 || rows > 2160) return;  // "native" / "auto": the game's own sizes
    static const float kTable[12] = {960, 540, 1280, 720, 1600, 900, 1920, 1080, 2560, 1440, 3840, 2160};
    float* t = as<float>(main + kResolutionTable);
    if (std::memcmp(t, kTable, sizeof kTable) != 0) {
        log("acnh: Metal backend: the game's resolution table is not at main+%#llx: video.resolution left out",
            (unsigned long long)kResolutionTable);
        return;
    }
    const float h = float(rows), w = std::round(h * 16.0f / 9.0f / 2.0f) * 2.0f;
    if (h < 720) t[2] = w, t[3] = h;   // handheld
    if (h < 1080) t[6] = w, t[7] = h;  // docked
    log("acnh: Metal backend: the game renders at %.0fx%.0f (video.resolution)", w, h);
}

}  // namespace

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
    if (b) play_report_wait_install(main_base());
    else log("acnh: main is not 3.0.3's: the play report wait keeps its half-second sleeps");
    if (b) font_swap_install(main_base());
    else log("acnh: main is not 3.0.3's: the button icons stay the boot ones");
    if (b) edit_mouse_install(main_base());
    else log("acnh: main is not 3.0.3's: decorating with the mouse is off");
    if (b) smaa_install(main_base());
    if (b) actor_stages_install(main_base());
    if (b) furniture_cells_install(main_base());
    if (b) player_actions_install(main_base());
    if (b) metal_render_rows(main_base());
    resource_sizes_install(*module_at(main_base()));
    if (b) added_icons_install(main_base());
    else log("acnh: main is not 3.0.3's: icons that mods add do not show");
    if (b) online_install(main_base());
    else log("acnh: main is not 3.0.3's: joining and opening the gate from Discord are off");
    if (b) audio_mute_install(main_base());
    else log("acnh: main is not 3.0.3's: muting music, effects or dialog is off");
    if (b) switch_player_install(main_base());
    if (b) load_waits_install(main_base());
    else log("acnh: main is not 3.0.3's: loads keep the game's fixed waits");
    sdk_crypto_install();
    if (b) structure_area_install(main_base());
    if (b) load_trace_install(main_base());
    if (b) text_entry_install(main_base());
    else log("acnh: main is not 3.0.3's: keys that type wait before they press a button");
    if (b) nvn::uw_install(main_base());
    else log("acnh: main is not 3.0.3's: wide pictures keep clips past 16:9 empty, name balloons at its edge and objects at "
             "their sides missing");
    mods_load(b ? b->version : "unknown", main_base(), kModkitLibs, sizeof kModkitLibs / sizeof *kModkitLibs);
}

}  // namespace nx
