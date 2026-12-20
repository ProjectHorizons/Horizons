// AES-128 over many blocks at once with the host's AES instructions (sdk_crypto.cpp). x86 only: on ARM the recompiled
// code uses the same instructions as the console's.
#pragma once

#if (defined(__x86_64__) || defined(_M_X64)) && defined(__clang__)
#define NX_AES_BLOCKS 1
#include <immintrin.h>

#include <cstddef>
#include <cstdint>

namespace nx::aes {

struct Keys {
    __m128i k[11];
};

__attribute__((target("aes"))) inline Keys load_keys(const void* round_keys) {
    Keys r;
    for (int i = 0; i < 11; i++) r.k[i] = _mm_loadu_si128(static_cast<const __m128i*>(round_keys) + i);
    return r;
}

__attribute__((target("aes"))) inline __m128i encrypt(const Keys& r, __m128i b) {
    b = _mm_xor_si128(b, r.k[0]);
    for (int i = 1; i < 10; i++) b = _mm_aesenc_si128(b, r.k[i]);
    return _mm_aesenclast_si128(b, r.k[10]);
}

// CTR mode: src XOR the encrypted counter, which is a 128-bit big endian number and counts on for the next call.
__attribute__((target("aes"))) inline void ctr(const void* round_keys, uint8_t counter[16], uint8_t* dst,
                                               const uint8_t* src, size_t blocks) {
    const Keys r = load_keys(round_keys);
    uint64_t hi, lo;
    __builtin_memcpy(&hi, counter, 8), __builtin_memcpy(&lo, counter + 8, 8);
    hi = __builtin_bswap64(hi), lo = __builtin_bswap64(lo);
    auto next = [&] {
        const __m128i b = _mm_set_epi64x(int64_t(__builtin_bswap64(lo)), int64_t(__builtin_bswap64(hi)));
        if (!++lo) hi++;
        return b;
    };
    constexpr int kWide = 8;
    for (; blocks >= kWide; blocks -= kWide, src += 16 * kWide, dst += 16 * kWide) {
        __m128i b[kWide];
        for (__m128i& x : b) x = _mm_xor_si128(next(), r.k[0]);
        for (int i = 1; i < 10; i++)
            for (__m128i& x : b) x = _mm_aesenc_si128(x, r.k[i]);
        for (int j = 0; j < kWide; j++) {
            const __m128i in = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src) + j);
            b[j] = _mm_xor_si128(_mm_aesenclast_si128(b[j], r.k[10]), in);
        }
        for (int j = 0; j < kWide; j++) _mm_storeu_si128(reinterpret_cast<__m128i*>(dst) + j, b[j]);
    }
    for (; blocks; blocks--, src += 16, dst += 16) {
        const __m128i in = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst), _mm_xor_si128(encrypt(r, next()), in));
    }
    hi = __builtin_bswap64(hi), lo = __builtin_bswap64(lo);
    __builtin_memcpy(counter, &hi, 8), __builtin_memcpy(counter + 8, &lo, 8);
}

__attribute__((target("aes"))) inline void cbc_mac(const void* round_keys, uint8_t mac[16], const uint8_t* src,
                                                   size_t blocks) {
    const Keys r = load_keys(round_keys);
    __m128i m = _mm_loadu_si128(reinterpret_cast<const __m128i*>(mac));
    for (; blocks; blocks--, src += 16)
        m = encrypt(r, _mm_xor_si128(m, _mm_loadu_si128(reinterpret_cast<const __m128i*>(src))));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(mac), m);
}

}  // namespace nx::aes
#endif
