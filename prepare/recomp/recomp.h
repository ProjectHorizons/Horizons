// Recompile an NSO module to C++ (ACNHRecomp's `python -m recomp`, ported): writes into out_dir
//   funcs.h           NXB (the module's load address) and nx/cpu.h; each function declares the ones it calls
//   table.cpp         nx::ModuleInfo: guest offset -> function, relocations, symbols, init arrays, segments
//   code_NNN.cpp      the functions, a translation unit per FILE_SIZE bytes of the module's code
//   hot_NNN.cpp       those of RecompOptions::hot, per HOT_FILES of these ranges: gamelib compiles them at a higher level
//   report.txt        coverage: unhandled instructions, unresolved indirect branches, jump tables not fully known
// Files whose text is unchanged are left alone (and keep their time stamps), so a rebuild compiles only what changed.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace rc {

// A recompiled function: its name in the generated code and its address, from the first module's
struct NamedFunction {
    std::string name;
    uint64_t address = 0;
};
using Exports = std::map<std::string, NamedFunction>;  // by symbol

// The paths are UTF-8 on every platform (prepare.cpp's; acnh_recomp reads its command line so on Windows).
struct RecompOptions {
    std::string nso;        // the module (exefs/main, sdk, subsdk0)
    std::string out_dir;
    std::string name = "main";
    uint64_t base = 0x4000000000ull;
    unsigned jobs = 0;      // 0: the cores
    std::string hooks;      // file of instruction addresses that call nx_hook first ("" none)
    std::string hooks_text; // or the same list as text
    std::vector<uint64_t> only;  // debug: only these functions
    bool comments = false;       // each statement with its instruction, to read (the compiler takes longer)
    std::vector<uint64_t> hot;   // functions (module offsets) that go in hot_NNN.cpp files; what is no function is ignored
    // An indirect call (blr) -> the function of this module it mostly calls: called by name when it is the target, as any
    // other is when it is not. What is no function is ignored. The same for the PLT stubs of what other modules export.
    std::map<uint64_t, uint64_t> likely;
    Exports imports;  // RecompResult::exports of the modules before
    bool probe_fstores = false;  // debug: each 32-bit float store calls nx_probe_fstore first (acnh/fps_probe.cpp)
    std::atomic<bool>* cancel = nullptr;
    std::function<void(const std::string&)> log;                  // its progress lines
    std::function<void(uint64_t done, uint64_t total)> progress;  // functions emitted
};

struct RecompResult {
    size_t functions = 0, files = 0;
    uint64_t handled = 0, unhandled = 0;
    Exports exports;
};

// Functions (their starts) by the file they go in: code_NNN.cpp, or hot_NNN.cpp for those of hot. By address, so one that
// appears, goes or turns hot changes its own files only.
std::map<std::string, std::vector<size_t>> translation_units(const std::vector<uint64_t>& starts, const std::vector<uint64_t>& hot);

// Throws std::runtime_error on a bad module.
RecompResult recompile(const RecompOptions& opt);

}  // namespace rc
