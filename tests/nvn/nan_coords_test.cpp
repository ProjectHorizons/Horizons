// A texture coordinate is guarded against NaN once: by nvn_spirv_nan.cpp, or by the shader translator.
#include <cstdint>
#include <cstdio>
#include <vector>

#include "nvn/vk/nvn_pipeline.h"

namespace {

enum : uint32_t { kFloat = 1, kBool, kVec2, kBool2, kZero, kImage, kCoord, kTest, kGuarded, kSampled, kBound };

void op(std::vector<uint32_t>& m, uint32_t code, std::vector<uint32_t> words) {
    m.push_back(uint32_t(words.size() + 1) << 16 | code);
    m.insert(m.end(), words.begin(), words.end());
}

// A sample at `sampled_at`; kGuarded is select(isnan(kCoord), zero, kCoord), or `other` in place of the last
std::vector<uint32_t> shader(uint32_t sampled_at, uint32_t other = kCoord) {
    std::vector<uint32_t> m = {0x07230203, 0x10500, 0, kBound, 0};
    op(m, 22, {kFloat, 32});                                // OpTypeFloat
    op(m, 20, {kBool});                                     // OpTypeBool
    op(m, 23, {kVec2, kFloat, 2});                          // OpTypeVector
    op(m, 23, {kBool2, kBool, 2});                          // OpTypeVector
    op(m, 46, {kVec2, kZero});                              // OpConstantNull
    op(m, 54, {100, 101, 0, 102});                          // OpFunction
    op(m, 61, {kVec2, kCoord, 103});                        // OpLoad
    op(m, 156, {kBool2, kTest, kCoord});                    // OpIsNan
    op(m, 169, {kVec2, kGuarded, kTest, kZero, other});     // OpSelect
    op(m, 87, {104, kSampled, kImage, sampled_at});         // OpImageSampleImplicitLod
    return m;
}

int failed = 0;
void check(bool ok, const char* what) {
    if (!ok) failed++, std::printf("FAIL: %s\n", what);
}

}  // namespace

int main() {
    std::vector<uint32_t> out;
    check(nx::nvn::patch_nan_coords(shader(kCoord), out), "a coordinate as it comes gets the guard");
    check(!nx::nvn::patch_nan_coords(shader(kGuarded), out), "a guarded one does not get another");
    check(nx::nvn::patch_nan_coords(shader(kGuarded, kZero + 90), out), "a test of another value is no guard");
    if (!failed) std::printf("ok\n");
    return failed != 0;
}
