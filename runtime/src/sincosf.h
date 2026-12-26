// sinf and cosf as the game's SDK computes them (ARM's optimized-routines, which its code and tables match), operation
// by operation, so every result has the same bits. The SDK's own reach `round` through its import table: two more
// lookups and calls for each angle.
#pragma once

#include <bit>
#include <cmath>
#include <cstdint>

namespace nx::sincosf {

inline constexpr uint32_t kSmall = 0x398;     // top 12 bits of |x|: 2^-12, below it sin x = x and cos x = 1
inline constexpr uint32_t kReduced = 0x3f4;   // about pi/4, from there the angle is reduced
inline constexpr uint32_t kLarge = 0x42f;     // 120, from there the SDK's slow reduction is needed
inline constexpr double kTwoOverPi = 0x1.45f306dc9c883p-1, kHalfPi = 0x1.921fb54442d18p+0;

inline uint32_t top12(float x) { return std::bit_cast<uint32_t>(x) >> 20 & 0x7ff; }
inline bool covers(float x) { return top12(x) < kLarge; }

inline float sine(double x, double x2) {
    const double x3 = x2 * x;
    const double high = std::fma(x2, -0x1.994eb3774cf24p-13, 0x1.1107605230bc4p-7);
    const double low = std::fma(x3, -0x1.555545995a603p-3, x);
    const double x5 = x2 * x3;
    return float(std::fma(x5, high, low));
}

inline float cosine(double x2, double sign) {
    const double x4 = x2 * x2;
    const double high = std::fma(x2, sign * 0x1.99343027bf8c3p-16, sign * -0x1.6c087e89a359dp-10);
    double low = std::fma(x2, sign * -0x1.ffffffd0c621cp-2, sign);
    low = std::fma(x4, sign * 0x1.55553e1068f19p-5, low);
    const double x6 = x2 * x4;
    return float(std::fma(x6, high, low));
}

// `quarter` 0: sin x, 1: cos x. covers(x) must hold.
inline float compute(float value, int quarter) {
    const uint32_t size = top12(value);
    const double x = value;
    if (size < kReduced) {
        if (size < kSmall) return quarter ? 1.0f : value;
        return quarter ? cosine(x * x, 1.0) : sine(x, x * x);
    }
    const double turns = std::round(x * kTwoOverPi);
    const int n = int(turns);
    const double r = std::fma(-turns, kHalfPi, x);
    const double r2 = r * r;
    if ((n + quarter) & 1) return cosine(r2, n & 2 ? -1.0 : 1.0);
    return sine(((n + (n & 1)) & 2) != 0 ? -r : r, r2);
}

}  // namespace nx::sincosf
