// The whole-register forms of nx/cpu.h against the lane by lane ones: FCVTZS (vcvtzs) for every float there is, and
// FMLA (vfma) over random operands. Exit code 0: the same bits.
#include <nx/cpu.h>

#include <cstdio>
#include <random>

int main() {
    uint32_t n = 0;
    do {
        nx::V128 v;
        for (uint32_t k = 0; k < 4; k++) v.u32[k] = n + k;
        const nx::V128 got = nx::vcvtzs(v);
        for (int k = 0; k < 4; k++)
            if (got.s32[k] != nx::fcvt_sat<int32_t>(std::trunc(v.f32[k])))
                return std::printf("FAIL: vcvtzs(%08x) = %d\n", v.u32[k], got.s32[k]), 1;
    } while (n += 4);

    std::mt19937 rng(1);
    for (int step = 0; step < 4'000'000; step++) {
        nx::V128 v[3];
        for (nx::V128& x : v)
            for (uint32_t& w : x.u32) w = step & 1 ? uint32_t(rng()) : (uint32_t(rng()) & 0x807FFFFF) | (120 + rng() % 16) << 23;
        const nx::V128 got = nx::vput(nx::vfma(nx::vget<float>(v[0]), nx::vget<float>(v[1]), nx::vget<float>(v[2])));
        for (int k = 0; k < 4; k++) {
            nx::V128 want{};
            want.f32[0] = std::fma(v[0].f32[k], v[1].f32[k], v[2].f32[k]);
            if (got.u32[k] != want.u32[0] && !(std::isnan(got.f32[k]) && std::isnan(want.f32[0])))
                return std::printf("FAIL: vfma(%a, %a, %a) = %a, not %a\n", double(v[0].f32[k]), double(v[1].f32[k]),
                                   double(v[2].f32[k]), double(got.f32[k]), double(want.f32[0])), 1;
        }
    }
    return 0;
}
