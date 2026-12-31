// nx/fps.h's helpers: at k = 1 each gives its value back, and over the k updates of a 1/30 s they do what one 30 Hz
// update did. Standalone:
//   c++ -std=c++20 -Iruntime/include tests/core/fps_test.cpp
// or through CMake (-DNX_TESTS=ON, ctest). Exit code 0: every case passed.
#include <cmath>
#include <cstdio>
#include <initializer_list>

#include <nx/fps.h>

nx::fps::State g_own;
nx::fps::State* nx::fps::g_state = &g_own;

namespace {

int g_failed = 0;

void expect(bool ok, const char* what, int k, int line) {
    if (!ok) std::printf("FAIL line %d (k %d): %s\n", line, k, what), g_failed++;
}
#define EXPECT(x) expect((x), #x, k, __LINE__)

bool near(float a, float b) { return std::fabs(a - b) <= 1e-5f * std::fmax(1.0f, std::fabs(b)); }

}  // namespace

int main() {
    using namespace nx::fps;
    for (int k : {1, 2, 3, 4}) {
        g_own.k = uint32_t(k);
        EXPECT(rate() == 30 * k);
        EXPECT(frames(90) == uint32_t(90 * k));
        if (k == 1) {  // the console's: every value as it is
            for (float v : {0.25f, 0.9f, -1.5f, 1.0f / 30}) {
                EXPECT(step(v) == v);
                EXPECT(chase(v) == v);
                EXPECT(decay(v) == v);
            }
        }
        // one 30 Hz update of each, then k updates of the scaled one
        for (float r : {0.05f, 0.25f, 0.9f}) {
            float x = 10, target = 2, y = 10, z = 10;
            const float x30 = x + (target - x) * r, z30 = z * r;
            for (int i = 0; i < k; i++) y += (target - y) * chase(r), z *= decay(r);
            EXPECT(near(y, x30));
            EXPECT(near(z, z30));
        }
        float moved = 0;
        for (int i = 0; i < k; i++) moved += step(1.5f);
        EXPECT(near(moved, 1.5f));
        int first = 0, last = 0;  // each 1/30 s has one first and one last update
        for (uint64_t t = 0; t < uint64_t(3 * k); t++) {
            g_own.tick = t;
            first += first_tick(), last += last_tick();
        }
        EXPECT(first == 3 && last == 3);
    }
    if (g_failed) return 1;
    std::puts("fps: all passed");
    return 0;
}
