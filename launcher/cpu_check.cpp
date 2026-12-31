// The packages carry two players: acnh, built for x86-64-v3 (AVX2, FMA, BMI1/2, F16C, LZCNT, MOVBE: /arch:AVX2,
// -march=x86-64-v3), and acnh_compat, built for x86-64-v2 (SSE4.2, POPCNT: CMake's NX_X86_LEVEL=v2), for the CPUs
// without AVX2. The game folder's library is built at the level of the CPU that prepares it
// (gamelib.cpp). On a CPU below x86-64-v2 neither runs: they would stop at the first such instruction (0xc000001d on
// Windows). The launcher itself is built without any of it (launcher.cmake), so it can say why instead.
#include "launcher.h"

#include "platform/x86_level.h"
#if defined(__ANDROID__)
#include <fstream>
#include <string>
#endif

namespace launcher {

const char* cpu_missing_feature() {
#if defined(__ANDROID__)  // the game's code uses ARMv8.1's atomics (LSE)
    std::ifstream f("/proc/cpuinfo");
    for (std::string l; std::getline(f, l);)
        if (l.rfind("Features", 0) == 0 && l.find(" asimd") != std::string::npos)  // else it is not the CPU's own list
            return (l + " ").find(" atomics ") == std::string::npos ? "atomics" : nullptr;
    return nullptr;
#endif
    const int level = nx::x86::host();
    if (level == nx::x86::kNotX86 || level >= nx::x86::kV2) return nullptr;
    const char* m = nx::x86::missing(nx::x86::kV2);
    return m ? m : "SSE4.2";  // capped by NX_CPU_LEVEL=1
}

}  // namespace launcher
