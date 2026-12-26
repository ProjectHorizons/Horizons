#include "liveness.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <vector>

#include "parallel.h"

namespace rc {

namespace {

constexpr uint64_t X8 = 1ull << 8;  // an indirect call's scratch argument: where the result goes

int64_t sx(uint32_t v, int bits) { return v >> (bits - 1) & 1 ? int64_t(v) - (int64_t(1) << bits) : int64_t(v); }

struct Effect {
    uint64_t reads = TRACKED;  // may read
    uint64_t kills = 0;        // surely overwrites whole
};

uint64_t gpr(uint32_t n) { return 1ull << (n & 31) & TRACKED & ~NZCV; }
uint64_t vec(uint32_t n) { return 1ull << (32 + (n & 31)) & OWN; }

// What an instruction that is no branch does. Unsure: it reads what its fields name and overwrites nothing.
Effect effect(uint32_t w) {
    const uint32_t op = w >> 25 & 0xF, d = w, n = w >> 5, a = w >> 10, m = w >> 16;
    const uint64_t rd = gpr(d), rn = gpr(n), rm = gpr(m);
    const bool s = w >> 29 & 1;
    if ((op & 0b1110) == 0b1000) {  // data processing, immediate
        switch (w >> 23 & 7) {
        case 0: case 1: return {0, rd};                                     // adr, adrp
        case 2: return {rn, rd | (s ? NZCV : 0)};                           // add, sub
        case 4: return {rn, rd | ((w >> 29 & 3) == 3 ? NZCV : 0)};          // and, orr, eor, ands
        case 5: return (w >> 29 & 3) == 3 ? Effect{rd, 0} : Effect{0, rd};  // movk: keeps the rest
        case 6: return (w >> 29 & 3) == 1 ? Effect{rn | rd, 0} : Effect{rn, rd};  // bfm: keeps the rest
        case 7: return {rn | rm, rd};                                       // extr
        default: return {rn | rd, 0};
        }
    }
    if ((op & 0b0101) == 0b0100) {  // loads and stores
        const uint32_t k = w >> 27 & 7, opc = w >> 22 & 3;
        const bool v = w >> 26 & 1, load = w >> 22 & 1;
        const auto reg = [&](uint32_t r) { return v ? vec(r) : gpr(r); };
        if (k == 5) {  // pairs
            const uint64_t both = reg(d) | reg(a);
            return load ? Effect{rn, both & ~rn} : Effect{rn | both, 0};
        }
        if (k == 7) {
            const bool atomic = !(w >> 24 & 1) && (w >> 21 & 1) && (a & 3) != 2;
            if (atomic) return {rn | rm | rd, 0};
            const uint64_t from = rn | (!(w >> 24 & 1) && (w >> 21 & 1) ? rm : 0);
            if (v ? !load : opc == 0) return {from | reg(d), 0};
            if (!v && w >> 30 == 3 && opc == 2) return {from, 0};  // prfm
            return {from, reg(d) & ~from};
        }
        if (k == 3) return !v && w >> 30 == 3 ? Effect{0, 0} : Effect{0, reg(d)};  // literal
        if (v) return {rn | rm | vec(d) | vec(d + 1) | vec(d + 2) | vec(d + 3), 0};  // structures
        return {rn | rm | rd | gpr(a), 0};                                         // exclusives
    }
    if ((op & 0b0111) == 0b0101) {  // data processing, register
        const uint32_t kind = w >> 24 & 0x1F, two = w >> 21 & 0xFF;
        uint64_t reads = rn | rm | (kind == 0x1B ? gpr(a) : 0);
        if (two == 0xD2) return {reads | NZCV, 0};  // ccmp, ccmn: the condition decides where the flags come from
        if (two == 0xD4 || two == 0xD0) reads |= NZCV;  // csel family, adc, sbc
        const bool flags = (kind == 0x0B && s) || (kind == 0x0A && (w >> 29 & 3) == 3) || (two == 0xD0 && s);
        return {reads, rd | (flags ? NZCV : 0)};
    }
    if ((op & 0b0111) == 0b0111) {  // SIMD and floating point: the only general register they read is Rn's
        const uint64_t vs = vec(n) | vec(m);
        if ((w & 0xFF000000) == 0x1F000000) return {vs | vec(a), vec(d) & ~(vs | vec(a))};  // fmadd and its kind
        if ((w & 0xFF000000) == 0x1E000000 && (w >> 21 & 1)) {  // scalar floating point
            if ((w & 0xFF200C00) == 0x1E200400) return {vs | NZCV, 0};  // fccmp
            if ((w & 0xFF203C00) == 0x1E202000) return {vs, NZCV};      // fcmp
            const uint64_t reads = vs | rn | ((w & 0xFF200C00) == 0x1E200C00 ? NZCV : 0);  // fcsel
            if ((w & 0xFC00) != 0) return {reads, vec(d) & ~reads};
        }
        // the rest, vectors and moves to and from general registers; an element's register has four bits, a table four
        return {rn | vs | vec(d) | vec(m & 15) | vec(n + 1) | vec(n + 2) | vec(n + 3), 0};
    }
    return {};
}

// The state of a function while analyze_liveness runs: any thread may add to it
struct Shared {
    std::atomic<uint64_t> in{0}, out{0}, call{0}, private_{0};
    uint64_t changed = 0;
    std::atomic<bool> queued{true};
};

}  // namespace

Liveness analyze_liveness(const Analysis& an, const Clobbers& clobbers, const Saves& saves, unsigned jobs) {
    jobs = threads_of(jobs);
    const uint64_t t0 = an.module->text[0];
    std::vector<uint32_t> words(an.module->text[1] / 4);
    std::memcpy(words.data(), an.module->image.data() + t0, words.size() * 4);

    // An indirect call or an import keeps no scratch register, except a thread-local's resolver (TLSDESC).
    const bool resolvers = std::any_of(an.module->relocs.begin(), an.module->relocs.end(),
                                       [](const Reloc& r) { return r.type == R_AARCH64_TLSDESC; });
    const uint64_t kept = resolvers ? TRACKED : OWN;

    // Functions by their place in an.functions; starting[w]: the one that starts at word w, plus one
    const std::vector<Function>& functions = an.functions;
    std::vector<Shared> live(functions.size());
    std::vector<uint32_t> starting(words.size() + 1), todo(functions.size());
    for (uint32_t k = 0; k < functions.size(); k++) {
        const auto it = clobbers.find(functions[k].start);
        live[k].changed = it == clobbers.end() ? 0 : it->second & OWN;
        live[k].private_ = OWN & ~live[k].changed;
        starting[(functions[k].start - t0) / 4] = k + 1;
        todo[k] = uint32_t(functions.size()) - 1 - k;  // backwards: callees tend to come first
    }
    // What each thread leaves to do, and the calls it saw the first time: callee, caller and the callee's `in` then
    struct Call {
        uint32_t callee, caller;
        uint64_t in;
    };
    struct Thread {
        std::vector<uint32_t> todo;
        std::vector<Call> calls;
        std::vector<uint64_t> at;  // what is live before each instruction of the function
    };
    std::vector<Thread> threads(jobs);
    std::vector<uint32_t> callers, first_caller(functions.size() + 1);  // of k: callers[first_caller[k]...[k + 1])
    bool first = true;

    auto visit = [&](uint32_t self, Thread& th) {
        auto enqueue = [&](uint32_t k) {
            if (!live[k].queued.exchange(true)) th.todo.push_back(k);
        };
        live[self].queued = false;  // before anything is read: a change from here on queues it again
        const Function& f = functions[self];
        const size_t n = (f.end - f.start) / 4;
        // Returning: what direct callers read, and the callee-saved registers they find changed
        const uint64_t out = live[self].out | live[self].changed;
        uint64_t call = 0, private_ = live[self].private_;
        auto demand = [&](uint32_t callee, uint64_t mask) {
            mask &= SCRATCH;
            if (mask & ~live[callee].out.fetch_or(mask)) enqueue(callee);
        };
        // Control goes to t, outside the function, and `after` is live once that returns.
        auto enter = [&](uint64_t t, uint64_t after) -> uint64_t {
            if (an.plt.count(t)) return X8 | (after & OWN);
            const uint32_t to = t >= t0 && (t - t0) / 4 < starting.size() && !(t & 3) ? starting[(t - t0) / 4] : 0;
            if (to) {
                demand(to - 1, after);
                const uint64_t in = live[to - 1].in;
                if (first) th.calls.push_back({to - 1, self, in});
                return in | (after & OWN & ~live[to - 1].changed);
            }
            const auto it = std::upper_bound(functions.begin(), functions.end(), t,
                                             [](uint64_t x, const Function& g) { return x < g.start; });
            // into the middle of a function, or nowhere known
            if (it != functions.begin()) demand(uint32_t(it - functions.begin()) - 1, after);
            call = TRACKED;
            return TRACKED;
        };
        // Does it run on into what follows? A call at the end of an FDE does not return (clobbers.cpp).
        const uint32_t last = n ? words[(f.end - 4 - t0) >> 2] : 0;
        const bool jumps = last >> 26 == 0x05 || (last & 0xFF9FFC1F) == 0xD61F0000 || last >> 16 == 0 || last >> 21 == 0x6A1;
        const bool called = last >> 26 == 0x25 || (last & 0xFFFFFC1F) == 0xD63F0000;
        const bool runs_on = !jumps && !(f.fde && called);
        std::vector<uint64_t>& at = th.at;
        at.assign(n + 1, 0);
        const size_t seen = th.calls.size();
        for (bool again = true; again;) {
            again = false;
            th.calls.resize(seen);  // the last round's stay
            if (runs_on) at[n] = enter(f.end, out);
            for (size_t k = n; k-- > 0;) {
                const uint64_t a = f.start + k * 4, after = at[k + 1];
                const uint32_t w = words[(a - t0) >> 2];
                auto jump = [&](uint64_t t) { return f.start <= t && t < f.end ? at[(t - f.start) / 4] : enter(t, out); };
                uint64_t now;
                if (w >> 26 == 0x25) {  // bl
                    now = enter(a + uint64_t(sx(w & 0x3FFFFFF, 26) * 4), after);
                } else if (w >> 26 == 0x05) {  // b
                    now = jump(a + uint64_t(sx(w & 0x3FFFFFF, 26) * 4));
                } else if ((w & 0xFF000010) == 0x54000000) {  // b.cond
                    now = NZCV | after | jump(a + uint64_t(sx(w >> 5 & 0x7FFFF, 19) * 4));
                } else if ((w >> 25 & 0x3F) == 0x1A) {  // cbz, cbnz
                    now = gpr(w) | after | jump(a + uint64_t(sx(w >> 5 & 0x7FFFF, 19) * 4));
                } else if ((w >> 25 & 0x3F) == 0x1B) {  // tbz, tbnz
                    now = gpr(w) | after | jump(a + uint64_t(sx(w >> 5 & 0x3FFF, 14) * 4));
                } else if ((w & 0xFFFFFC1F) == 0xD63F0000) {  // blr
                    now = gpr(w >> 5) | X8 | (after & kept);
                    call |= after & kept & SCRATCH;
                } else if ((w & 0xFFFFFC1F) == 0xD65F0000) {  // ret
                    now = gpr(w >> 5) | out;
                    if (w != 0xD65F03C0) call |= out & SCRATCH;  // emitted as an indirect call
                } else if ((w & 0xFFFFFC1F) == 0xD61F0000) {  // br
                    now = gpr(w >> 5) | X8 | out;
                    call |= out & SCRATCH;
                    for (uint64_t t : an.br_targets(f, a)) now |= jump(t);
                } else if (w >> 12 == 0xD5033 || w >> 12 == 0xD5032) {  // barriers and hints
                    now = after;
                } else if (w >> 20 == 0xD53) {  // mrs
                    now = (w >> 5 & 0xFFFF) == 0xDA10 ? NZCV | after : after & ~gpr(w);
                } else if (w >> 20 == 0xD51) {  // msr
                    now = gpr(w) | after;
                } else if (w >> 16 == 0 || (w >> 26 & 7) == 5) {  // udf, exceptions, other system instructions
                    now = TRACKED;
                } else {
                    const Effect e = effect(w);
                    now = e.reads | (after & ~e.kills);
                    if (auto it = saves.find(a); it != saves.end()) {
                        const uint64_t restored = it->second & e.kills & after & private_;
                        if (restored) private_ &= ~restored, again = true;  // read after all: its save is a read
                        now &= ~(it->second & private_ & ~after);
                    }
                }
                now &= TRACKED;
                if (now & ~at[k]) at[k] |= now, again = true;
            }
        }
        live[self].call |= call;
        live[self].private_ &= private_;
        if (at[0] & ~live[self].in.fetch_or(at[0]) && !first)
            for (uint32_t c = first_caller[self]; c < first_caller[self + 1]; c++) enqueue(callers[c]);
    };
    // Every value only grows (private_ only shrinks), so neither the order nor the number of threads changes the result.
    while (!todo.empty()) {
        parallel(todo.size(), jobs, [&](size_t k, unsigned t) { visit(todo[k], threads[t]); });
        todo.clear();
        if (first) {
            for (const Thread& t : threads)
                for (const Call& c : t.calls) first_caller[c.callee + 1]++;
            for (size_t k = 0; k < functions.size(); k++) first_caller[k + 1] += first_caller[k];
            callers.resize(first_caller.back());
            std::vector<uint32_t> at(first_caller.begin(), first_caller.end() - 1);
            for (Thread& t : threads) {
                for (const Call& c : t.calls) {
                    callers[at[c.callee]++] = c.caller;
                    if (live[c.callee].in & ~c.in && !live[c.caller].queued.exchange(true)) t.todo.push_back(c.caller);
                }
                t.calls = {};
            }
            first = false;
        }
        for (Thread& t : threads) {
            todo.insert(todo.end(), t.todo.begin(), t.todo.end());
            t.todo.clear();
        }
    }
    Liveness r;
    r.reserve(functions.size());
    for (size_t k = 0; k < functions.size(); k++)
        r[functions[k].start] = {live[k].in, live[k].out, live[k].call, live[k].changed, live[k].private_};
    return r;
}

}  // namespace rc
