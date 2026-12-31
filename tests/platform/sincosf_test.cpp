// sincosf.h gives the bits the game's SDK does: the hashes are of the SDK's own sinf and cosf, recompiled, over the
// same angles.
#include <bit>
#include <cstdint>
#include <cstdio>
#include <initializer_list>

#include "platform/sincosf.h"

int main() {
    constexpr uint64_t kSdk[2] = {0xdd73ae03b7cda1d8, 0x8f03cf75033d3b4e};
    int bad = 0;
    for (int quarter = 0; quarter < 2; quarter++) {
        uint64_t hash = 0;
        for (uint32_t bits = 0; nx::sincosf::covers(std::bit_cast<float>(bits)); bits += 4099)
            for (uint32_t sign : {0u, 1u << 31}) {
                const float y = nx::sincosf::compute(std::bit_cast<float>(bits | sign), quarter);
                hash = (hash ^ std::bit_cast<uint32_t>(y)) * 0x100000001b3;
            }
        if (hash == kSdk[quarter]) continue;
        std::printf("FAIL: %s: hash %016llx\n", quarter ? "cosf" : "sinf", (unsigned long long)hash);
        bad = 1;
    }
    if (!bad) std::printf("sinf and cosf: the SDK's bits\n");
    return bad;
}
