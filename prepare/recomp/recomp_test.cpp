// Host test of the recompiler's analysis (recomp/analysis.cpp) on tiny hand-made modules (no game code): a function
// whose FDE covers a jump table, with a second entry in its middle, before the table's br; the jump tables of
// tests/recomp/jump_tables.txt (jumptables.cpp); and which functions change
// callee-saved registers (clobbers.cpp), as the register cache uses it (regcache.cpp); the frame-rate rules of the
// hooks files (emit_fps.cpp) on tests/recomp/fps_rules.txt; loops, which read memory again each round; the files of the
// generated code (translation_units()).
//   recomp_test <jump_tables.txt> <fps_rules.txt>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <map>
#include <stdexcept>
#include <tuple>
#include <sstream>
#include <string>
#include <vector>

#include "analysis.h"
#include "clobbers.h"
#include "emitter.h"
#include "recomp.h"
#include "regcache.h"
#include "states.h"

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) failures++;
}

void put32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; i++) b[at + size_t(i)] = uint8_t(v >> (8 * i));
}
void put64(std::vector<uint8_t>& b, size_t at, uint64_t v) {
    for (int i = 0; i < 8; i++) b[at + size_t(i)] = uint8_t(v >> (8 * i));
}

std::string list(const std::vector<uint64_t>& v) {
    std::string s;
    for (uint64_t a : v) {
        char b[24];
        std::snprintf(b, sizeof b, "%s%#llx", s.empty() ? "" : " ", static_cast<unsigned long long>(a));
        s += b;
    }
    return "{" + s + "}";
}

// Unwind information at `at` of m's image: one function, [start, end)
void put_fde(rc::Module& m, size_t at, uint64_t start, uint64_t end) {
    // .eh_frame: a CIE without augmentation (absolute pointers) and the FDE
    put32(m.image, at, 9);  // CIE: length, id 0, version 1, "", code align 4, data align -8, return register 30
    m.image[at + 8] = 1, m.image[at + 9] = 0, m.image[at + 10] = 4, m.image[at + 11] = 0x78, m.image[at + 12] = 30;
    put32(m.image, at + 0x20, 20);    // FDE: length, CIE pointer, start, size
    put32(m.image, at + 0x24, 0x24);  // from this word to the CIE
    put64(m.image, at + 0x28, start);
    put64(m.image, at + 0x30, end - start);
    // .eh_frame_hdr: version 1, no eh_frame pointer, a udata4 count, udata4 (initial location, FDE) pairs
    const size_t hdr = at + 0x100;
    m.image[hdr] = 1, m.image[hdr + 1] = 0xff, m.image[hdr + 2] = 0x03, m.image[hdr + 3] = 0x03;
    put32(m.image, hdr + 4, 1);
    put32(m.image, hdr + 8, uint32_t(start));
    put32(m.image, hdr + 12, uint32_t(at + 0x20));
    m.eh_frame_hdr[0] = hdr, m.eh_frame_hdr[1] = 0x10;
}

// The function f (0x00-0x44, one FDE) and "mid", a symbol inside it (0x0c): the functions [0x00, 0x44) and
// [0x0c, 0x44) both hold the br at 0x28, whose table's case 0 (0x04) lies before mid. Cut to mid's bounds, that
// case would be lost and fall to the switch's default, a call into the middle of f.
rc::Module overlapping_jump_table() {
    static const uint32_t code[] = {
        0x14000004,  // 0x00 f:      b    disp
        0x52800140,  // 0x04 case0:  mov  w0, #10
        0xd65f03c0,  // 0x08         ret
        0xd503201f,  // 0x0c mid:    nop
        0x7100081f,  // 0x10 disp:   cmp  w0, #2
        0x54000148,  // 0x14         b.hi dflt
        0x10000741,  // 0x18         adr  x1, 0x100 (the table)
        0x38604822,  // 0x1c         ldrb w2, [x1, w0, uxtw]
        0x10ffff23,  // 0x20         adr  x3, case0
        0x8b020863,  // 0x24         add  x3, x3, x2, lsl #2
        0xd61f0060,  // 0x28         br   x3
        0x52800160,  // 0x2c case1:  mov  w0, #11
        0xd65f03c0,  // 0x30         ret
        0x52800180,  // 0x34 case2:  mov  w0, #12
        0xd65f03c0,  // 0x38         ret
        0x52800000,  // 0x3c dflt:   mov  w0, #0
        0xd65f03c0,  // 0x40         ret
    };
    const uint64_t text_size = sizeof code;
    rc::Module m;
    m.name = "test";
    m.image.assign(0x400, 0);
    for (size_t i = 0; i < sizeof code / 4; i++) put32(m.image, 4 * i, code[i]);
    m.text[0] = 0, m.text[1] = text_size;
    m.ro[0] = 0x100, m.ro[1] = 0x300;
    // the table: (case - case0) / 4
    m.image[0x100] = 0, m.image[0x101] = (0x2c - 0x04) / 4, m.image[0x102] = (0x34 - 0x04) / 4;
    put_fde(m, 0x200, 0, text_size);
    m.symbols.resize(2);
    m.symbols[1].name = "mid", m.symbols[1].value = 0x0c, m.symbols[1].shndx = 1;
    return m;
}

// A br to a pointer that is not known, in a function with a pointer to its middle: an error, not a call to that middle
void unknown_goto() {
    rc::Module m;
    m.name = "goto";
    m.image.assign(0x400, 0);
    put32(m.image, 0, 0xf9400001);  // ldr x1, [x0]
    put32(m.image, 4, 0xd61f0020);  // br  x1
    put32(m.image, 8, 0xd65f03c0);  // ret
    m.text[1] = 12;
    m.symbols.resize(1);
    put_fde(m, 0x200, 0, 12);
    m.relocs.push_back({0x100, rc::R_AARCH64_RELATIVE, 0, 8});
    rc::Analysis an;
    std::string error;
    try {
        rc::analyze(m, an, [](const std::string&) {});
    } catch (const std::exception& e) {
        error = e.what();
    }
    check(error.find("inside its function") != std::string::npos, "an unknown computed goto stops the recompiler: " + error);
}

