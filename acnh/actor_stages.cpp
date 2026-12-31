// The actors' update stages without their meetings. The game updates its actors on three threads, group by group: no
// actor may start before the groups ahead of its own have ended. The game keeps that by having all three threads meet
// twice at every change of group, so each one waits for the slowest to wake. Here a thread waits only while an actor of
// an earlier group still runs. The end of a stage stays the game's own. NX_ACTOR_STAGES=0: the game's way.
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <mutex>

#include <nx/guest.h>
#include <nx/runtime.h>

#include "acnh_types.h"
#include "core/kernel.h"
#include "mods/mods.h"

namespace nx {

namespace {

constexpr uint64_t kStageWorker = 0x6410b0;  // what each of the three threads runs, x0 = the ActorManager
constexpr uint64_t kUpdateActor = 0x5faa20;  // (actor, stage)

uint64_t g_update_actor;
std::atomic<int32_t> g_done{0};  // actors of this stage that have ended
std::atomic<int32_t> g_left{0};  // threads that found no more of them

constexpr int32_t kNobody = std::numeric_limits<int32_t>::max();
std::mutex g_mutex;
std::condition_variable g_ended;
std::atomic<int32_t> g_wake_at{kNobody};  // the least g_done a sleeping thread waits for

void wait_for(int32_t done) {
    auto running = [&] { return g_done.load() < done; };
    if (!running() || (cores_to_spare() && !spin_while(running, 30'000))) return;
    std::unique_lock lk(g_mutex);
    for (;;) {
        if (done < g_wake_at.load()) g_wake_at = done;
        if (!running()) return;
        g_ended.wait(lk);
    }
}

void one_done() {
    if (g_done.fetch_add(1) + 1 < g_wake_at.load()) return;
    {
        std::lock_guard lk(g_mutex);
        g_wake_at = kNobody;  // who still waits says so again
    }
    g_ended.notify_all();
}

void stage_worker(CPU& c, uint64_t address, Fn original, int) {
    const uint64_t self = c.x[0];
    auto* m = as<acnh::ActorManager>(self);
    const uint32_t stage = m->stage;
    if (stage == 0 || stage >= std::size(m->stage_ends)) return call_past_detour(c, address, original);  // 0 has no groups

    const int32_t count = m->actor_count;
    int32_t* next = &m->next_actor;  // std::atomic_ref is missing from the NDK's libc++
    int32_t before = -1, group_start = 0;  // the actor this thread had before; where its group starts
    for (int32_t i; (i = __atomic_fetch_add(next, 1, __ATOMIC_SEQ_CST)) < count; before = i) {
        const int32_t group = m->actors[i]->group;
        int32_t start = i;
        while (start > before + 1 && m->actors[start - 1]->group == group) start--;
        if (start > before + 1 || before < 0 || m->actors[before]->group != group) group_start = start;
        wait_for(group_start);
        c.x[0] = reinterpret_cast<uint64_t>(m->actors[i]);
        c.x[1] = stage;
        call(c, g_update_actor);
        one_done();
    }
    // The last one leaves the counts ready before any thread can pass the stage's end
    if (g_left.fetch_add(1) + 1 == m->stage_ends[stage].threads) g_left = 0, g_done = 0;
    // Past what the game's loop takes (two more than there are): only its end is left to run
    __atomic_fetch_add(next, 2, __ATOMIC_SEQ_CST);
    c.x[0] = self;
    call_past_detour(c, address, original);
}

}  // namespace

void actor_stages_install(uint64_t main) {  // game.cpp, 3.0.3 only
    if (const char* e = std::getenv("NX_ACTOR_STAGES"); e && *e == '0') return;
    g_update_actor = main + kUpdateActor;
    if (!set_detour(main + kStageWorker, stage_worker, 0))
        log("acnh: no actor stages at main+%llx", (unsigned long long)kStageWorker);
}

}  // namespace nx
