// Kernel objects shared by kernel.cpp and ipc.cpp.
#pragma once

#include <condition_variable>
#include <cstring>
#include <memory>
#include <vector>
#include <string>
#include <thread>
#include <type_traits>

#include <nx/runtime.h>

#include "platform/platform.h"

namespace nx {

// Whether a thread may watch for something for a moment before it sleeps. Not on phones: it costs battery.
inline bool cores_to_spare() {
#if defined(__ANDROID__) || NX_IOS
    return false;
#else
    static const bool spare = std::thread::hardware_concurrency() >= 6;
    return spare;
#endif
}

// Watches for up to `ns`. False once `holds` ends.
template <class F>
bool spin_while(F holds, uint64_t ns = 5'000) {
    const uint64_t end = plat::monotonic_ns() + ns;
    for (int k = 1; holds(); k++) {
#if defined(__x86_64__) || defined(_M_X64)
        __builtin_ia32_pause();
#elif defined(__aarch64__)
        asm volatile("yield" ::: "memory");
#endif
        if (k % 16 == 0 && plat::monotonic_ns() > end) return holds();
    }
    return false;
}

struct KObject {
    virtual ~KObject() = default;
    virtual bool signaled() const { return false; }
    virtual void consume() {}
};

struct KThread : KObject {
    std::weak_ptr<KThread> self;
    uint32_t handle = 0;
    uint64_t id = 0;
    CPU ctx{};
    uint64_t tls = 0;
    uint64_t entry = 0;
    int64_t host_tid = 0;
    uint64_t last_yield = 0;  // svcSleepThread(0) back-off
    uint32_t yields = 0;
    uint64_t last_tick_call = 0;  // nn::os::GetSystemTick back-off
    uint32_t tick_spins = 0;
    int prio = 44, core = 0;
    bool started = false, exited = false, cancel = false;
    // wait state (under the kernel lock)
    std::atomic<bool> wake{false};
    bool watching = false;  // block() still looks at `wake`: no notify needed
    uint32_t wait_result = 0;
    uint64_t wait_mutex = 0, wait_key = 0, wait_addr = 0;
    uint32_t wait_tag = 0;
    const std::vector<std::shared_ptr<KObject>>* sync_objs = nullptr;  // what WaitSynchronization waits for
    std::condition_variable_any cv;  // this thread's own wake-up (with the kernel lock)
    bool signaled() const override { return exited; }
};

struct EventState {
    bool signaled = false;
};

struct KEvent : KObject {
    std::shared_ptr<EventState> state;
    bool signaled() const override { return state->signaled; }
};

struct KSharedMemory : KObject {
    uint64_t size = 0;
    uint64_t host = 0;  // backing memory the service writes to (kernel region)
    std::string name;
};

struct KTransferMemory : KObject {
    uint64_t addr = 0, size = 0;
};

void hle_lock_mutex(CPU& c);  // nn::os::LockMutex
void hle_unlock_mutex(CPU& c);

uint32_t handle_add(std::shared_ptr<KObject> o);
enum class EventClear : uint64_t { Manual = 0, Auto = 1 };  // nn::os::EventClearMode
// `call`, which calls guest functions, with x0 to x30 back as they were after it. Not when it throws: a guest longjmp
// or a thread's end has set the registers it goes on with.
template <class Call>
auto keep_registers(CPU& c, Call&& call) {
    uint64_t saved[31];
    std::memcpy(saved, c.x, sizeof saved);
    if constexpr (std::is_void_v<decltype(call())>) {
        call();
        std::memcpy(c.x, saved, sizeof saved);
    } else {
        const auto result = call();
        std::memcpy(c.x, saved, sizeof saved);
        return result;
    }
}
// nn::os::AttachSystemEvent: the game's `event` (a SystemEventType*) gets new handles of `state`. The registers stay.
void attach_system_event(CPU& c, uint64_t event, std::shared_ptr<EventState> state, EventClear clear = EventClear::Auto);
std::shared_ptr<KObject> handle_get(uint32_t h);
void handle_close(uint32_t h);
void notify_all();
KThread* self_thread();
void run_game();  // main.cpp: boot() and the game, on the thread the platform's entry point made for it
void backtrace(CPU& c);
void log_guest(CPU& c);  // its registers, then backtrace
bool vm_readable(uint64_t addr, uint64_t size);  // memory.cpp: wholly in mapped guest memory with read access
uint64_t heap_size();  // svcSetHeapSize's current size

// svc_process.cpp
uint64_t get_info(uint32_t type, uint32_t handle, uint64_t sub, uint32_t& rc);
uint32_t set_thread_core_mask(uint32_t handle, int32_t ideal, uint64_t mask);
uint32_t map_transfer_memory(uint32_t handle, uint64_t addr, uint64_t size);
uint32_t unmap_transfer_memory(uint32_t handle, uint64_t addr, uint64_t size);
// Initial static TLS of main (its .tdata), copied to tp+0x10 of every thread created afterwards.
void set_tls_template(uint64_t start, uint64_t end);
void init_tls_block(uint64_t block);

// ipc.cpp
uint32_t ipc_connect(const char* port, uint64_t* out_handle);
uint32_t ipc_request(CPU& c, uint32_t handle, uint64_t buf, uint64_t size);
uint32_t map_shared_memory(KSharedMemory& s, uint64_t addr, uint64_t size);

}  // namespace nx