// Every function in one file, and a function that turns hot leaves the files of the others as they were
void files() {
    const std::vector<uint64_t> starts = {0x0, 0x10, 0xbb80, 0xbb90, 0xbb800};
    using Units = std::map<std::string, std::vector<size_t>>;
    check(rc::translation_units(starts, {}) == Units{{"code_000.cpp", {0, 1}}, {"code_001.cpp", {2, 3}}, {"code_016.cpp", {4}}},
          "functions by address");
    check(rc::translation_units(starts, {0x10, 0xbb80, 0xbb800, 0x14}) ==
              Units{{"code_000.cpp", {0}}, {"code_001.cpp", {3}}, {"hot_000.cpp", {1, 2}}, {"hot_001.cpp", {4}}},
          "hot functions in files of their own");
}

// keeps: x19 saved and restored; breaks: x19 written; tails: branches to breaks; wraps: saves x19 around a call to it
void clobbers() {
    static const uint32_t code[] = {
        0xa9be7bfd,  // 0x00 keeps:  stp x29, x30, [sp, #-32]!
        0xf9000bf3,  // 0x04         str x19, [sp, #16]
        0xaa0003f3,  // 0x08         mov x19, x0
        0xf9400bf3,  // 0x0c         ldr x19, [sp, #16]
        0xa8c27bfd,  // 0x10         ldp x29, x30, [sp], #32
        0xd65f03c0,  // 0x14         ret
        0xaa0003f3,  // 0x18 breaks: mov x19, x0
        0xd65f03c0,  // 0x1c         ret
        0x17fffffe,  // 0x20 tails:  b   breaks
        0xa9be7bfd,  // 0x24 wraps:  stp x29, x30, [sp, #-32]!
        0xf9000bf3,  // 0x28         str x19, [sp, #16]
        0x97fffffb,  // 0x2c         bl  breaks
        0xf9400bf3,  // 0x30         ldr x19, [sp, #16]
        0xa8c27bfd,  // 0x34         ldp x29, x30, [sp], #32
        0xd65f03c0,  // 0x38         ret
        0xaa0003e8,  // 0x3c plain:  mov x8, x0
        0xd65f03c0,  // 0x40         ret
        0xd10043ff,  // 0x44 moves:  sub sp, sp, #16
        0xd65f03c0,  // 0x48         ret
    };
    rc::Module m;
    for (uint32_t w : code)
        for (int k = 0; k < 4; k++) m.image.push_back(uint8_t(w >> (8 * k)));
    m.text[1] = sizeof code;
    rc::Analysis an;
    an.module = &m;
    static const uint64_t bounds[] = {0x00, 0x18, 0x20, 0x24, 0x3c, 0x44, 0x4c};
    for (int k = 0; k < 6; k++) an.functions.push_back({bounds[k], bounds[k + 1], true, ""});
    const rc::Clobbers want = {{0x18, 1ull << 19}, {0x20, 1ull << 19}, {0x44, 1ull << 31}}, got = rc::analyze_clobbers(an);
    check(got == want, "the functions that change x19 or SP, and only those");

    // a call to breaks reloads x19, one to keeps does not; both reload x0 and the flag read later,
    // which an outlined callee may have set (cmp; ret) for its caller's branch, and write them before the call
    auto after = [&](const char* callee) {
        auto r = rc::regcache_apply({"void t(nx::CPU& c) {", "    nx::subs64(c, c.x[19], c.x[0]); c.x[2] = 1;", "    " + std::string(callee) + "(c);",
                                     "    c.x[0] = c.zf ? c.x[0] : c.x[19];", "    return;", "}"}, &got);
        const std::string& ln = r[r.size() - 4];
        return ln.substr(ln.find("(c);"));
    };
    check(after("t_00000018") == "(c); x0 = c.x[0]; x19 = c.x[19]; fl_.zf = c.zf;", "x19 is reloaded after " + after("t_00000018"));
    check(after("t_00000000") == "(c); x0 = c.x[0]; fl_.zf = c.zf;", "x19 is kept after " + after("t_00000000"));
    const std::string spill = "c.nf = fl_.nf; c.zf = fl_.zf; c.cf = fl_.cf; c.vf = fl_.vf; ";
    for (const char* callee : {"t_00000000", "nx::call"}) {
        auto r = rc::regcache_apply({"void t(nx::CPU& c) {", "    nx::subs64(c, c.x[19], c.x[0]);", "    " + std::string(callee) + "(c);", "    return;", "}"}, &got);
        check(r[r.size() - 3].find(spill + callee) != std::string::npos, std::string("flags before the call: ") + callee);
    }
    auto r = rc::regcache_apply({"void t(nx::CPU& c) {", "    nx::subs64(c, c.x[19], c.x[0]);", "    return;", "}"}, &got);
    check(r[r.size() - 2].find(spill + "return;") != std::string::npos, "flags before a return");
}

