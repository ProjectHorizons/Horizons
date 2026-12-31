// Checks runtime/src/nvn/shaders/nvn_shaders.cpp without any of the game's shaders: SHA-1 (the shader cache's names) against
// the FIPS 180 test vectors, and the support buffer's defaults.
//
// Build and run (standalone, no runtime):
//   clang++ -std=c++20 -O2 -DNX_SHADERS_STANDALONE -Iruntime/src/nvn tests/nvn/shader_cache_test.cpp \
//       runtime/src/nvn/shaders/nvn_shaders.cpp runtime/src/nvn/shaders/nvn_spirv_reflect.cpp -o private/build/shader_cache_test
// or through CMake (-DNX_TESTS=ON, ctest).
#include <algorithm>
#include <cstdio>
#include <string>

#include "nvn/shaders/nvn_shaders.h"

using namespace nx::nvn;

namespace {

int g_failures = 0;

void fail(const char* fmt, const std::string& a, const std::string& b = "") {
    if (++g_failures <= 30) {
        std::printf("FAIL ");
        std::printf(fmt, a.c_str(), b.c_str());
        std::printf("\n");
    }
}

void test_sha1() {
    struct V {
        std::string in, out;
    } v[] = {
        {"", "da39a3ee5e6b4b0d3255bfef95601890afd80709"},
        {"abc", "a9993e364706816aba3e25717850c26c9cd0d89d"},
        {"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", "84983e441c3bd26ebaae4aa1f95129e5e54670f1"},
    };
    for (auto& t : v)
        if (sha1_hex(t.in.data(), t.in.size()) != t.out) fail("sha1(\"%s\") != %s", t.in, t.out);
    // One million 'a', fed in uneven pieces to exercise the buffering.
    Sha1 s;
    std::string a(1000000, 'a');
    size_t off = 0, step = 1;
    while (off < a.size()) {
        size_t n = std::min(step, a.size() - off);
        s.update(a.data() + off, n);
        off += n;
        step = step * 7 % 131 + 1;
    }
    uint8_t d[20];
    s.finish(d);
    char hex[41];
    for (int i = 0; i < 20; i++) std::snprintf(hex + 2 * i, 3, "%02x", d[i]);
    if (std::string(hex) != "34aa973cd4c4daa4f61eeb2bdbad27316534016f") fail("sha1(1M a) = %s%s", hex);
    std::printf("sha1: FIPS 180 vectors checked\n");
}

}  // namespace

int main() {
    test_sha1();

    SupportBuffer sb = support_buffer_defaults();
    support_buffer_set_viewport(sb, 1920, 1080);
    if (sb.render_scale[72][0] != 1.0f || sb.viewport_inverse[1] != 2.0f / 1080 || sb.is_bgra[0][0] != 0)
        fail("support buffer defaults%s%s", "");

    std::printf("%s: %d failure(s)\n", g_failures ? "FAILED" : "OK", g_failures);
    return g_failures ? 1 : 0;
}
