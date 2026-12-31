// copy_changed_words (runtime/src/nvn/texture/nvn_write_back.h): only the changed words move, at any size and alignment.
#include <cstdio>
#include <random>
#include <vector>

#include "nvn/texture/nvn_write_back.h"

int main() {
    std::mt19937 rng(1);
    int bad = 0;
    for (uint64_t size : {0, 1, 3, 4, 7, 15, 16, 17, 33, 4095, 4096, 4097, 4100, 12293})
        for (uint64_t shift = 0; shift < 20; shift++) {
            std::vector<uint8_t> from(size + shift + 64), was(size), to(size + 8, 0xEE);
            for (auto& b : from) b = uint8_t(rng());
            for (uint64_t k = 0; k < size; k++) was[k] = rng() % 3 ? from[shift + k] : uint8_t(rng());
            std::vector<uint8_t> want = to;
            for (uint64_t k = 0; k < size; k++) {
                const uint64_t word = k & ~3ull;
                const bool whole = word + 4 <= size;
                bool changed = from[shift + k] != was[k];
                for (uint64_t b = word; whole && b < word + 4; b++) changed |= from[shift + b] != was[b];
                if (changed) want[k] = from[shift + k];
            }
            nx::nvn::copy_changed_words(to.data(), from.data() + shift, was.data(), size);
            if (to != want) std::printf("wrong: %d bytes, shift %d\n", int(size), int(shift)), bad++;
        }
    if (!bad) std::puts("ok");
    return bad != 0;
}