// Locals are filled where they are read and flags computed where one is; a line that may do nothing ends no value's life
void register_cache() {
    auto line = [](std::vector<std::string> body, size_t k) {  // what becomes of body[k]
        const size_t n = body.size();
        body.insert(body.begin(), "void t(nx::CPU& c) {"), body.push_back("}");
        auto r = rc::regcache_apply(std::move(body), nullptr);
        return r[r.size() - 1 - n + k];
    };
    auto is = [&](std::vector<std::string> body, size_t k, const char* want) {
        const std::string got = line(std::move(body), k);
        check(got == want, "register cache: " + got);
    };
    const std::string cmp = "    nx::subs32(c, uint32_t(c.x[1]), 0x5);", set = "    nx::set_nzcv(c, 0);", jump = "    if (c.zf) goto L_10;", to = "L_10:;";
    is({cmp, jump, set, to, set}, 0, "    fl_.zf = uint32_t(x1) == 0x5;");
    is({cmp, "    if (!c.cf || c.zf) goto L_10;", set, to, set}, 0, "    fl_.zf = uint32_t(x1) == 0x5; fl_.cf = uint32_t(x1) >= 0x5;");
    is({cmp, jump, to, "    return;"}, 0, "    nx::subs32(fl_, uint32_t(x1), 0x5);");  // the caller may read them all
    is({"    nx::adds64(c, c.x[1], c.x[2], 0);", "    if (c.lt) goto L_10;", set, to, set}, 0, "    nx::adds64(fl_, x1, x2, 0);");  // the overflow
    is({"    nx::adds64(c, c.x[1], c.x[2], c.cf);", "    if (c.zf) goto L_10;", set, to, set}, 0, "    nx::adds64(fl_, x1, x2, fl_.cf);");
    is({cmp, "    if (c.zf) nx::subs32(c, uint32_t(c.x[2]), 0x1); else nx::set_nzcv(c, 4);", jump, set, to, set}, 1,
       "    if (fl_.zf) { fl_.zf = uint32_t(x2) == 0x1; } else { fl_.zf = 1; }");
    is({"    nx::fcmp<float>(c, c.v[0].f32[0], c.v[1].f32[0]);", "    if (c.lt) goto L_10;", set, to, set}, 0,
       "    fl_.lt = !(vr0.f32[0] >= vr1.f32[0]);");  // true for a NaN, as N != V is
    // a value from before an if that writes it is still read after it
    is({"    c.x[1] = 7;", "    nx::call(c, c.x[2]);", "    if (c.x[0]) c.x[1] = 8;", "    c.x[3] = c.x[1];", "    return;"}, 1,
       "    c.x[1] = x1; nx::call(c, x2); x0 = c.x[0]; x1 = c.x[1];");
    is({"    if (c.x[0]) nx::call(c, c.x[2]);", "    c.x[3] = c.x[1];", "    return;"}, 0, "    if (x0) { nx::call(c, x2); x1 = c.x[1]; }");
    // the return of a hook that ran is one of two ways on
    is({"    { bool run_ = true; nx_hook_entry(c, 1, run_); if (!run_) return; } c.x[3] = c.x[1];", "    return;"}, 0,
       "    { bool run_ = true; nx_hook_entry(c, 1, run_); x1 = c.x[1]; if (!run_) return; } x3 = x1;");
    // a hook before a tail call that may not be taken: the way on reads what the hook wrote
    const std::string hook = "    nx_hook(c, 1); ", entry = "    { bool run_ = true; nx_hook_entry(c, 1, run_); if (!run_) return; } ",
                      tail = "if (!c.x[0]) { main_00000010(c); return; }", use = "    c.x[3] = c.x[1];", w = "    c.x[1] = 7;";
    is({w, hook + tail, use, "    return;"}, 1,
       "    c.x[1] = x1; nx_hook(c, 1); x0 = c.x[0]; x1 = c.x[1]; if (!x0) { c.x[1] = x1; main_00000010(c); return; }");
    is({entry + tail, use, "    return;"}, 0,
       "    { bool run_ = true; nx_hook_entry(c, 1, run_); x0 = c.x[0]; x1 = c.x[1]; if (!run_) return; } "
       "if (!x0) { main_00000010(c); return; }");
    is({w, hook + "switch (c.x[0]) { case 1: goto L_10; case 2: { main_00000010(c); return; } }", use, to, use, "    return;"}, 1,
       "    c.x[1] = x1; nx_hook(c, 1); x0 = c.x[0]; x1 = c.x[1]; switch (x0) { case 1: goto L_10; case 2: { c.x[1] = x1; main_00000010(c); return; } }");
    // a hook on a ccmp nobody reads
    is({hook + "if (c.zf) nx::subs32(c, uint32_t(c.x[2]), 0x1); else nx::set_nzcv(c, 4);", set, "    return;"}, 0,
       "    nx_hook(c, 1); x2 = c.x[2]; fl_.zf = c.zf; if (fl_.zf) {  } else {  }");
    // the fence at the head of a loop (NX_LOOP) stays where it is
    is({to, "    NX_LOOP;", "    c.x[1] = *(M32*)(c.x[2]);", "    if (c.x[1]) goto L_10;", "    return;"}, 1, "    NX_LOOP;");
    // a loop: read at its start in the next round
    is({to, "    c.x[3] = c.x[1];", "    nx::call(c, c.x[2]);", "    goto L_10;"}, 2, "    c.x[3] = x3; nx::call(c, x2); x1 = c.x[1]; x2 = c.x[2];");
}

