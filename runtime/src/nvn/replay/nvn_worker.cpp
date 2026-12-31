// The replay thread (NX_REPLAY_THREAD=1 turns it on). Like a real GPU, submits and presents go to a queue that one
// host thread replays in order, so game logic, recording, replay and GPU can overlap; the game only waits where NVN
// makes it wait: nvnSyncWait on a fenced sync, nvnQueueFinish, memory pool invalidation and finalization, and a
// present queue at most two presents deep.
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

#include "nvn/api/nvn.h"
#include "platform/platform.h"

namespace nx {
void cpu_profile_register(const char* name);  // cpu_profile.cpp
}

namespace nx::nvn {

namespace {

std::mutex g_lock;
std::condition_variable g_cv, g_done_cv;
std::deque<std::pair<uint64_t, std::function<void()>>> g_jobs;
uint64_t g_enqueued = 0, g_done = 0;
bool g_started = false;

bool enabled() {
    static const bool on = [] {
        // Off unless NX_REPLAY_THREAD=1: with the replay a frame behind, render passes ended by target changes
        // multiplied and it ran slower.
        const char* e = std::getenv("NX_REPLAY_THREAD");
        return e && e[0] == '1';
    }();
    return on;
}

void run() {
    plat::set_thread_name("nvn replay");
    cpu_profile_register("replay");
    for (;;) {
        std::pair<uint64_t, std::function<void()>> job;
        {
            std::unique_lock lk(g_lock);
            g_cv.wait(lk, [] { return !g_jobs.empty(); });
            job = std::move(g_jobs.front());
            g_jobs.pop_front();
        }
        job.second();
        {
            std::lock_guard lk(g_lock);
            g_done = job.first;
        }
        g_done_cv.notify_all();
    }
}

}  // namespace

uint64_t worker_run(std::function<void()> job) {
    if (!enabled()) {
        job();
        return 0;
    }
    uint64_t serial;
    {
        std::lock_guard lk(g_lock);
        if (!g_started) {
            g_started = true;
            std::thread(run).detach();
        }
        serial = ++g_enqueued;
        g_jobs.push_back({serial, std::move(job)});
    }
    g_cv.notify_one();
    return serial;
}

void worker_wait(uint64_t serial) {
    if (!serial) return;
    std::unique_lock lk(g_lock);
    g_done_cv.wait(lk, [&] { return g_done >= serial; });
}

uint64_t worker_last() {
    std::lock_guard lk(g_lock);
    return g_enqueued;
}

void worker_finish() { worker_wait(worker_last()); }

}  // namespace nx::nvn
