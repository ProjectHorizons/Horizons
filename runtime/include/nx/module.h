// Tables the recompiler emits for a module.
#pragma once

#include <cstddef>
#include <cstdint>

#include <nx/cpu.h>

namespace nx {

struct FuncEntry {
    uint64_t offset;  // module-relative guest address
    Fn fn;
};

struct Reloc {
    uint64_t offset;
    uint32_t type;
    uint32_t sym;
    int64_t addend;
};

struct Symbol {
    const char* name;
    uint64_t value;
    uint64_t size;
    uint8_t type;
    uint8_t bind;
    uint8_t imported;
};

// A hooks-file address named after a state or a vtable (prepare/recomp/states.h), as the recompiler resolved it
struct NamedOffset {
    const char* name;  // as the hooks file writes it: "%NpcActor.13"
    uint64_t offset;
};

struct ModuleInfo {
    const char* name;
    uint64_t base;  // load address the code was generated for
    uint64_t text, text_size, ro, ro_size, data, data_size, bss, bss_size;
    const FuncEntry* funcs;
    size_t func_count;
    const Reloc* relocs;
    size_t reloc_count;
    const Symbol* symbols;
    size_t symbol_count;
    const uint64_t* init_array;
    size_t init_count;
    const uint64_t* fini_array;
    size_t fini_count;
    uint8_t* const* hooked;  // a flag per function, on: nx_detour is called first (detours.cpp). An array of them for each
    uint64_t hooked_block;   // hooked_block bytes of the module: the functions that start there, in order
    const NamedOffset* names;  // the names its hooks file gave addresses, for NX_HOOK and NX_GATE by name
    size_t name_count;
};

constexpr uint32_t R_AARCH64_ABS64 = 257;
constexpr uint32_t R_AARCH64_GLOB_DAT = 1025;
constexpr uint32_t R_AARCH64_JUMP_SLOT = 1026;
constexpr uint32_t R_AARCH64_RELATIVE = 1027;

}  // namespace nx
