// The table of a submit's copies (runtime/src/nvn/texture/nvn_copy_table.h) against a plain map, through random copies, lookups,
// writes over copied bytes and new submits. Exit code 0: they always agree.
#include <cstdio>
#include <map>
#include <random>

#include "nvn/texture/nvn_copy_table.h"

int main() {
    std::mt19937 rng(1);
    auto below = [&](uint32_t n) { return uint32_t(rng() % n); };
    nx::nvn::CopyTable<uint32_t> table;
    std::map<const uint8_t*, std::pair<uint64_t, uint32_t>> model;  // address -> bytes, copy
    const uint8_t* const base = reinterpret_cast<const uint8_t*>(uintptr_t(0x4000000000));
    uint32_t copies = 0, found = 0, forgotten = 0;
    for (int step = 0; step < 2'000'000; step++) {
        const uint8_t* p = base + below(20'000) * 16 + (uint64_t(below(3)) << 23);  // 8 MB apart: pages that share a list
        const uint32_t what = below(1000);
        if (what < 500) {
            const uint32_t* c = table.find(p);
            const auto m = model.find(p);
            if ((c != nullptr) != (m != model.end()) || (c && *c != m->second.second)) {
                std::printf("FAIL step %d: the copy of +%llx\n", step, (unsigned long long)(p - base));
                return 1;
            }
            found += c != nullptr;
        } else if (what < 990) {
            const uint64_t bytes = 1 + below(below(20) ? 256 : 65536);
            table.put(p, bytes, ++copies);
            model[p] = {bytes, copies};
        } else if (what < 999 || below(20)) {
            const uint64_t bytes = 1 + below(below(10) ? 512 : below(10) ? 65536 : 20 << 20);
            table.invalidate(p, bytes);
            forgotten += uint32_t(std::erase_if(model, [&](auto& e) { return e.first < p + bytes && e.first + e.second.first > p; }));
        } else {
            table.clear();
            model.clear();
        }
    }
    std::printf("%u copies, %u found, %u forgotten\n", copies, found, forgotten);
    return found && forgotten ? 0 : 1;
}