// What calls and returns must write of x8-x17 and the flags: only what is read on the other side
void liveness() {
    static const uint32_t code[] = {
        0xeb00001f,  // 0x00 compares: cmp x0, x0       an outlined function: its caller branches on the flags
        0xd65f03c0,  // 0x04           ret
        0xf9400128,  // 0x08 reads9:   ldr x8, [x9]     an outlined function that takes x9
        0xd65f03c0,  // 0x0c           ret
        0xeb00001f,  // 0x10 plain:    cmp x0, x0       nobody reads its flags
        0xd2800028,  // 0x14           mov x8, #1
        0xd65f03c0,  // 0x18           ret
        0xd2800029,  // 0x1c caller:   mov x9, #1
        0x97fffff8,  // 0x20           bl  compares     x9 lives across it
        0x540000a0,  // 0x24           b.eq 0x38
        0x97fffff8,  // 0x28           bl  reads9
        0xeb1f011f,  // 0x2c           cmp x8, xzr      reads what reads9 returned
        0x97fffff8,  // 0x30           bl  plain
        0xd63f0060,  // 0x34           blr x3
        0x14000001,  // 0x38           b   passes
        0x17fffff3,  // 0x3c passes:   b   reads9       with the x9 of its own caller
    };
    rc::Module m;
    for (uint32_t w : code)
        for (int k = 0; k < 4; k++) m.image.push_back(uint8_t(w >> (8 * k)));
    m.text[1] = sizeof code;
    rc::Analysis an;
    an.module = &m;
    static const uint64_t bounds[] = {0x00, 0x08, 0x10, 0x1c, 0x3c, 0x40};
    for (int k = 0; k < 5; k++) an.functions.push_back({bounds[k], bounds[k + 1], true, ""});
    const rc::Liveness live = rc::analyze_liveness(an, {}, {});
    const uint64_t x8 = 1 << 8, x9 = 1 << 9;
    auto is = [&](uint64_t f, uint64_t in, uint64_t out, uint64_t call, const char* what) {
        const rc::Live& l = live.at(f);
        check(l.in == in && l.out == out && l.call == call, std::string("live: ") + what + " " + list({l.in, l.out, l.call}));
    };
    is(0x00, x9, rc::NZCV | x9, 0, "compares returns its flags and lets x9 through");
    is(0x08, x9, x8, 0, "reads9 takes x9 and returns x8");
    is(0x10, 0, x8, 0, "nobody reads plain's flags; x8 may be where the indirect call puts its result");
    is(0x1c, 0, 0, 0, "caller takes nothing, and nothing lives across its indirect call");
    is(0x3c, x9, 0, 0, "passes hands x9 on");

    auto line = [&](uint64_t f, const char* call) {
        auto r = rc::regcache_apply({"void t(nx::CPU& c) {", "    c.x[8] = 1; c.x[9] = 2; nx::subs64(c, c.x[19], c.x[0]);",
                                     "    " + std::string(call), "}"}, nullptr, &live, f);
        return r[r.size() - 2];
    };
    check(line(0x10, "t_00000000(c); return;") == "    c.x[9] = x9; t_00000000(c); return;",
          "only x9 before a call: " + line(0x10, "t_00000000(c); return;"));
    check(line(0x10, "nx::call(c, c.x[0]); return;").find("c.nf") == std::string::npos, "no flags before an indirect call");
    check(line(0x10, "nx::call(c, c.x[0]); return;").find("c.x[8] = x8") != std::string::npos, "where a result goes");
    check(line(0x10, "nx::call(c, c.x[8]);").find("c.x[8] = x8") == std::string::npos, "x8 is only the target");
    check(line(0x10, "nx::svc(c, 1); return;").find("c.nf") != std::string::npos, "everything before a system call");
    check(line(0x00, "return;") == "    c.x[9] = x9; c.nf = fl_.nf; c.zf = fl_.zf; c.cf = fl_.cf; c.vf = fl_.vf; return;",
          "the flags a caller reads before " + line(0x00, "return;"));
    const std::string x18 = rc::regcache_apply({"void t(nx::CPU& c) {", "    c.x[18] = 1;", "    t_00000000(c); return;", "}"}, nullptr, &live, 0x10)[3];
    check(x18 == "    c.x[18] = x18; t_00000000(c); return;", "x18, whose bit the flags use: " + x18);
}

