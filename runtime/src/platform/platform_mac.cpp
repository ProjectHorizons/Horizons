// macOS host (Apple silicon): memory (mmap at fixed addresses), pthreads, a signal crash handler and main(). The
// window (a Metal layer for MoltenVK), input, audio, the game's thread and the event loop are platform_sdl.cpp's.
//
// Data: NX_DATA_ROOT or "private/acnh": analysis/{main,sdk}.bin, extract/romfs, user/.
// Settings: NX_<KEY> environment variables, as on Windows.
//
// iOS (NX_IOS) uses this file too: SDL3 runs UIKit there and calls main (SDL_main.h). The data folder is the app's
// Documents (the Files app shows it), the window always fills the screen in landscape, MoltenVK is the app's
// Frameworks/MoltenVK.framework, the guest's memory is one block (memory.cpp) and the game library is in the app's
// Frameworks (game_folder.cpp). Going to the background counts as minimized: iOS stops apps that draw there.
#include <dlfcn.h>
#include <pthread.h>
#include <cstdlib>
#include <mach/mach.h>
#if !NX_IOS
#include <mach/mach_vm.h>
#endif
#include <mach/thread_switch.h>
#include <pthread/qos.h>
#include <sched.h>
#include <signal.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>
#if NX_IOS
#include <SDL3/SDL_main.h>  // main below becomes SDL_main, which SDL calls once UIKit is up
#endif

#include <nx/runtime.h>

#include "core/kernel.h"
#include "core/config.h"
#include "diag/bug_report.h"
#include "platform/platform.h"
#include "platform/platform_sdl.h"
#include "util/env.h"
#if NX_METAL
#include "mtl/mtl_shaders.h"
#endif
#if NX_IOS
#include "mtl/nxn_bridge.h"
#endif

namespace nx {
void cpu_profile_register(const char* name);  // cpu_profile.cpp
}

