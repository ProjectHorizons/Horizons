// Reading back what the GPU wrote into upload memory (nvn_written.cpp). That memory is usually not cached for the CPU:
// an ordinary load from it takes a bus trip each, so it is read in blocks.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>

#if defined(__SSE4_1__)
#include <smmintrin.h>
#if defined(__AVX__)
#define NX_STREAM_LOAD "vmovntdqa"
#else
#define NX_STREAM_LOAD "movntdqa"
#endif
#endif

namespace nx::nvn {

inline void read_upload_memory(uint8_t* to, const uint8_t* from, uint64_t size) {
#if defined(__SSE4_1__)
    // Streaming loads fetch uncached memory a cache line at a time. In assembly: clang makes ordinary loads of the
    // intrinsic here, about 10 times slower.
    uint64_t k = std::min<uint64_t>(-reinterpret_cast<uintptr_t>(from) & 15, size);
    std::memcpy(to, from, k);
    for (; k + 16 <= size; k += 16) {
        __m128i v;
        asm(NX_STREAM_LOAD " %1, %0" : "=x"(v) : "m"(*reinterpret_cast<const __m128i*>(from + k)));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(to + k), v);
    }
    std::memcpy(to + k, from + k, size - k);
#else
    std::memcpy(to, from, size);
#endif
}

// The 4-byte words of `from` (upload memory) that differ from `was`, copied to `to`; bytes at the end one by one.
inline void copy_changed_words(uint8_t* to, const uint8_t* from, const uint8_t* was, uint64_t size) {
#if defined(__SSE4_1__)
    _mm_mfence();  // no streaming load is served from a line fetched before the GPU's write
#endif
    alignas(64) uint8_t now[4096];
    for (uint64_t at = 0; at < size; at += sizeof now) {
        const uint64_t n = std::min<uint64_t>(sizeof now, size - at);
        read_upload_memory(now, from + at, n);
        if (std::memcmp(now, was + at, n) == 0) continue;
        uint64_t k = 0;
        for (; k + 4 <= n; k += 4)
            if (std::memcmp(now + k, was + at + k, 4) != 0) std::memcpy(to + at + k, now + k, 4);
        for (; k < n; k++)
            if (now[k] != was[at + k]) to[at + k] = now[k];
    }
}

}  // namespace nx::nvn