// Callee-saved registers stay in locals: the context gets one only for a callee that reads it, or a caller that finds it
// changed
void own_registers() {
    static const uint32_t code[] = {
        0xa9be4ff4,  // 0x00 keeps:   stp x20, x19, [sp, #-32]!
        0x6d0123e9,  // 0x04          stp d9, d8, [sp, #16]
        0xaa0003f3,  // 0x08          mov x19, x0
        0x1e204008,  // 0x0c          fmov s8, s0
        0x9400000c,  // 0x10          bl  reads19        needs keeps' x19
        0xd63f0260,  // 0x14          blr x19            needs none
        0x9400000c,  // 0x18          bl  sets20         changes keeps' x20
        0xaa1403e0,  // 0x1c          mov x0, x20
        0x1e204100,  // 0x20          fmov s0, s8
        0x6d4123e9,  // 0x24          ldp d9, d8, [sp, #16]
        0xa8c24ff4,  // 0x28          ldp x20, x19, [sp], #32
        0xd65f03c0,  // 0x2c          ret
        0xd503201f,  // 0x30          nop
        0xd503201f,  // 0x34          nop
        0xd503201f,  // 0x38          nop
        0xd503201f,  // 0x3c          nop
        0xf9400260,  // 0x40 reads19: ldr x0, [x19]      an outlined function
        0xd65f03c0,  // 0x44          ret
        0xaa0103f4,  // 0x48 sets20:  mov x20, x1        an outlined function
        0xd65f03c0,  // 0x4c          ret
        0xf81f0ff3,  // 0x50 passes:  str x19, [sp, #-16]!
        0xaa0003f3,  // 0x54          mov x19, x0
        0xf84107f3,  // 0x58          ldr x19, [sp], #16
        0x17fffff9,  // 0x5c          b   reads19        with its caller's x19: the save was a read
        0xaa0003f4,  // 0x60 changes: mov x20, x0        its caller finds x20 changed
        0x17fffff7,  // 0x64          b   reads19
    };
    rc::Module m;
    m.name = "t";
    for (uint32_t w : code)
        for (int k = 0; k < 4; k++) m.image.push_back(uint8_t(w >> (8 * k)));
    m.text[1] = sizeof code;
    rc::Analysis an;
    an.module = &m;
    static const uint64_t bounds[] = {0x00, 0x40, 0x48, 0x50, 0x60, 0x68};
    for (int k = 0; k < 5; k++) an.functions.push_back({bounds[k], bounds[k + 1], true, ""});
    rc::Saves saves;
    const rc::Clobbers clob = rc::analyze_clobbers(an, &saves);
    const rc::Liveness live = rc::analyze_liveness(an, clob, saves);
    const uint64_t x19 = 1 << 19, x20 = 1 << 20;
    check((live.at(0x00).in & rc::OWN) == 0, "keeps reads nothing of its caller's");
    check((live.at(0x40).in & rc::OWN) == x19 && live.at(0x40).changed == 0, "reads19 takes x19");
    check((live.at(0x48).in & rc::OWN) == 0 && live.at(0x48).changed == x20, "sets20 returns x20");
    check((live.at(0x50).in & rc::OWN) == x19, "passes hands its caller's x19 on");

    rc::Emitter e(an, "t");
    e.comments = true;
    e.clobbers = &clob, e.live = &live, e.saves = &saves;
    for (const rc::Function& f : an.functions) e.index[f.start] = e.index.size();
    std::map<uint64_t, std::string> out;
    for (const rc::Function& f : an.functions) out[f.start] = e.function(f);
    auto has = [&](uint64_t f, const char* what) { return out[f].find(what) != std::string::npos; };
    auto stmt = [&](uint64_t f, const char* what) {  // the line with it
        const size_t k = out[f].find(what);
        const size_t b = out[f].rfind('\n', k) + 1;
        return k == std::string::npos ? std::string() : out[f].substr(b, out[f].find('\n', k) - b);
    };
    check(has(0x00, "x19 = 0, x20 = 0") && !has(0x00, "vr8 = c."), "keeps does not load its caller's: " + stmt(0x00, "x19 ="));
    check(has(0x00, "/* its caller's, in a local there */ // stp d9, d8"), "nor store them");
    check(stmt(0x00, "t_00000040(c)").find("c.x[19] = x19;") != std::string::npos, "x19 for reads19");
    check(stmt(0x00, "nx::call(c").find("c.x[19]") == std::string::npos, "nothing for an indirect call");
    check(stmt(0x00, "t_00000048(c)").find("x20 = c.x[20];") != std::string::npos, "x20 from sets20");
    check(stmt(0x00, "// ret").find("c.x[19]") == std::string::npos && stmt(0x00, "// ret").find("c.v[8]") == std::string::npos,
          "nothing on return: " + stmt(0x00, "// ret"));
    check(stmt(0x48, "// ret").find("c.x[20] = x20;") != std::string::npos, "sets20 writes x20 on return");
    check(has(0x50, "x19 = c.x[19]") && stmt(0x50, "t_00000040(c)").find("c.x[19] = x19;") != std::string::npos,
          "passes loads x19 and hands it on");
    check(stmt(0x60, "t_00000040(c)").find("t_00000040(c); c.x[20] = x20;") != std::string::npos,
          "changes writes x20 after its tail call: " + stmt(0x60, "t_00000040(c)"));

    // a call that mostly goes to reads19: by name, with the same registers around it
    std::string likely = stmt(0x00, "nx::call(c");
    const std::string any = "nx::call(c, ";
    likely.replace(likely.find(any), any.size(), "nx_likely<t_00000040>(c, NX_BASE + 0x40ull, ");
    e.likely[0x14] = {"t_00000040", 0x40};
    out[0x00] = e.function(an.functions[0]);
    check(stmt(0x00, "nx_likely<") == likely, "a likely target: " + stmt(0x00, "nx_likely<"));
    // declared before the function: a declaration inside it makes clang take the function for one that never runs (emit.cpp)
    const std::string declared = "void t_00000040(nx::CPU&), t_00000048(nx::CPU&);\nvoid t_00000000(nx::CPU& NX_RESTRICT c) {\n";
    check(out[0x00].compare(0, declared.size(), declared) == 0 && out[0x00].find("(nx::CPU&", declared.size()) == std::string::npos,
          "the declarations come first: " + out[0x00].substr(0, 200));
}

// A PLT stub calls what it reaches in another module by name too, when it is known
void stubs() {
    rc::Module m;
    m.image.resize(16);
    size_t at = 0;
    for (uint32_t word : {0x90000010, 0xf9400611, 0x91002210, 0xd61f0220})  // adrp x16, 0; ldr x17, [x16, #8]; add x16, x16, #8; br x17
        put32(m.image, at, word), at += 4;
    m.text[1] = 16;
    rc::Analysis an;
    an.module = &m;
    an.functions = {{0, 16, true, ""}};
    rc::Emitter e(an, "t");
    e.index[0] = 0;
    check(e.function(an.functions[0]).find(" nx::call(c, x17); return; }") != std::string::npos, "a stub");
    e.likely[0xc] = {"sdk_00001000", 0x10001000};
    const std::string text = e.function(an.functions[0]);
    check(text.find("void sdk_00001000(nx::CPU&);\n") == 0 &&
              text.find(" nx_likely<sdk_00001000>(c, NX_BASE + 0x10001000ull, x17); return; }") != std::string::npos,
          "a stub of a known function: " + text);
}

// Every loop reads memory again each round (NX_LOOP, recomp.cpp): one may wait for another thread
void loops() {
    static const uint32_t code[] = {
        0xb9400109,  // 0x00 wait: ldr  w9, [x8]
        0x7100053f,  // 0x04       cmp  w9, #1
        0x54ffffc0,  // 0x08       b.eq wait
        0x34000049,  // 0x0c       cbz  w9, done
        0xd503201f,  // 0x10       nop
        0xd65f03c0,  // 0x14 done: ret
    };
    rc::Module m;
    m.image.resize(sizeof code);
    for (size_t k = 0; k < sizeof code / 4; k++) put32(m.image, 4 * k, code[k]);
    m.text[1] = sizeof code;
    rc::Analysis an;
    an.module = &m;
    an.functions = {{0x00, sizeof code, true, ""}};
    auto emit = [](const rc::Analysis& a) {
        rc::Emitter e(a, "t");
        for (const rc::Function& f : a.functions) e.index[f.start] = e.index.size();
        return e.function(a.functions.front());
    };
    const std::string text = emit(an);
    check(text.find("L_0:;\n    NX_LOOP;\n") != std::string::npos, "a wait reads its flag again: " + text);
    check(text.find("L_14:;\n    NX_LOOP;") == std::string::npos, "nothing where no branch goes back");
    const rc::Module table = overlapping_jump_table();
    rc::Analysis back;
    rc::analyze(table, back, [](const std::string&) {});
    check(emit(back).find("L_4:;\n    NX_LOOP;\n") != std::string::npos, "a jump table's branch back is a loop too");
}

