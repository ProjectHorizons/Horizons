// The AES-128 loops over whole blocks (runtime/src/aes_blocks.h) against NIST SP 800-38A's F.5.1 and the recompiled
// code's own AESE/AESMC (nx/cpu.h), with a counter that carries into its high half. Exit code 0: passed.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include <nx/cpu.h>

#include "aes_blocks.h"

#ifdef NX_AES_BLOCKS
namespace {

// FIPS-197 A.1: the round keys of 2b7e1516 28aed2a6 abf71588 09cf4f3c, SP 800-38A's key
constexpr uint32_t kSchedule[44] = {
    0x2b7e1516, 0x28aed2a6, 0xabf71588, 0x09cf4f3c, 0xa0fafe17, 0x88542cb1, 0x23a33939, 0x2a6c7605, 0xf2c295f2,
    0x7a96b943, 0x5935807a, 0x7359f67f, 0x3d80477d, 0x4716fe3e, 0x1e237e44, 0x6d7a883b, 0xef44a541, 0xa8525b7f,
    0xb671253b, 0xdb0bad00, 0xd4d1c6f8, 0x7c839d87, 0xcaf2b8bc, 0x11f915bc, 0x6d88a37a, 0x110b3efd, 0xdbf98641,
    0xca0093fd, 0x4e54f70e, 0x5f5fc9f3, 0x84a64fb2, 0x4ea6dc4f, 0xead27321, 0xb58dbad2, 0x312bf560, 0x7f8d292f,
    0xac7766f3, 0x19fadc21, 0x28d12941, 0x575c006e, 0xd014f9a8, 0xc9ee2589, 0xe13f0cc8, 0xb6630ca6,
};
struct Keys {
    nx::V128 k[11];
};

void encrypt(const Keys& r, uint8_t b[16]) {
    nx::V128 s;
    std::memcpy(s.u8, b, 16);
    for (int i = 0; i < 10; i++) {
        s = nx::aese(s, r.k[i]);
        if (i < 9) s = nx::aesmc(s);
    }
    for (int j = 0; j < 16; j++) b[j] = s.u8[j] ^ r.k[10].u8[j];
}

int fail(const char* what) {
    std::printf("FAIL: %s\n", what);
    return 1;
}

}  // namespace

int main() {
    if (!__builtin_cpu_supports("aes")) return 0;
    Keys r;
    for (int i = 0; i < 44; i++) r.k[i / 4].u32[i % 4] = __builtin_bswap32(kSchedule[i]);

    const uint8_t plain[16] = {0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96, 0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93, 0x17, 0x2a};
    const uint8_t cipher[16] = {0x87, 0x4d, 0x61, 0x91, 0xb6, 0x20, 0xe3, 0x26, 0x1b, 0xef, 0x68, 0x64, 0x99, 0x0d, 0xb6, 0xce};
    uint8_t counter[16], out[16];
    for (int j = 0; j < 16; j++) counter[j] = uint8_t(0xf0 + j);
    nx::aes::ctr(r.k, counter, out, plain, 1);
    if (std::memcmp(out, cipher, 16)) return fail("SP 800-38A F.5.1, block 1");
    if (counter[15] != 0x00 || counter[14] != 0xff) return fail("the counter counts on");

    for (size_t n : {0, 1, 7, 8, 9, 37}) {
        std::vector<uint8_t> src(16 * n + 1), got(16 * n + 1), want(16 * n + 1);
        for (size_t i = 0; i < src.size(); i++) src[i] = uint8_t(i * 31 + n);
        uint8_t c1[16], c2[16];
        std::memset(c1, 0xff, 16), c1[7] = 0x12, c1[15] = 0xfc;  // the low half wraps at the fourth block
        std::memcpy(c2, c1, 16);
        nx::aes::ctr(r.k, c1, got.data(), src.data(), n);
        for (size_t b = 0; b < n; b++) {
            uint8_t e[16];
            std::memcpy(e, c2, 16);
            encrypt(r, e);
            for (int j = 0; j < 16; j++) want[16 * b + j] = src[16 * b + j] ^ e[j];
            for (int j = 15; j >= 0 && !++c2[j]; j--) {}
        }
        if (got != want || std::memcmp(c1, c2, 16)) return fail("CTR against AESE/AESMC");

        uint8_t m1[16] = {1, 2, 3}, m2[16] = {1, 2, 3};
        nx::aes::cbc_mac(r.k, m1, src.data(), n);
        for (size_t b = 0; b < n; b++) {
            for (int j = 0; j < 16; j++) m2[j] ^= src[16 * b + j];
            encrypt(r, m2);
        }
        if (std::memcmp(m1, m2, 16)) return fail("CBC-MAC against AESE/AESMC");
    }
    std::printf("aes_blocks: ok\n");
    return 0;
}
#else
int main() { return 0; }
#endif
