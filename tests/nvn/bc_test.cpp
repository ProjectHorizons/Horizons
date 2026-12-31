// The CPU's BC decoder (runtime/src/nvn/texture/nvn_bc.cpp) against hashes of what the decoder it replaced made of the same
// blocks: that one read a bit at a time and followed the format's description step by step.
#include <cstdio>
#include <iterator>
#include <random>
#include <vector>

#include "nvn/vk/nvn_vk.h"

namespace nx::nvn {
const VkPhysicalDeviceFeatures& vk_features() {
    static const VkPhysicalDeviceFeatures none{};
    return none;
}
}  // namespace nx::nvn
namespace nx::plat {
void frame_helper_tick() {}
}  // namespace nx::plat

int main() {
    const struct {
        uint32_t format;
        uint64_t hash;
    } cases[] = {
        {0x41, 0x136c124006c3d426},
        {0x42, 0x1562c0f5c307f0bc},
        {0x43, 0xec438e39528ded71},
        {0x44, 0xbcc21375c085d921},
        {0x49, 0xec6e11bbec7e2ed},
        {0x4a, 0x61db000d2a38415a},
        {0x4b, 0xeea07ca9f65bdda7},
        {0x4c, 0x503e75ec9ccb1c75},
        {0x4d, 0x7193ba176c0ddd26},
    };
    int failed = 0;
    for (const auto& c : cases) {
        std::mt19937 rng(c.format);
        uint64_t hash = 0xcbf29ce484222325;  // FNV-1a
        for (int k = 0; k < 600; k++) {      // sizes that cut the last blocks, up to 3 layers; some decoded by several threads
            const uint32_t more = k % 100 ? 0 : 400, layers = 1 + rng() % 3;
            const uint32_t width = 1 + more + rng() % 64, height = 1 + more + rng() % 64;
            std::vector<uint8_t> blocks(size_t((width + 3) / 4) * ((height + 3) / 4) * layers * 16);
            for (uint8_t& b : blocks) b = uint8_t(rng());
            if (c.format == 0x4d)  // each BC7 mode as often as the next, the reserved one too
                for (size_t b = 0; b < blocks.size(); b += 16) {
                    const uint32_t mode = uint32_t(b / 16 + k) % 9;
                    blocks[b] = mode == 8 ? 0 : uint8_t(blocks[b] >> mode << mode | 1u << mode);
                }
            std::vector<uint8_t> out(size_t(width) * height * layers * nx::nvn::bc_decoded_bytes(c.format));
            nx::nvn::bc_decode(c.format, blocks.data(), width, height, layers, out.data());
            for (uint8_t v : out) hash = (hash ^ v) * 0x100000001b3;
        }
        if (hash == c.hash) continue;
        std::printf("format %#x: %#llx, not %#llx\n", c.format, (unsigned long long)hash, (unsigned long long)c.hash);
        failed++;
    }
    std::printf("bc_test: %d of %zu formats differ\n", failed, std::size(cases));
    return failed != 0;
}