// Multiply-adds and conversions of a whole register go as one operation (nx/cpu.h: vfma, vcvtzs; tests/core/vector_test.cpp),
// not lane by lane
void vectors() {
    static const std::pair<uint32_t, const char*> code[] = {
        {0x4e22cc20, "nx::vfma(nx::vget<float>(vr1), nx::vget<float>(vr2), nx::vget<float>(vr0))"},  // fmla v0.4s, v1.4s, v2.4s
        {0x4ea2cc20, "nx::vfma(-nx::vget<float>(vr1), nx::vget<float>(vr2), nx::vget<float>(vr0))"},  // fmls v0.4s, v1.4s, v2.4s
        {0x4fa21020, "nx::vsplat<uint32_t>(vr2.u32[1])"},  // fmla v0.4s, v1.4s, v2.s[1]
        {0x4e62cc20, "nx::vfma(nx::vget<double>(vr1)"},    // fmla v0.2d, v1.2d, v2.2d
        {0x0e22cc20, "std::fma(S0.f32[0], S1.f32[0], O.f32[0])"},  // fmla v0.2s, v1.2s, v2.2s
        {0x4ea1b820, "nx::vcvtzs(vr1)"},                   // fcvtzs v0.4s, v1.4s
    };
    for (const auto& [word, wanted] : code) {
        rc::Module m;
        m.image.resize(8);
        put32(m.image, 0, word);
        put32(m.image, 4, 0xd65f03c0);  // ret
        m.text[1] = 8;
        rc::Analysis an;
        an.module = &m;
        an.functions = {{0x00, 8, true, ""}};
        rc::Emitter e(an, "t");
        e.index[0] = 0;
        const std::string text = e.function(an.functions.front());
        check(text.find(wanted) != std::string::npos, std::string("a vector operation as ") + wanted + ": " + text);
    }
}

// The start of every function asks for a mod's hook, by its place in its block's flags: the one set_detour turns on
// (runtime/src/mods/detours.cpp; tests/mods/detours_test.cpp runs such functions)
void mod_hooks() {
    static const uint32_t code[] = {
        0x91000400,  // 0x00 f: add x0, x0, #1
        0xd65f03c0,  // 0x04    ret
        0x94000000,  // 0x08 g: bl  g
        0xd65f03c0,  // 0x0c    ret
    };
    // the two twice: at the module's start, and around the end of the first block
    constexpr uint64_t B = rc::HOOKED_BLOCK;
    const std::vector<uint64_t> starts = {0x00, 0x08, B - 8, B, B + 8};
    const std::vector<std::string> flags = {"_0[0]", "_0[1]", "_0[2]", "_1[0]", "_1[1]"};
    rc::Module m;
    m.text[1] = B + 16;
    m.image.resize(m.text[1]);
    rc::Analysis an;
    an.module = &m;
    for (uint64_t a : starts) {
        for (size_t k = 0; k < 2; k++) put32(m.image, a + 4 * k, code[(a % 16) / 4 + k]);
        an.functions.push_back({a, a + 8, true, ""});
    }
    rc::Emitter e(an, "t");
    std::vector<size_t> sizes;
    e.index = rc::hooked_places(starts, m.text[1], sizes);
    check(sizes == std::vector<size_t>{3, 2}, "the functions of each block");
    for (size_t n = 0; n < starts.size(); n++) {
        const std::string text = e.function(an.functions[n]);
        const std::string want = "    if (t_hooked" + flags[n] + " && nx_detour(c, ";
        const size_t at = text.find(want), line = text.find('\n', text.find('{')) + 1;
        check(at == line, "a mod's hook before all else: " + text.substr(line, text.find('\n', line) - line));
        if (at != line) continue;
        check(text.substr(line, text.find('\n', line) - line).find("ull)) [[unlikely]] return;") != std::string::npos,
              "nothing more when the hook ran");
        check(text.find("_hooked_", at + want.size()) == std::string::npos, "asked once");
    }
}

// A module of jump_tables.txt, and what must be found in it
struct Case {
    rc::Module m;
    std::vector<uint64_t> functions;
    rc::Clobbers clobbers;  // what they may change (0: nothing)
    struct Expect {
        uint64_t br;
        std::string kind;
        std::vector<uint64_t> targets;
    };
    std::vector<Expect> expect;
};

