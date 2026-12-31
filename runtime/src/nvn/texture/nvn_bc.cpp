// BC texture decoding on the CPU: for GPUs without textureCompressionBC (Mali, most Android phones but Adreno and
// Xclipse), a BC texture is decoded when it is uploaded and stored as RGBA8 (BC1-3, BC7), R8 (BC4) or RG8 (BC5), UNORM,
// SNORM or sRGB as the BC format was. An ASTC side table (transcoded on the Mac) is meant to replace this for the
// game's own files; this stays the fallback.
// BC6H (HDR) is not decoded: its images stay unsupported, and are logged.
// NX_FORCE_BC_DECODE=1: decode even where the GPU has BC (checking it on the Mac against the native path).
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <system_error>
#include <thread>
#include <vector>

#include "nvn/vk/nvn_vk.h"

namespace nx::nvn {

namespace {

// Derived from a reference decoder (Pillow) with blocks whose subsets decode to distinct colours.
// Bit i (2 subsets) or bits 2i..2i+1 (3 subsets): the subset of pixel i.
const uint16_t kPart2[64] = {
    0xcccc, 0x8888, 0xeeee, 0xecc8, 0xc880, 0xfeec, 0xfec8, 0xec80,
    0xc800, 0xffec, 0xfe80, 0xe800, 0xffe8, 0xff00, 0xfff0, 0xf000,
    0xf710, 0x008e, 0x7100, 0x08ce, 0x008c, 0x7310, 0x3100, 0x8cce,
    0x088c, 0x3110, 0x6666, 0x366c, 0x17e8, 0x0ff0, 0x718e, 0x399c,
    0xaaaa, 0xf0f0, 0x5a5a, 0x33cc, 0x3c3c, 0x55aa, 0x9696, 0xa55a,
    0x73ce, 0x13c8, 0x324c, 0x3bdc, 0x6996, 0xc33c, 0x9966, 0x0660,
    0x0272, 0x04e4, 0x4e40, 0x2720, 0xc936, 0x936c, 0x39c6, 0x639c,
    0x9336, 0x9cc6, 0x817e, 0xe718, 0xccf0, 0x0fcc, 0x7744, 0xee22,
};
const uint32_t kPart3[64] = {
    0xaa685050, 0x6a5a5040, 0x5a5a4200, 0x5450a0a8, 0xa5a50000, 0xa0a05050,
    0x5555a0a0, 0x5a5a5050, 0xaa550000, 0xaa555500, 0xaaaa5500, 0x90909090,
    0x94949494, 0xa4a4a4a4, 0xa9a59450, 0x2a0a4250, 0xa5945040, 0x0a425054,
    0xa5a5a500, 0x55a0a0a0, 0xa8a85454, 0x6a6a4040, 0xa4a45000, 0x1a1a0500,
    0x0050a4a4, 0xaaa59090, 0x14696914, 0x69691400, 0xa08585a0, 0xaa821414,
    0x50a4a450, 0x6a5a0200, 0xa9a58000, 0x5090a0a8, 0xa8a09050, 0x24242424,
    0x00aa5500, 0x24924924, 0x24499224, 0x50a50a50, 0x500aa550, 0xaaaa4444,
    0x66660000, 0xa5a0a5a0, 0x50a050a0, 0x69286928, 0x44aaaa44, 0x66666600,
    0xaa444444, 0x54a854a8, 0x95809580, 0x96969600, 0xa85454a8, 0x80959580,
    0xaa141414, 0x96960000, 0xaaaa1414, 0xa05050a0, 0xa0a5a5a0, 0x96000000,
    0x40804080, 0xa9a8a9a8, 0xaaaaaa44, 0x2a4a5254,
};
const uint8_t kAnchor2[64] = {15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 2, 8, 2, 2, 8, 8, 15, 2, 8, 2, 2, 8, 8, 2, 2, 15, 15, 6, 8, 2, 8, 15, 15, 2, 8, 2, 2, 2, 15, 15, 6, 6, 2, 6, 8, 15, 15, 2, 2, 15, 15, 15, 15, 15, 2, 2, 15};
const uint8_t kAnchor3a[64] = {3, 3, 15, 15, 8, 3, 15, 15, 8, 8, 6, 6, 6, 5, 3, 3, 3, 3, 8, 15, 3, 3, 6, 10, 5, 8, 8, 6, 8, 5, 15, 15, 8, 15, 3, 5, 6, 10, 8, 15, 15, 3, 15, 5, 15, 15, 15, 15, 3, 15, 5, 5, 5, 8, 5, 10, 5, 10, 8, 13, 15, 12, 3, 3};
const uint8_t kAnchor3b[64] = {15, 8, 8, 3, 15, 15, 3, 8, 15, 15, 15, 15, 15, 15, 15, 8, 15, 8, 15, 3, 15, 8, 15, 8, 3, 15, 6, 10, 15, 15, 10, 8, 15, 3, 15, 10, 10, 8, 9, 10, 6, 15, 8, 15, 3, 6, 6, 8, 15, 3, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 3, 15, 15, 8};

struct Mode {
    uint8_t subsets, partition_bits, rotation_bits, index_select_bits, color_bits, alpha_bits, endpoint_pbits,
        shared_pbits, index_bits, index2_bits;
};
const Mode kModes[8] = {{3, 4, 0, 0, 4, 0, 1, 0, 3, 0}, {2, 6, 0, 0, 6, 0, 0, 1, 3, 0}, {3, 6, 0, 0, 5, 0, 0, 0, 2, 0},
                        {2, 6, 0, 0, 7, 0, 1, 0, 2, 0}, {1, 0, 2, 1, 5, 6, 0, 0, 2, 3}, {1, 0, 2, 0, 7, 8, 0, 0, 2, 2},
                        {1, 0, 0, 0, 7, 7, 1, 0, 4, 0}, {2, 6, 0, 0, 5, 5, 1, 0, 2, 0}};
const uint8_t kWeights2[4] = {0, 21, 43, 64};
const uint8_t kWeights3[8] = {0, 9, 18, 27, 37, 46, 55, 64};
const uint8_t kWeights4[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

const uint8_t* weights(uint32_t bits) { return bits == 2 ? kWeights2 : bits == 3 ? kWeights3 : kWeights4; }

// The 128 bits of a block, taken from the low end, up to 63 at a time.
struct Reader {
    uint64_t lo, hi;
    explicit Reader(const uint8_t* b) { std::memcpy(&lo, b, 8), std::memcpy(&hi, b + 8, 8); }
    uint64_t get(uint32_t n) {
        const uint64_t v = lo & ((1ull << n) - 1);
        lo = lo >> n | (hi << 1) << (63 - n);
        hi >>= n;
        return v;
    }
};

// The indices as 16 fields of `bits`: an anchor pixel's is stored without its top bit, which is 0.
uint64_t with_anchor(uint64_t indices, uint32_t anchor, uint32_t bits) {
    const uint64_t below = (1ull << (anchor * bits + bits - 1)) - 1;
    return (indices & below) | (indices & ~below) << 1;
}

// Two channels at once, 16 bits apart: neither gets past 64 * 255 + 32.
uint32_t mix(uint32_t a, uint32_t b, uint32_t w) { return ((64 - w) * a + w * b + 0x00200020) >> 6 & 0x00ff00ff; }

// Texels here are RGBA8, red in the low byte: first in memory, every host being little-endian.
void bc7(const uint8_t* block, uint32_t out[16]) {
    uint32_t mode = 0;
    while (mode < 8 && !(block[0] >> mode & 1)) mode++;
    if (mode == 8) {  // reserved: transparent black
        std::memset(out, 0, 64);
        return;
    }
    const Mode& m = kModes[mode];
    Reader r{block};
    r.get(mode + 1);
    const uint32_t part = uint32_t(r.get(m.partition_bits)), rotation = uint32_t(r.get(m.rotation_bits));
    const bool select = r.get(m.index_select_bits) != 0;
    const uint32_t ends = m.subsets * 2;
    uint32_t ep[4][6];
    for (uint32_t c = 0; c < 3; c++)
        for (uint32_t e = 0; e < ends; e++) ep[c][e] = uint32_t(r.get(m.color_bits));
    for (uint32_t e = 0; e < ends; e++) ep[3][e] = m.alpha_bits ? uint32_t(r.get(m.alpha_bits)) : 255;
    uint32_t pbit[6] = {};
    if (m.endpoint_pbits)
        for (uint32_t e = 0; e < ends; e++) pbit[e] = uint32_t(r.get(1));
    if (m.shared_pbits)
        for (uint32_t s = 0; s < m.subsets; s++) pbit[2 * s] = pbit[2 * s + 1] = uint32_t(r.get(1));
    const uint32_t has_p = m.endpoint_pbits || m.shared_pbits;
    for (uint32_t c = 0; c < (m.alpha_bits ? 4u : 3u); c++) {  // alpha of an opaque mode: 255 already
        const uint32_t bits = (c < 3 ? m.color_bits : m.alpha_bits) + has_p;
        for (uint32_t e = 0; e < ends; e++) {
            const uint32_t v = (ep[c][e] << has_p | pbit[e]) << (8 - bits);
            ep[c][e] = v | v >> bits;
        }
    }
    uint32_t rb[6], ga[6];
    for (uint32_t e = 0; e < ends; e++) rb[e] = ep[0][e] | ep[2][e] << 16, ga[e] = ep[1][e] | ep[3][e] << 16;

    const uint32_t bits = m.index_bits, mask = (1u << bits) - 1;
    const uint8_t* w = weights(bits);
    uint64_t idx = with_anchor(r.get(16 * bits - m.subsets), 0, bits);
    if (m.index2_bits) {  // modes 4 and 5: a second index set, for alpha (or for colour when selected)
        const uint32_t bits2 = m.index2_bits, mask2 = (1u << bits2) - 1;
        const uint8_t* w2 = weights(bits2);
        const uint64_t idx2 = with_anchor(r.get(16 * bits2 - 1), 0, bits2);
        for (uint32_t i = 0; i < 16; i++) {
            uint32_t wc = w[idx >> (bits * i) & mask], wa = w2[idx2 >> (bits2 * i) & mask2];
            if (select) std::swap(wc, wa);
            const uint32_t g = mix(ga[0] & 0xff, ga[1] & 0xff, wc), a = mix(ga[0] >> 16, ga[1] >> 16, wa);
            const uint32_t v = mix(rb[0], rb[1], wc) | g << 8 | a << 24, at = rotation ? 8 * (rotation - 1) : 24;
            const uint32_t c = v >> at & 0xff;  // alpha and one colour channel change places
            out[i] = (v & 0x00ffffff & ~(0xffu << at)) | c << 24 | a << at;
        }
        return;
    }
    uint32_t subsets = 0, step = 0;  // `step` bits a pixel
    if (m.subsets == 2) {
        subsets = kPart2[part], step = 1;
        idx = with_anchor(idx, kAnchor2[part], bits);
    } else if (m.subsets == 3) {
        subsets = kPart3[part], step = 2;
        const uint32_t a = kAnchor3a[part], b = kAnchor3b[part];
        idx = with_anchor(with_anchor(idx, std::min(a, b), bits), std::max(a, b), bits);
    }
    for (uint32_t i = 0; i < 16; i++) {
        const uint32_t e = 2 * (subsets >> (step * i) & ((1u << step) - 1)), k = w[idx >> (bits * i) & mask];
        out[i] = mix(rb[e], rb[e + 1], k) | mix(ga[e], ga[e + 1], k) << 8;
    }
}

// BC1's colour part (also BC2/BC3's, where it always has four colours). `alpha`: BC1 with a transparent index 3.
void bc1_colors(const uint8_t* b, uint32_t out[16], bool four, bool alpha) {
    const uint32_t c0 = b[0] | uint32_t(b[1]) << 8, c1 = b[2] | uint32_t(b[3]) << 8;
    uint32_t e[2][3], pal[4];
    auto expand = [](uint32_t c, uint32_t* p) {
        const uint32_t r = c >> 11, g = (c >> 5) & 63, bl = c & 31;
        p[0] = r << 3 | r >> 2, p[1] = g << 2 | g >> 4, p[2] = bl << 3 | bl >> 2;
        return p[0] | p[1] << 8 | p[2] << 16 | 0xff000000u;
    };
    pal[0] = expand(c0, e[0]), pal[1] = expand(c1, e[1]);
    const bool opaque4 = four || c0 > c1;
    pal[2] = 0xff000000u, pal[3] = opaque4 || !alpha ? 0xff000000u : 0;
    for (int c = 0; c < 3; c++) {
        if (opaque4) {
            pal[2] |= (2 * e[0][c] + e[1][c]) / 3 << (8 * c);
            pal[3] |= (e[0][c] + 2 * e[1][c]) / 3 << (8 * c);
        } else {
            pal[2] |= (e[0][c] + e[1][c]) / 2 << (8 * c);
        }
    }
    uint32_t bits;
    std::memcpy(&bits, b + 4, 4);
    for (int i = 0; i < 16; i++) out[i] = pal[bits >> (2 * i) & 3];
}

// BC4 (and BC3's alpha, BC5's channels): eight values between two endpoints. Signed: -127..127 as SNORM bytes.
void bc4(const uint8_t* b, uint8_t out[16], bool is_signed) {
    int v[8];
    if (is_signed) {
        v[0] = std::max<int>(int8_t(b[0]), -127), v[1] = std::max<int>(int8_t(b[1]), -127);
    } else {
        v[0] = b[0], v[1] = b[1];
    }
    if (v[0] > v[1]) {
        for (int k = 1; k < 7; k++) v[k + 1] = ((7 - k) * v[0] + k * v[1]) / 7;
    } else {
        for (int k = 1; k < 5; k++) v[k + 1] = ((5 - k) * v[0] + k * v[1]) / 5;
        v[6] = is_signed ? -127 : 0, v[7] = is_signed ? 127 : 255;
    }
    uint64_t bits;
    std::memcpy(&bits, b, 8);
    bits >>= 16;
    for (int i = 0; i < 16; i++) out[i] = uint8_t(v[bits >> (3 * i) & 7]);
}

// Every block through `decode(block, texels)`, its texels cut at the image's edges.
template <class Texel, uint32_t kBlock, class Decode>
void decode_blocks(const uint8_t* blocks, uint32_t width, uint32_t height, uint32_t slices, uint8_t* out, Decode decode) {
    const uint32_t bw = (width + 3) / 4, bh = (height + 3) / 4;
    const uint64_t pitch = uint64_t(width) * sizeof(Texel), rows = uint64_t(slices) * bh;  // of blocks, over all slices
    auto decode_rows = [=](uint64_t first, uint64_t last) {
        const uint8_t* block = blocks + first * bw * kBlock;
        for (uint64_t r = first; r < last; r++) {
            const uint32_t by = uint32_t(r % bh), h = std::min(4u, height - by * 4);
            uint8_t* row = out + (r / bh * height + by * 4) * pitch;
            for (uint32_t bx = 0; bx < bw; bx++, block += kBlock, row += 4 * sizeof(Texel)) {
                Texel px[16];
                decode(block, px);
                const uint32_t w = std::min(4u, width - bx * 4);
                for (uint32_t y = 0; y < h; y++)
                    if (w == 4) std::memcpy(row + y * pitch, px + 4 * y, 4 * sizeof(Texel));  // one store
                    else std::memcpy(row + y * pitch, px + 4 * y, w * sizeof(Texel));
            }
        }
    };
    // A thread more per 8,192 blocks (starting one costs as much as 3,500: measured); each takes the next rows once done,
    // as a phone's cores differ.
    const unsigned most = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 6u);
    const unsigned n = unsigned(std::min<uint64_t>(most, 1 + rows * bw / 8192));
    const uint64_t step = n > 1 ? rows / (n * 8) + 1 : rows;
    std::atomic<uint64_t> next{0};
    auto work = [&] {
        for (uint64_t r; (r = next.fetch_add(step)) < rows;) decode_rows(r, std::min(rows, r + step));
    };
    std::vector<std::thread> pool;
    try {
        // On Android a thread starts on its maker's cores: often the one core the replay thread is bound to
        for (unsigned k = 1; k < n; k++) pool.emplace_back([&] { plat::frame_helper_tick(), work(); });
    } catch (const std::system_error&) {  // no more threads: those there are
    }
    work();
    for (auto& t : pool) t.join();
}

enum Kind { kNone, kBc1, kBc1a, kBc2, kBc3, kBc4, kBc4s, kBc5, kBc5s, kBc7, kBc6 };

Kind kind(uint32_t nvn) {
    switch (nvn) {
        case 0x41: case 0x45: return kBc1;
        case 0x42: case 0x46: return kBc1a;
        case 0x43: case 0x47: return kBc2;
        case 0x44: case 0x48: return kBc3;
        case 0x49: return kBc4;
        case 0x4a: return kBc4s;
        case 0x4b: return kBc5;
        case 0x4c: return kBc5s;
        case 0x4d: case 0x4e: return kBc7;
        case 0x4f: case 0x50: return kBc6;
        default: return kNone;
    }
}

}  // namespace

bool bc_view_format(const GpuImage& img, uint32_t nvn, VkFormat& out) {
    if (!bc_host_decode(img.nvn_format)) return false;
    // A view of a decoded image: the decoded format of the view's BC format when it decodes to the same texel size
    // (BC7 UNORM seen as BC7 sRGB), else the image's own.
    bool same = nvn && bc_host_decode(nvn) && bc_decoded_bytes(nvn) == bc_decoded_bytes(img.nvn_format);
    out = same ? bc_decoded_format(nvn) : img.format;
    return true;
}

bool bc_host_decode(uint32_t nvn_format) {
    Kind k = kind(nvn_format);
    if (k == kNone || k == kBc6) return false;
    static const bool force = std::getenv("NX_FORCE_BC_DECODE") != nullptr;
    return force || !vk_features().textureCompressionBC;
}

VkFormat bc_decoded_format(uint32_t nvn_format) {
    bool srgb = nvn_format >= 0x45 && nvn_format <= 0x48 ? true : nvn_format == 0x4e;
    switch (kind(nvn_format)) {
        case kBc4: return VK_FORMAT_R8_UNORM;
        case kBc4s: return VK_FORMAT_R8_SNORM;
        case kBc5: return VK_FORMAT_R8G8_UNORM;
        case kBc5s: return VK_FORMAT_R8G8_SNORM;
        default: return srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
    }
}

uint32_t bc_decoded_bytes(uint32_t nvn_format) {
    Kind k = kind(nvn_format);
    return k == kBc4 || k == kBc4s ? 1 : k == kBc5 || k == kBc5s ? 2 : 4;
}

void bc_decode(uint32_t nvn_format, const uint8_t* blocks, uint32_t width, uint32_t height, uint32_t slices,
               uint8_t* out) {
    const Kind k = kind(nvn_format);
    switch (k) {
        case kBc1: case kBc1a:
            return decode_blocks<uint32_t, 8>(blocks, width, height, slices, out, [=](const uint8_t* b, uint32_t* px) {
                bc1_colors(b, px, false, k == kBc1a);
            });
        case kBc2:
            return decode_blocks<uint32_t, 16>(blocks, width, height, slices, out, [](const uint8_t* b, uint32_t* px) {
                bc1_colors(b + 8, px, true, false);
                for (int i = 0; i < 16; i++)
                    px[i] = (px[i] & 0x00ffffff) | (uint32_t(b[i / 2] >> (4 * (i & 1))) & 15) * 17 << 24;
            });
        case kBc3:
            return decode_blocks<uint32_t, 16>(blocks, width, height, slices, out, [](const uint8_t* b, uint32_t* px) {
                uint8_t a[16];
                bc4(b, a, false);
                bc1_colors(b + 8, px, true, false);
                for (int i = 0; i < 16; i++) px[i] = (px[i] & 0x00ffffff) | uint32_t(a[i]) << 24;
            });
        case kBc4: case kBc4s:
            return decode_blocks<uint8_t, 8>(blocks, width, height, slices, out, [=](const uint8_t* b, uint8_t* px) {
                bc4(b, px, k == kBc4s);
            });
        case kBc5: case kBc5s:
            return decode_blocks<uint16_t, 16>(blocks, width, height, slices, out, [=](const uint8_t* b, uint16_t* px) {
                uint8_t r[16], g[16];
                bc4(b, r, k == kBc5s);
                bc4(b + 8, g, k == kBc5s);
                for (int i = 0; i < 16; i++) px[i] = uint16_t(r[i] | g[i] << 8);
            });
        case kBc7: return decode_blocks<uint32_t, 16>(blocks, width, height, slices, out, bc7);
        default: return;  // bc_host_decode says no
    }
}

}  // namespace nx::nvn