namespace nx::plat {

// ---- memory ---------------------------------------------------------------------------------------------------

// No MAP_FIXED_NOREPLACE on Darwin: ask for the address as a hint and give it back if the kernel chose another.
// macOS 27 ignores mmap's address hint below 0x70_0000_0000 (the mapping lands up there), and MAP_FIXED would
// silently replace whatever is already mapped. mach_vm_allocate with VM_FLAGS_FIXED takes the exact range or fails
// when any of it is in use.
bool reserve(uint64_t addr, uint64_t size) {
#if NX_IOS
    // Not used for the guest on iOS (one block, memory.cpp): the address as a hint, given back if not taken.
    void* p = mmap(reinterpret_cast<void*>(addr), size, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (p == MAP_FAILED) return false;
    if (uint64_t(p) != addr) {
        munmap(p, size);
        return false;
    }
    return true;
#else
    mach_vm_address_t a = addr;
    if (mach_vm_allocate(mach_task_self(), &a, size, VM_FLAGS_FIXED) != KERN_SUCCESS) {
        mach_vm_address_t r = addr;  // name what is in the way (svcs and the guest layout are in runtime.h)
        mach_vm_size_t rs = 0;
        vm_region_basic_info_data_64_t info;
        mach_msg_type_number_t n = VM_REGION_BASIC_INFO_COUNT_64;
        mach_port_t obj;
        if (mach_vm_region(mach_task_self(), &r, &rs, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &n, &obj) ==
            KERN_SUCCESS)
            nx::log("memory: %llx (+%llx) overlaps a mapping at %llx (+%llx)", (unsigned long long)addr,
                    (unsigned long long)size, (unsigned long long)r, (unsigned long long)rs);
        return false;
    }
    if (mprotect(reinterpret_cast<void*>(addr), size, PROT_NONE) != 0) {
        mach_vm_deallocate(mach_task_self(), addr, size);
        return false;
    }
    return true;
#endif
}

// ---- threads and time -----------------------------------------------------------------------------------------

struct ThreadStart {
    ThreadFn fn;
    void* arg;
};

static void* thread_entry(void* p) {
    ThreadStart s = *static_cast<ThreadStart*>(p);
    delete static_cast<ThreadStart*>(p);
    // The game's threads (render, jobs, audio) are latency critical: default QoS lets macOS run them on the M1's
    // efficiency cores and stretch their sleeps and wakeups.
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    s.fn(s.arg);
    return nullptr;
}

void start_thread(ThreadFn fn, void* arg, size_t stack_size) {
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, (stack_size + 0x3FFF) & ~size_t(0x3FFF));
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    pthread_create(&t, &a, thread_entry, new ThreadStart{fn, arg});
    pthread_attr_destroy(&a);
}

void exit_thread() { pthread_exit(nullptr); }
void exit_process(int code) { _exit(code); }

void sleep_ns(int64_t ns) {
    timespec ts{time_t(ns / 1000000000), long(ns % 1000000000)};
    nanosleep(&ts, nullptr);
}

// macOS sched_yield drops the caller to priority 0 for a while, costly for a game that yields after every job item.
// thread_switch with no hint gives the core to another ready thread without that penalty. NX_YIELD=sched: sched_yield.
void yield() {
    static const bool sched = [] {
        const char* e = std::getenv("NX_YIELD");
        return e && std::strcmp(e, "sched") == 0;
    }();
    if (sched)
        sched_yield();
    else
        thread_switch(MACH_PORT_NULL, SWITCH_OPTION_NONE, 0);
}
void set_thread_name(const char* name) { pthread_setname_np(name); }  // Darwin: the calling thread only

int64_t current_thread_id() {
    uint64_t tid = 0;
    pthread_threadid_np(nullptr, &tid);
    return int64_t(tid);
}

bool profile(const int64_t*, const uint64_t* const*, size_t, int, const std::string&) { return false; }  // use Instruments

uint64_t monotonic_ns() { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

uint64_t wait_vblank() { return 0; }  // no display vblank to wait on here: hle_vi.cpp keeps its timed tick

}  // namespace nx::plat

// ---- per-thread CPU (NX_THREAD_CPU=<seconds>) ---------------------------------------------------------------------
// Every that many seconds, the threads that used the most CPU over the interval, by name, as a share of one core:
// what the process spends, where (the replay, the game's threads, Metal's, the audio...), to cut its heat.
namespace {
void thread_cpu_watch() {
    const int every = nx::env_int("NX_THREAD_CPU");
    if (every <= 0) return;
    std::thread([every] {
        pthread_setname_np("thread cpu");
        std::map<uint64_t, double> last;
        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(every));
            thread_act_array_t threads = nullptr;
            mach_msg_type_number_t n = 0;
            if (task_threads(mach_task_self(), &threads, &n) != KERN_SUCCESS) continue;
            std::vector<std::pair<double, std::string>> rows;
            std::map<uint64_t, double> now;
            double total = 0;
            for (mach_msg_type_number_t k = 0; k < n; k++) {
                thread_basic_info_data_t bi{};
                mach_msg_type_number_t c = THREAD_BASIC_INFO_COUNT;
                thread_identifier_info_data_t ii{};
                mach_msg_type_number_t ic = THREAD_IDENTIFIER_INFO_COUNT;
                if (thread_info(threads[k], THREAD_BASIC_INFO, thread_info_t(&bi), &c) == KERN_SUCCESS &&
                    thread_info(threads[k], THREAD_IDENTIFIER_INFO, thread_info_t(&ii), &ic) == KERN_SUCCESS) {
                    const double t = bi.user_time.seconds + bi.user_time.microseconds / 1e6 + bi.system_time.seconds +
                                     bi.system_time.microseconds / 1e6;
                    now[ii.thread_id] = t;
                    auto it = last.find(ii.thread_id);
                    const double d = it == last.end() ? 0 : t - it->second;
                    char name[64] = {};
                    if (pthread_t pt = pthread_from_mach_thread_np(threads[k])) pthread_getname_np(pt, name, sizeof name);
                    if (!name[0]) std::snprintf(name, sizeof name, "tid %llu", (unsigned long long)ii.thread_id);
                    rows.push_back({d, name});
                    total += d;
                }
                mach_port_deallocate(mach_task_self(), threads[k]);
            }
            vm_deallocate(mach_task_self(), vm_address_t(threads), n * sizeof(thread_act_t));
            last = std::move(now);
            std::sort(rows.begin(), rows.end(), [](auto& a, auto& b) { return a.first > b.first; });
            std::string out;
            for (size_t k = 0; k < rows.size() && k < 12; k++) {
                char b[96];
                std::snprintf(b, sizeof b, "%s%s %.0f%%", k ? ", " : "", rows[k].second.c_str(), 100.0 * rows[k].first / every);
                out += b;
            }
            nx::log("thread cpu: %.0f%% of a core over %d s: %s", 100.0 * total / every, every, out.c_str());
        }
    }).detach();
}
}  // namespace