std::vector<Case> read_cases(const char* path) {
    std::vector<Case> out;
    std::ifstream in(path);
    for (std::string line; std::getline(in, line);) {
        std::istringstream ls(line);
        std::vector<std::string> w;
        for (std::string s; ls >> s;) w.push_back(s);
        if (w.empty() || w[0] == "#") continue;
        auto hex = [&](size_t k) { return std::stoull(w.at(k), nullptr, 16); };
        auto rest = [&](size_t k) {
            std::vector<uint64_t> v;
            for (; k < w.size(); k++) v.push_back(hex(k));
            return v;
        };
        if (w[0] == "module") {
            rc::Module& m = out.emplace_back().m;
            m.name = w.at(1);
            m.image.assign(0x4000, 0);
            m.text[0] = 0x1000, m.ro[0] = 0x2000, m.ro[1] = 0x2000;
            m.symbols.resize(1);
            continue;
        }
        Case& c = out.at(out.size() - 1);
        if (w[0] == "symbol") {
            rc::Symbol s;
            s.name = w.at(1), s.value = hex(2), s.shndx = 1;
            c.m.symbols.push_back(s);
        } else if (w[0] == "end") {
            c.m.text[1] = hex(1) - 0x1000;
        } else if (w[0] == "bytes" || w[0] == "half") {
            size_t at = hex(1);
            for (uint64_t v : rest(2)) {
                c.m.image.at(at++) = uint8_t(v);
                if (w[0] == "half") c.m.image.at(at++) = uint8_t(v >> 8);
            }
        } else if (w[0] == "fde") {
            put_fde(c.m, 0x3000, hex(1), hex(2));
        } else if (w[0] == "pointers") {
            for (size_t k = 2; k < w.size(); k++)
                if (hex(k)) c.m.relocs.push_back({hex(1) + 8 * (k - 2), rc::R_AARCH64_RELATIVE, 0, int64_t(hex(k))});
        } else if (w[0] == "functions") {
            c.functions = rest(1);
        } else if (w[0] == "clobbers") {
            uint64_t& mask = c.clobbers[hex(1)];
            for (size_t k = 2; k < w.size(); k++) mask |= 1ull << (w[k] == "sp" ? 31 : std::stoi(w[k].substr(1)));
        } else if (w[0] == "expect") {
            c.expect.push_back({hex(1), w.at(2), rest(3)});
        } else {
            const std::string& x = w.at(2);
            const bool many = x[0] == 'x' && x.size() > 1 &&
                              std::all_of(x.begin() + 1, x.end(), [](unsigned char ch) { return std::isdigit(ch); });
            const int n = many ? std::stoi(x.substr(1)) : 1;
            for (int k = 0; k < n; k++) put32(c.m.image, hex(0) + 4 * size_t(k), uint32_t(hex(1)));
        }
    }
    return out;
}

void jump_tables(const char* path) {
    const std::vector<Case> cases = read_cases(path);
    check(!cases.empty(), std::string("modules in ") + path);
    for (const Case& c : cases) {
        rc::Analysis an;
        rc::analyze(c.m, an, [](const std::string&) {});
        std::vector<uint64_t> starts;
        for (const rc::Function& f : an.functions) starts.push_back(f.start);
        check(starts == c.functions, c.m.name + ": functions " + list(starts));
        const rc::Clobbers changed = rc::analyze_clobbers(an);
        for (auto& [f, mask] : c.clobbers) {
            const uint64_t got = changed.count(f) ? changed.at(f) : 0;
            check(got == mask, c.m.name + ": what " + list({f}) + " may change, as a mask " + list({got}));
        }
        for (const Case::Expect& e : c.expect) {
            const std::vector<uint64_t> table = an.jump_tables[e.br], window = an.jump_windows[e.br];
            const std::string note = an.jump_notes[e.br];
            bool ok;
            if (e.kind == "table") {
                ok = table == e.targets && window.empty() && note.empty();
            } else if (e.kind == "window") {
                ok = note.find("all") != std::string::npos && window.size() == (0x1000 + c.m.text[1] - e.targets.at(0)) / 4 &&
                     window.front() == e.targets[0] && window.back() == 0x1000 + c.m.text[1] - 4;
            } else if (e.kind == "noted") {
                ok = table == e.targets && window.empty() && note.find("missing") != std::string::npos;
            } else {
                ok = table.empty() && std::count(an.unresolved_br.begin(), an.unresolved_br.end(), e.br) == 1 &&
                     (note.find("looks") != std::string::npos) == (e.kind == "unresolved");
            }
            check(ok, c.m.name + ": " + e.kind + ", table " + list(table) + ", window of " + std::to_string(window.size()) +
                          (note.empty() ? "" : ", " + note));
        }
    }
}

// Each function of the module, emitted with these hooks-file lines
std::map<uint64_t, std::string> emit_all(const rc::Analysis& an, const std::string& rules) {
    rc::Emitter e(an, "fps");
    e.comments = true;
    std::istringstream in(rules);
    std::tie(e.hooks, e.rules) = rc::parse_hooks(in);
    for (const rc::Function& f : an.functions) e.index[f.start] = e.index.size();
    std::map<uint64_t, std::string> out;
    for (const rc::Function& f : an.functions) out[f.start] = e.function(f);
    return out;
}

// tests/recomp/fps_rules.txt
void fps_rules(const char* path) {
    rc::Module m;
    m.name = "fps";
    m.image.assign(0x4000, 0);
    m.text[0] = 0x1000, m.ro[0] = 0x2000, m.ro[1] = 0x2000;
    m.symbols.resize(1);
    std::string rules;
    std::vector<std::pair<uint64_t, std::string>> emits;
    std::vector<std::string> rejects;
    std::ifstream in(path);
    for (std::string line; std::getline(in, line);) {
        std::istringstream ls(line);
        std::vector<std::string> w;
        for (std::string s; ls >> s;) w.push_back(s);
        if (w.empty() || w[0] == "#") continue;
        auto hex = [&](size_t k) { return std::stoull(w.at(k), nullptr, 16); };
        auto after = [&](size_t words) {  // the line after its first words
            size_t at = 0;
            for (size_t k = 0; k < words; k++) at = line.find_first_not_of(" \t", line.find(w[k], at) + w[k].size());
            return std::string(rc::strip(line.substr(at)));
        };
        if (w[0] == "symbol") {
            rc::Symbol s;
            s.name = w.at(1), s.value = hex(2), s.shndx = 1;
            m.symbols.push_back(s);
        } else if (w[0] == "end") {
            m.text[1] = hex(1) - 0x1000;
        } else if (w[0] == "word") {
            for (size_t k = 2; k < w.size(); k++) put32(m.image, hex(1) + 4 * (k - 2), uint32_t(hex(k)));
        } else if (w[0] == "rule") {
            rules += after(1) + "\n";
        } else if (w[0] == "emits") {
            emits.push_back({hex(1), after(2)});
        } else if (w[0] == "rejects") {
            rejects.push_back(after(1));
        } else {
            put32(m.image, hex(0), uint32_t(hex(1)));
        }
    }
    rc::Analysis an;
    rc::analyze(m, an, [](const std::string&) {});
    const std::map<uint64_t, std::string> code = emit_all(an, rules);
    for (auto& [a, want] : emits) {
        bool ok = false;
        std::istringstream text(code.at(an.function_at(a)->start));
        for (std::string ln; std::getline(text, ln);) ok |= rc::starts_with(rc::strip(ln), want);
        check(ok, "frame-rate rule at " + list({a}) + ": " + want);
    }
    for (const std::string& line : rejects) {
        const size_t sep = line.find(" : ");
        const std::string rule = rc::replace_all(line.substr(0, sep), ";", "\n"), want = line.substr(sep + 3);
        std::string got = "no error";
        try {
            emit_all(an, rule);
        } catch (const std::runtime_error& e) {
            got = e.what();
        }
        check(got.find(want) != std::string::npos, "frame-rate rule " + rule + ": " + got);
    }
}

