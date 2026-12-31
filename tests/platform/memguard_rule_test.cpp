// When the Android memory guard ends the game (runtime/src/platform/memguard_rule.h). Numbers in MB. Exit code 0: passed.
#include "platform/memguard_rule.h"

#include <cstdio>

int main() {
    using namespace nx::plat;
    int failed = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) std::printf("FAIL: %s\n", what), failed++;
    };
    const uint64_t limit = 2133;  // 60% of a Galaxy A03's RAM
    const SystemMemory loading{3555, 488, 4096, 2649}, full{3555, 150, 4096, 200}, no_swap{3555, 150, 0, 0};
    check(!memory_guard_stops(2191, limit, false, loading), "loading the island: over the limit, the phone has room");
    check(memory_guard_stops(4000, limit, false, full), "a leak that filled RAM and swap");
    check(!memory_guard_stops(2000, limit, false, full), "another app's leak, the game under its limit");
    check(memory_guard_stops(2191, limit, false, no_swap), "no swap: RAM alone decides");
    check(!memory_guard_stops(2191, limit, false, {3555, 150, 4096, 2000}), "little RAM, much swap free");
    check(memory_guard_stops(2191, limit, true, loading), "a limit set by hand is final");
    check(memory_guard_stops(2191, limit, false, {}), "meminfo unread: the limit decides, as before");
    std::printf("memguard_rule_test: %s\n", failed ? "FAILED" : "all passed");
    return failed ? 1 : 0;
}