#if NX_IOS
namespace nx::nvn { void vk_background(bool entering); }  // nvn_vk.cpp
extern "C" void dm_gfx_suspend(int on);  // nxnative (Metal backend): drains and pauses its GPU work

namespace {
// SDL calls an event watch inside UIKit's own callback (the event queue is read too late: iOS may have suspended
// the app by then, and GPU work queued in the background is fatal).
bool SDLCALL app_lifecycle(void*, SDL_Event* e) {
    if (e->type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
        nx::plat::window_in_background();
        if (nx::nxn::active()) dm_gfx_suspend(1);
        else nx::nvn::vk_background(true);
    } else if (e->type == SDL_EVENT_DID_ENTER_FOREGROUND) {
        if (nx::nxn::active()) dm_gfx_suspend(0);
        else nx::nvn::vk_background(false);
    }
    return true;
}
}  // namespace
#endif

// ---- crash handler and entry ----------------------------------------------------------------------------------

namespace {

void crash_handler(int sig, siginfo_t* info, void* uc) {
    if ((sig == SIGSEGV || sig == SIGBUS) && nx::plat::write_watch_fault(info->si_addr)) return;  // write_watch.cpp
#if NX_IOS
    // The Metal backend's write-protected texture pages (nxnative's nvn_dirty.c): a store into one marks it written and
    // makes it writable, and the store retries. ESR's WnR bit: a write.
    if (sig == SIGSEGV || sig == SIGBUS) {
        const uint64_t esr = static_cast<ucontext_t*>(uc)->uc_mcontext->__es.__esr;
        if (nx::nxn::fault(info->si_addr, (esr >> 6) & 1, uc)) return;
    }
#endif
    const auto* m = static_cast<ucontext_t*>(uc)->uc_mcontext;
    Dl_info d{};
    uint64_t pc = m->__ss.__pc;
    dladdr(reinterpret_cast<void*>(pc), &d);
    nx::log("CRASH: signal %d at %s+%llx, data address %llx", sig, d.dli_fname ? d.dli_fname : "?",
            (unsigned long long)(pc - uint64_t(d.dli_fbase)), (unsigned long long)uint64_t(info->si_addr));
    nx::log_guest(nx::current_cpu());
    nx::log_recent_files();
    signal(sig, SIG_DFL);
    raise(sig);
}

}  // namespace

