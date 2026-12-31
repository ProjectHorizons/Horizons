// The write watches (runtime/src/platform/write_watch.cpp): a range (on Windows in MEM_WRITE_WATCH memory, as platform_win.cpp
// reserves the guest's) reports the pages written between takes; elsewhere also those written during one. Built by
// CMake with -DNX_TESTS=ON (ctest). Exit code 0: passed.
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <signal.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

#include "platform/platform.h"

#ifndef _WIN32
static void on_fault(int sig, siginfo_t* info, void*) {
    if (!nx::plat::write_watch_fault(info->si_addr)) signal(sig, SIG_DFL);
}
#endif

int main() {
    using namespace nx::plat;
    int failed = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) std::printf("FAIL: %s\n", what), failed++;
    };
#ifdef _WIN32
    const size_t page = 4096, size = 64 * page;
    auto* mem = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE));
    auto* plain = static_cast<uint8_t*>(VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    check(mem && plain, "allocations");
    if (!mem || !plain) return 1;
#else
    const size_t page = size_t(sysconf(_SC_PAGESIZE)), size = 64 * page;
    struct sigaction sa{};
    sa.sa_sigaction = on_fault, sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, nullptr), sigaction(SIGBUS, &sa, nullptr);
    void* map = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    check(map != MAP_FAILED, "allocation");
    if (map == MAP_FAILED) return 1;
    auto* mem = static_cast<uint8_t*>(map);
#endif
    const uint64_t addr = uint64_t(mem) + 0x100;  // a texture need not start on a page
    uint64_t lo = 0, hi = 0;

#ifdef _WIN32
    check(!write_watch_add(uint64_t(plain), size), "memory without MEM_WRITE_WATCH is refused");
#endif
    check(write_watch_add(addr, size - 0x100), "added");
    check(write_watch_take(addr, &lo, &hi) && lo == 0 && hi == UINT64_MAX, "the first take: written, all of it");
    check(!write_watch_take(addr, &lo, &hi) && lo == 0 && hi == 0, "nothing written since");
    mem[5 * page + 7] = 1, mem[9 * page] = 2;
    check(write_watch_take(addr, &lo, &hi), "a write is seen");
    check(lo == 5 * page - 0x100 && hi == 10 * page - 0x100, "the written pages, relative to the range");
    check(!write_watch_take(addr), "re-armed by the take");
    mem[0] = 3;  // before the range, on its first page
    check(write_watch_take(addr, &lo, &hi) && lo == 0 && hi == page - 0x100, "its first page, clipped to the range");
    write_watch_remove(addr);
    mem[page] = 4;
    check(write_watch_take(addr, &lo, &hi) && lo == 0 && hi == UINT64_MAX, "removed: unknown, written");

#ifndef _WIN32
    // A page written while a take runs: this one or the next reports it.
    std::vector<uint8_t> copy(mem, mem + size);
    write_watch_add(uint64_t(mem), size), write_watch_take(uint64_t(mem));
    auto copy_written = [&] {
        uint64_t from = 0, to = 0;
        if (write_watch_take(uint64_t(mem), &from, &to))
            std::memcpy(&copy[from], mem + from, std::min<uint64_t>(to, size) - from);
    };
    constexpr int kRounds = 2000;
    std::atomic<int> asked{0}, written{0};
    std::thread writer([&] {
        for (int k = 1; k <= kRounds; k++) {
            while (asked < k) std::this_thread::yield();
            for (int n = 0; n < 4; n++) std::memcpy(mem + (k * 7 + n * 13) % 64 * page, &k, sizeof k);
            written = k;
        }
    });
    int lost = 0;
    for (int k = 1; k <= kRounds; k++) {
        asked = k;
        while (written < k) copy_written();
        copy_written();
        lost += std::memcmp(copy.data(), mem, size) != 0;
        std::memcpy(copy.data(), mem, size);
    }
    writer.join();
    check(lost == 0, "a page written during a take is reported");
#endif
    std::printf(failed ? "%d failed\n" : "write_watch: ok\n", failed);
    return failed ? 1 : 0;
}
