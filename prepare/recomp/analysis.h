// The module and its analysis (ACNHRecomp's recomp/nso.py, ehframe.py, analysis.py): segments, symbols and
// relocations of an NSO; function bounds, PLT stubs and jump tables of its text.
#pragma once

#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "insn.h"

namespace rc {

constexpr unsigned R_AARCH64_ABS64 = 257, R_AARCH64_GLOB_DAT = 1025, R_AARCH64_JUMP_SLOT = 1026,
                   R_AARCH64_RELATIVE = 1027, R_AARCH64_TLSDESC = 1031;

struct Symbol {
    std::string name;
    uint64_t value = 0, size = 0;
    unsigned type = 0, bind = 0, shndx = 0;
    bool imported() const { return shndx == 0; }
};

struct Reloc {
    uint64_t offset = 0;
    uint32_t type = 0;
    uint32_t sym = 0;
    int64_t addend = 0;
};

struct Module {
    std::string name;
    std::vector<uint8_t> image;
    uint64_t text[2] = {}, ro[2] = {}, data[2] = {}, bss[2] = {};  // (start, size)
    std::vector<Symbol> symbols;
    std::vector<Reloc> relocs;
    std::map<int64_t, uint64_t> dynamic;
    std::vector<uint64_t> init_array, fini_array;
    uint64_t eh_frame_hdr[2] = {};
    uint32_t u32(uint64_t a) const;
    uint64_t u64(uint64_t a) const;
    bool in_text(uint64_t a) const { return a >= text[0] && a < text[0] + text[1]; }
    bool in_image(int64_t a) const { return a >= 0 && uint64_t(a) < image.size(); }
    std::string cstr(uint64_t a) const;
};

// A path given as UTF-8 (every path of RecompOptions, on every platform): a std::string opened as it is would be read
// in the ANSI code page on Windows, where a folder named "ção" is then not found (or another one is).
inline std::filesystem::path upath(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

// nso.load: throws std::runtime_error
Module load_nso(const std::string& path, const std::string& name);
Module load_nso_bytes(std::vector<uint8_t> raw, const std::string& name);

struct Fde {
    uint64_t start = 0, size = 0, lsda = 0, personality = 0;
};
std::vector<Fde> parse_ehframe(const Module& m);  // sorted by start

// addr -> (mnemonic, op_str) for the whole text (Capstone's lite disassembly), each one disassembled when first asked
// for. Several threads may ask word() and contains(), get() only one.
class Insns {
public:
    void init(const Module& m);
    uint32_t word(uint64_t a) const {
        uint32_t w;
        std::memcpy(&w, code_ + (a - t0_), 4);
        return w;
    }
    bool contains(uint64_t a) const;  // an address of the text whose word is an instruction
    // get(a, ("", "")): the pair, empty strings when absent
    using Text = std::pair<std::string, std::string>;
    const Text& get(uint64_t a) const;
    // fn(address, word) for each instruction with (word & mask) == bits, in address order
    template <class Fn>
    void each(uint32_t mask, uint32_t bits, Fn&& fn) const {
        for (uint64_t a = t0_; a < t0_ + 4 * n_; a += 4)
            if (const uint32_t w = word(a); (w & mask) == bits && contains(a)) fn(a, w);
    }

private:
    const uint8_t* code_ = nullptr;
    uint64_t t0_ = 0, n_ = 0;
    mutable std::vector<std::atomic<uint8_t>> known_;  // per word: 0 not looked at yet, 1 no instruction, 2 one
    mutable std::unordered_map<uint64_t, Text> text_;
};

struct Function {
    uint64_t start = 0, end = 0;
    bool fde = false;
    std::string name;
};

struct Analysis {
    const Module* module = nullptr;
    Insns insns;
    std::vector<Function> functions;  // sorted by start
    std::map<uint64_t, std::string> plt;           // stub -> import name
    std::map<uint64_t, std::string> plt_local;     // stub -> the module's own export it reaches
    std::map<uint64_t, std::string> got_imports;   // got slot -> import name
    std::map<uint64_t, std::string> got_local;
    std::map<uint64_t, std::vector<uint64_t>> jump_tables;  // br -> sorted targets
    // br -> sorted targets it may have besides: every one its instructions can compute, for a table whose address is
    // not known (jumptables.h). Only those in the function being emitted count; none becomes an entry.
    std::map<uint64_t, std::vector<uint64_t>> jump_windows;
    std::map<uint64_t, std::string> names;         // addr -> symbol name
    std::map<uint64_t, uint64_t> code_pointers;    // relocated slot -> the text address it holds
    std::vector<uint64_t> unresolved_br;
    // br -> what is not known of its jump table, for the report; it may go elsewhere than its targets
    std::map<uint64_t, std::string> jump_notes;

    // The addresses f's br at a is known to go to, sorted: its table's, and its window's that f holds
    std::vector<uint64_t> br_targets(const Function& f, uint64_t a) const;
    const Function* function_at(uint64_t a) const;
};

// analysis.analyze(m, log); jobs: its threads (0: one per processor), same result with any
void analyze(const Module& m, Analysis& an, const std::function<void(const std::string&)>& log, unsigned jobs = 0);

}  // namespace rc