// Hooks-file addresses named after a state or a vtable (states.h), on made-up machines and vtables
void state_anchors() {
    rc::StateMachine fish, bird, other;
    fish.states[0] = {"State::cWait", 0, {{0x100, 0}, {0x110, 0}, {0, 0}}};
    fish.states[1] = {"State::cEscape", 0, {{0, 0}, {0x120, 0}, {0, 0}}};
    bird.states[0] = {"State::cWait", 0, {{0x200, 0}, {0x210, 0}, {0, 0}}};
    bird.states[1] = {"State::cFly", 0, {{0, 0}, {0x40, 1}, {0, 0}}};  // a virtual update: no function to name
    other = fish;  // another machine of the same class: the same functions
    const std::vector<rc::Vtable> vtables = {{0x5000, {0x300, 0x310, 0x320}, {"InsectFly"}},
                                            {0x5100, {0x300, 0x410, 0x420}, {"InsectBee", "InsectBase"}},
                                            {0x5200, {0x300, 0x510}, {"InsectBase"}}};
    int asked = 0, vasked = 0;
    const auto resolve = [&](const std::string& text) {
        try {
            return rc::resolve_names(
                text, nullptr,
                [&](uint64_t init, uint64_t name) {
                    asked++;
                    check(init == 0x10 && name == 0x20, "the states line says where initialize and setName are");
                    return std::vector<rc::StateMachine>{fish, bird, other};
                },
                [&] { return vasked++, vtables; });
        } catch (const std::runtime_error& e) {
            return std::string("error: ") + e.what();
        }
    };
    const std::string plain = "1000 frames 30\n";
    check(resolve(plain) == plain && asked == 0, "a list naming no state is left as it is");
    check(resolve("states 10 20\n" + plain) == "# states 10 20\n" + plain && asked == 0, "no state named: none asked for");
    std::string got = resolve("states 10 20\n@State::cEscape.update+1c frames 30  # c\n@State::cFly/State::cWait.enter step\n");
    check(got == "# states 10 20\n13c frames 30  # c\n200 step\n" && asked == 1, "anchors resolved: " + got);
    got = resolve("states 10 20\n@State::cWait.update frames\n");
    check(rc::contains(got, "2 functions (110, 210): name another state of its machine"), "an ambiguous state: " + got);
    got = resolve("states 10 20\n@State::cFly.update frames\n");
    check(rc::contains(got, "no machine has a state State::cFly with a direct update"), "a virtual function: " + got);
    got = resolve("@State::cWait.update frames\n");
    check(rc::contains(got, "no `states <initialize> <setName>` line"), "no states line: " + got);
    got = resolve("states 10 20\n@State::cWait.run frames\n");
    check(rc::contains(got, "not `@[other/]state.enter|update|exit[+offset]`"), "a role that is none: " + got);
    got = resolve("%InsectBee.2+8 frames\n%InsectBase.0 step\n");
    check(got == "428 frames\n300 step\n" && vasked == 1 && asked == 4, "vtable slots resolved, no states asked: " + got);
    std::vector<std::pair<std::string, uint64_t>> named;
    rc::resolve_names("%InsectBee.2+8\n1000\n", nullptr, nullptr, [&] { return vtables; }, &named);
    check(named == std::vector<std::pair<std::string, uint64_t>>{{"%InsectBee.2+8", 0x428}}, "each name and its offset for the runtime");
    got = resolve("%InsectBase.1 frames\n");
    check(rc::contains(got, "2 functions (410, 510) in slot 1 of the vtables named InsectBase"), "an ambiguous slot: " + got);
    got = resolve("%InsectFly.3 frames\n");
    check(rc::contains(got, "no vtable named InsectFly has a slot 3"), "a slot past the end: " + got);
    got = resolve("%InsectFly frames\n");
    check(rc::contains(got, "not `%class.slot[+offset]`"), "no slot: " + got);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: recomp_test <jump_tables.txt> <fps_rules.txt>\n");
        return 2;
    }
    jump_tables(argv[1]);
    fps_rules(argv[2]);
    state_anchors();
    clobbers();
    register_cache();
    liveness();
    own_registers();
    mod_hooks();
    stubs();
    loops();
    vectors();
    rc::Module m = overlapping_jump_table();
    rc::Analysis an;
    rc::analyze(m, an, [](const std::string&) {});
    auto jt = an.jump_tables.find(0x28);
    check(jt != an.jump_tables.end(), "the br's jump table is found");
    if (jt != an.jump_tables.end())
        check(jt->second == std::vector<uint64_t>{0x04, 0x2c, 0x34},
              "a function overlapping the br keeps every target: " + list(jt->second));
    bool case0_entry = false;
    for (const rc::Function& f : an.functions) case0_entry |= f.start == 0x04;
    check(case0_entry, "the target before mid is an entry (tail-called from mid's copy of the switch)");
    check(an.unresolved_br.empty(), "no unresolved br");
    unknown_goto();
    files();
    if (failures) {
        std::printf("%d failed\n", failures);
        return 1;
    }
    std::printf("all passed\n");
    return 0;
}