int main(int argc, char** argv) {
    // acnh <game folder>: the prepared game folder (else NX_DATA_ROOT, else the setup's data folder)
    if (argc > 1) setenv("NX_DATA_ROOT", argv[1], 1);
#if NX_IOS
    // The app's Documents folder (shared in the Files app, Info.plist): romfs, spirv, config.ini, mods, user saves.
    if (const char* home = std::getenv("HOME")) setenv("NX_DATA_ROOT", (std::string(home) + "/Documents").c_str(), 0);
#endif
    nx::config_apply();  // config.ini -> NX_* defaults, before anything reads them (config.h)
#if NX_METAL
    nx::mtl::shader_check_start();  // [debug] metal_check = on only
#endif
    if (nx::report_mode()) return 0;
    // The launcher's shader cache builder (nvn_pipeline_builder.cpp): the game's device on a hidden window, no game.
    if (std::getenv("NX_BUILD_PIPELINES")) setenv("NX_HEADLESS", "1", 1);
    struct sigaction sa{};
    sa.sa_sigaction = crash_handler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGSEGV, &sa, nullptr);
    sigaction(SIGBUS, &sa, nullptr);
    sigaction(SIGILL, &sa, nullptr);
    sigaction(SIGFPE, &sa, nullptr);

    // MoltenVK encodes the Metal commands of a vkQueueSubmit inside the call. Its own dispatch queue (=0) takes the
    // encoding off the replay thread, but crashed MoltenVK 1.4.2 within minutes (in MVKAttachmentDescription, on its
    // encoding thread). Set before the Vulkan library loads; an MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS in the environment
    // wins.
    setenv("MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS", "1", 0);
    // Descriptor sets as Metal argument buffers (MoltenVK's default) cost the replay milliseconds a frame for the same
    // picture. Off; an MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS set wins.
    setenv("MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS", "0", 0);
    // A release package: the Vulkan loader and MoltenVK beside the player (tools/release/package_release_mac.sh), before any
    // installed ones. A VK_DRIVER_FILES or SDL_VULKAN_LIBRARY in the environment wins.
#if NX_IOS
    // MoltenVK is the Vulkan library itself (no loader, no ICD file), in the app's Frameworks: a framework or a plain
    // dylib, as its release packs it (package_ipa.sh).
    if (const char* base = SDL_GetBasePath()) {
        for (const char* rel : {"Frameworks/MoltenVK.framework/MoltenVK", "Frameworks/libMoltenVK.dylib"}) {
            const std::string lib = std::string(base) + rel;
            if (access(lib.c_str(), R_OK) == 0) {
                setenv("SDL_VULKAN_LIBRARY", lib.c_str(), 0);
                break;
            }
        }
    }
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    // Fingers go to the drawn touch controls (platform_ios_touch.cpp), not to SDL's mouse: a finger on a button must not
    // also touch the game's screen.
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "2");  // the first swipe up only shows it: no leaving by accident
    SDL_SetHint(SDL_HINT_AUDIO_CATEGORY, "playback");     // sound with the silent switch on, like a game
#else
    if (const char* base = SDL_GetBasePath()) {
        // Inside ProjectHorizons.app the libraries are in Contents/MacOS with the player, the ICD file in
        // Contents/Resources (SDL's base there); in a plain folder both are beside the player.
        std::string dir = base;
        if (const size_t r = dir.rfind("/Contents/Resources/"); r != std::string::npos && r + 20 == dir.size())
            dir = dir.substr(0, r) + "/Contents/MacOS/";
        const std::string loader = dir + "libvulkan.1.dylib", icd = std::string(base) + "MoltenVK_icd.json";
        if (access(loader.c_str(), R_OK) == 0 && access(icd.c_str(), R_OK) == 0) {
            setenv("SDL_VULKAN_LIBRARY", loader.c_str(), 0);
            setenv("VK_DRIVER_FILES", icd.c_str(), 0);
        }
    }
#endif
    if (!nx::plat::sdl_start()) return 1;
#if NX_IOS
    SDL_AddEventWatch(app_lifecycle, nullptr);
#endif
    thread_cpu_watch();  // NX_THREAD_CPU
    pthread_setname_np("events");        // the Cocoa main thread (NX_THREAD_CPU names it)
    nx::cpu_profile_register("events");  // NX_CPU_PROFILE (cpu_profile.cpp)
    return nx::plat::sdl_run_game();
}
