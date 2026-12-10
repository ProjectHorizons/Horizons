// modkit/tools/harvest_states.py in C++, the same walk instruction for instruction (its quirks too: a write to an s
// register lands in the x register of that number, ASR shifts as LSR), so both list the same machines.
#include "states.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

#include "insn.h"
#include "pyfmt.h"

namespace rc {
namespace {

constexpr uint64_t THIS = 1ull << 40, STACK = 3ull << 40, STATES = 4ull << 40, HEAP = 5ull << 40, ARGUMENT = 2ull << 40;
constexpr uint64_t STATE_SIZE = 0x40;  // { delegate's vtable, object, then a member function each: enter, update, exit }
constexpr int LIMIT = 20000;

struct Stop {};

struct Main {
    const Module& m;
    uint64_t initialize, set_name;
    Disasm cs{true};
    std::unordered_map<uint64_t, std::optional<Insn>> code;
    std::unordered_map<uint64_t, uint64_t> slots;  // R_AARCH64_RELATIVE: offset -> addend
    std::set<uint64_t> makers;                     // the functions (FDE starts) that call initialize or setName

    Main(const Module& mod, uint64_t init, uint64_t name) : m(mod), initialize(init), set_name(name) {
        for (const Reloc& r : m.relocs)
            if (r.type == R_AARCH64_RELATIVE) slots[r.offset] = uint64_t(r.addend);
        std::vector<uint64_t> starts;
        for (const Fde& f : parse_ehframe(m)) starts.push_back(f.start);
        std::sort(starts.begin(), starts.end());
        for (uint64_t k = 0; k < m.ro[0] / 4; k++) {
            const uint32_t w = m.u32(4 * k);
            if (w >> 26 != 0x25) continue;  // bl
            const uint64_t t = 4 * (k + (w & 0x3ffffff) - (w >> 25 & 1) * 0x4000000);
            if ((t != initialize && t != set_name) || starts.empty()) continue;
            auto it = std::upper_bound(starts.begin(), starts.end(), 4 * k);
            makers.insert(it == starts.begin() ? starts.back() : *std::prev(it));
        }
    }
    const Insn* decode(uint64_t a) {
        auto it = code.find(a);
        if (it == code.end()) {
            Insn i;
            const bool ok = a + 4 <= m.image.size() && cs.one(&m.image[a], a, i);
            it = code.emplace(a, ok ? std::optional<Insn>(std::move(i)) : std::nullopt).first;
        }
        return it->second ? &*it->second : nullptr;
    }
};

int regno(const char* n) {  // harvest_states' reg(): -1 for none
    if (!n || !std::strcmp(n, "xzr") || !std::strcmp(n, "wzr")) return -1;
    if (!std::strcmp(n, "sp") || !std::strcmp(n, "wsp")) return 31;
    if (!std::strcmp(n, "fp")) return 29;
    if (!std::strcmp(n, "lr")) return 30;
    return std::atoi(n + 1);
}
bool gp_like(const char* n) { return n && n[0] && std::strchr("xwfls", n[0]); }

struct Run {
    Main& h;
    uint64_t start, end;
    uint64_t regs[32] = {};
    std::unordered_map<uint64_t, uint8_t> memory;
    uint64_t fa = 0, fb = 0;
    int bits = 64;
    struct Made {
        uint64_t machine;
        std::map<uint32_t, std::string> names;
    };
    std::vector<std::pair<uint64_t, Made>> machines;  // states' address -> machine, in the order made
    uint64_t heap = HEAP;

    Run(Main& main, uint64_t s) : h(main), start(s), end(s + 0x20000) {
        regs[0] = THIS, regs[1] = ARGUMENT, regs[31] = STACK + 0x100000;
    }

    uint64_t get(const Insn& i, const Op& o) {
        uint64_t v;
        if (o.type == ARM64_OP_IMM) {
            v = uint64_t(o.imm);
        } else {
            const char* n = i.reg_name(o.reg);
            if (!gp_like(n)) return 0;
            const int r = regno(n);
            v = r < 0 ? 0 : regs[r];
            if (n[0] == 'w') v &= 0xffffffff;
        }
        if (o.shift.type == ARM64_SFT_LSL) v = shl64(v, o.shift.value);
        else if (o.shift.type == ARM64_SFT_LSR || o.shift.type == ARM64_SFT_ASR) v = o.shift.value >= 64 ? 0 : v >> o.shift.value;
        if (o.ext == ARM64_EXT_SXTW && (v >> 31 & 1)) v |= ~0xffffffffull;
        return v;
    }
    void set(const Insn& i, const Op& o, uint64_t v) {
        const char* n = i.reg_name(o.reg);
        if (!gp_like(n)) return;
        if (const int r = regno(n); r >= 0) regs[r] = n[0] == 'w' ? v & 0xffffffff : v;
    }
    uint64_t load(uint64_t at, int size) {
        uint64_t v = 0;
        if (at < THIS && !memory.count(at)) {
            if (auto s = h.slots.find(at); s != h.slots.end()) return s->second;
            for (int k = 0; k < size && k < 8 && at + k < h.m.image.size(); k++) v |= uint64_t(h.m.image[at + k]) << 8 * k;
            return v;
        }
        for (int k = 0; k < size && k < 8; k++)
            if (auto b = memory.find(at + k); b != memory.end()) v |= uint64_t(b->second) << 8 * k;
        return v;
    }
    void store(uint64_t at, uint64_t v, int size) {
        for (int k = 0; k < size; k++) memory[at + k] = k < 8 ? uint8_t(v >> 8 * k) : 0;
    }
    bool condition(int cc) const {
        const uint64_t half = 1ull << (bits - 1);
        const auto sgn = [&](uint64_t x) { return bits == 64 ? int64_t(x) : int64_t(int32_t(uint32_t(x))); };
        const int64_t sa = sgn(fa), sb = sgn(fb);
        switch (cc) {
        case ARM64_CC_EQ: return fa == fb;
        case ARM64_CC_NE: return fa != fb;
        case ARM64_CC_HS: return fa >= fb;
        case ARM64_CC_LO: return fa < fb;
        case ARM64_CC_HI: return fa > fb;
        case ARM64_CC_LS: return fa <= fb;
        case ARM64_CC_GE: return sa >= sb;
        case ARM64_CC_LT: return sa < sb;
        case ARM64_CC_GT: return sa > sb;
        case ARM64_CC_LE: return sa <= sb;
        case ARM64_CC_MI: return ((fa - fb) & half) != 0;
        case ARM64_CC_PL: return ((fa - fb) & half) == 0;
        default: return false;
        }
    }
    Made* made(uint64_t states) {
        for (auto& [s, m] : machines)
            if (s == states) return &m;
        return nullptr;
    }

    void call(uint64_t target) {
        const uint64_t machine = regs[0];
        if (target == h.initialize || target == h.set_name) {
            uint64_t states = load(machine + 0x30, 8);
            if (target == h.initialize || !made(states)) {  // else it was initialized elsewhere
                states = STATES + machines.size() * 0x100000;
                const uint32_t count = target == h.initialize ? uint32_t(regs[1]) : 0;
                machines.push_back({states, {machine, {}}});
                store(machine + 0x28, count ? count : 0xffff, 4);
                store(machine + 0x30, states, 8);
            }
            if (target == h.set_name) {
                const uint64_t text = load(regs[2] + 8, 8);
                const std::vector<uint8_t>& im = h.m.image;
                std::string name;
                if (text < im.size()) {
                    const auto nul = std::find(im.begin() + text, im.end(), 0);
                    for (auto c = im.begin() + text; c != (nul == im.end() ? im.end() - 1 : nul); ++c)
                        name += *c < 0x80 ? std::string(1, char(*c)) : std::string("\xEF\xBF\xBD");
                }
                made(states)->names[uint32_t(regs[1])] = name;
            }
            return;
        }
        if (h.makers.count(target) && machine == THIS) {  // a base's states come first
            const uint64_t s = start, e = end;
            start = target, end = target + 0x20000;
            execute();
            start = s, end = e;
            return;
        }
        for (int r = 1; r < 18; r++) regs[r] = 0;  // what a call leaves
        heap += 0x10000;
        regs[0] = heap;
    }

    // The next instruction's address
    uint64_t step(const Insn& i) {
        const std::vector<Op>& op = i.operands;
        const std::string& name = i.mnemonic;
        const uint64_t following = i.address + 4;
        const auto is = [&](std::initializer_list<const char*> l) {
            return std::any_of(l.begin(), l.end(), [&](const char* s) { return name == s; });
        };
        if (is({"adrp", "adr"})) {
            set(i, op[0], uint64_t(op[1].imm));
        } else if (is({"mov", "movz", "orr"}) && op.size() == 2) {
            set(i, op[0], get(i, op[1]));
        } else if (name == "movk") {
            const unsigned sh = op[1].shift.value;
            set(i, op[0], (get(i, op[0]) & ~shl64(0xffff, sh)) | shl64(uint64_t(op[1].imm), sh));
        } else if (name == "movn") {
            set(i, op[0], ~get(i, op[1]));
        } else if (is({"add", "sub", "orr", "and", "eor", "lsl", "mul"}) && op.size() == 3 && op[0].type == ARM64_OP_REG) {
            const uint64_t a = get(i, op[1]), b = get(i, op[2]);
            set(i, op[0], name == "add" ? a + b : name == "sub" ? a - b : name == "orr" ? a | b : name == "and" ? a & b
                         : name == "eor" ? a ^ b : name == "mul" ? a * b : shl64(a, int64_t(std::min<uint64_t>(b, 64))));
        } else if (is({"cmp", "subs", "adds", "ands", "tst"})) {
            const char* n0 = i.reg_name(op[0].reg);
            const int wide = n0 && n0[0] == 'w' ? 32 : 64;
            uint64_t a = get(i, op[op.size() - 2]), b = get(i, op.back());
            if (is({"ands", "tst"})) a &= b, b = 0;
            else if (name == "adds") b = 0 - b;
            const uint64_t m = mask_bits(wide);
            fa = a & m, fb = b & m, bits = wide;
            if (is({"subs", "adds"})) set(i, op[0], a - b);
        } else if (is({"cset", "csetm"})) {
            set(i, op[0], condition(i.cc) ? (name == "csetm" ? ~0ull : 1) : 0);
        } else if (is({"csel", "csinc"})) {
            set(i, op[0], condition(i.cc) ? get(i, op[1]) : get(i, op[2]) + (name == "csinc"));
        } else if (name == "cinc") {
            set(i, op[0], get(i, op[1]) + condition(i.cc));
        } else if (is({"ldr", "ldur", "ldrb", "ldrh", "ldrsw", "ldp", "ldpsw", "ldarb", "ldar", "ldurb", "str", "stur", "strb",
                       "strh", "stp", "sturb", "stlr"}) &&
                   std::any_of(op.begin(), op.end(), [](const Op& o) { return o.type == ARM64_OP_MEM; })) {
            const size_t mi = size_t(std::find_if(op.begin(), op.end(), [](const Op& o) { return o.type == ARM64_OP_MEM; }) - op.begin());
            const Op& mem = op[mi];
            const uint64_t after = op.back().type == ARM64_OP_IMM ? uint64_t(op.back().imm) : 0;
            const int base = regno(i.reg_name(mem.mem.base));
            uint64_t at = (base < 0 ? 0 : regs[base]) + uint64_t(int64_t(mem.mem.disp));
            if (mem.mem.index) {
                const int x = regno(i.reg_name(mem.mem.index));
                const uint64_t index = x < 0 ? 0 : regs[x];
                at += shl64(mem.ext == ARM64_EXT_UXTW ? index & 0xffffffff : index, mem.shift.value);
            }
            const bool st = name[0] == 's' && name[1] == 't';
            int k = 0;
            for (size_t j = 0; j < mi; j++) {
                if (op[j].type != ARM64_OP_REG) continue;
                const char* rn = i.reg_name(op[j].reg);
                const char first = rn ? rn[0] : 0;
                const int size = ends_with(name, "b") ? 1 : ends_with(name, "h") ? 2 : ends_with(name, "sw") ? 4
                                 : first == 'w' || first == 's' ? 4 : first == 'q' ? 16 : 8;
                const bool special = rn && (!std::strcmp(rn, "fp") || !std::strcmp(rn, "lr") || !std::strcmp(rn, "xzr") ||
                                            !std::strcmp(rn, "wzr"));
                if (st && ((first == 'w' || first == 'x') || special)) store(at + k * size, get(i, op[j]), size);
                else if (st) store(at + k * size, 0, size);
                else set(i, op[j], load(at + k * size, size));
                k++;
            }
            if (i.writeback && base >= 0) regs[base] = after ? at + after : at;
        } else if (name == "bl") {
            call(uint64_t(op[0].imm));
        } else if (name == "blr") {
            call(0);
        } else if (name == "b" && (i.cc == ARM64_CC_INVALID || i.cc == ARM64_CC_AL)) {
            const uint64_t t = uint64_t(op[0].imm);
            if (t < start || t >= end) {
                call(t);
                throw Stop{};
            }
            return t;
        } else if (starts_with(name, "b.")) {
            return condition(i.cc) ? uint64_t(op[0].imm) : following;
        } else if (is({"cbz", "cbnz"})) {
            return (get(i, op[0]) == 0) == (name == "cbz") ? uint64_t(op[1].imm) : following;
        } else if (is({"tbz", "tbnz"})) {
            const uint64_t bit = op[1].imm >= 64 ? 0 : get(i, op[0]) >> op[1].imm & 1;
            return (bit == 0) == (name == "tbz") ? uint64_t(op[2].imm) : following;
        } else if (is({"ret", "br", "brk", "udf"})) {
            throw Stop{};
        } else if (!op.empty() && op[0].type == ARM64_OP_REG) {
            set(i, op[0], 0);
        }
        return following;
    }

    void execute() {
        uint64_t at = start;
        try {
            for (int n = 0; n < LIMIT; n++) {
                const Insn* i = h.decode(at);
                if (!i) break;
                at = step(*i);
            }
        } catch (const Stop&) {
        }
    }
};

}  // namespace

std::vector<StateMachine> harvest_states(const Module& m, uint64_t initialize, uint64_t set_name) {
    Main h(m, initialize, set_name);
    std::vector<StateMachine> out;
    for (uint64_t start : h.makers) {
        Run run(h, start);
        run.execute();
        for (auto& [states, made] : run.machines) {
            StateMachine sm;
            sm.maker = start, sm.at = made.machine;
            for (auto& [k, name] : made.names) {
                const uint64_t at = states + k * STATE_SIZE;
                StateMachine::State& s = sm.states[k];
                s.name = name, s.object = run.load(at + 8, 8);
                for (int f = 0; f < 3; f++) s.functions[f] = {run.load(at + 0x10 * (f + 1), 8), run.load(at + 0x10 * (f + 1) + 8, 8)};
            }
            out.push_back(std::move(sm));
        }
    }
    return out;
}

std::string states_text(const std::vector<StateMachine>& machines) {
    const auto x = [](uint64_t v) { return hxu(v).substr(2); };
    std::string o;
    for (const StateMachine& sm : machines) {
        std::vector<std::string> rows;
        for (auto& [k, s] : sm.states) {
            std::vector<std::string> fs;
            for (auto& [p, a] : s.functions) fs.push_back(cat(x(p), "+", x(a)));
            rows.push_back(cat(dec(k), ":", s.name, ":", x(s.object), ":", join(fs, ",")));
        }
        o += cat(x(sm.maker), "\t", x(sm.at), "\t", join(rows, " "), "\n");
    }
    return o;
}

std::vector<Vtable> harvest_vtables(const Module& m) {
    std::map<uint64_t, uint64_t> code;  // a slot holding a pointer into the text -> it
    for (const Reloc& r : m.relocs)
        if (r.type == R_AARCH64_RELATIVE && r.addend > 0 && uint64_t(r.addend) < m.ro[0]) code[r.offset] = uint64_t(r.addend);
    const auto identifier = [&](uint64_t a) -> std::string {  // a class's name: 3 to 80 letters, digits, _ and :
        if (a < m.ro[0] || a >= m.image.size()) return "";
        std::string t;
        for (uint64_t c = a; c < m.image.size() && m.image[c] && t.size() <= 80; c++) t += char(m.image[c]);
        const bool ok = t.size() >= 3 && t.size() <= 80 && !std::isdigit(uint8_t(t[0])) && t[0] != ':' &&
                        std::all_of(t.begin(), t.end(), [](char c) { return std::isalnum(uint8_t(c)) || c == '_' || c == ':'; });
        return ok ? t : "";
    };
    Disasm cs(true);
    const auto getter = [&](uint64_t f, std::set<std::string>& names) {  // a function of up to 6 that returns a name
        std::map<unsigned, uint64_t> page;
        std::vector<std::string> found;
        for (int k = 0; k < 6; k++) {
            Insn i;
            if (f + 4 * k + 4 > m.image.size() || !cs.one(&m.image[f + 4 * k], f + 4 * k, i)) return;
            const auto& op = i.operands;
            if (i.mnemonic == "adrp") page[op[0].reg] = uint64_t(op[1].imm);
            else if (i.mnemonic == "add" && op.size() == 3 && page.count(op[1].reg) && op[2].type == ARM64_OP_IMM) {
                if (std::string t = identifier(page[op[1].reg] + uint64_t(op[2].imm)); !t.empty()) found.push_back(t);
            } else if (i.mnemonic == "ret") {
                names.insert(found.begin(), found.end());
                return;
            }
        }
    };
    std::vector<Vtable> out;
    for (auto it = code.begin(); it != code.end();) {
        Vtable v;
        v.at = it->first;
        for (uint64_t at = it->first; it != code.end() && it->first == at; ++it, at += 8) v.slots.push_back(it->second);
        if (v.slots.size() < 2) continue;
        for (size_t k = 0; k < v.slots.size() && k < 24; k++) getter(v.slots[k], v.names);
        out.push_back(std::move(v));
    }
    return out;
}

std::string vtables_text(const std::vector<Vtable>& vtables) {
    std::string o;
    for (const Vtable& v : vtables) {
        if (v.names.empty()) continue;
        std::vector<std::string> fs;
        for (uint64_t f : v.slots) fs.push_back(hxu(f).substr(2));
        o += cat(hxu(v.at).substr(2), "\t", join(v.names, " "), "\t", join(fs, " "), "\n");
    }
    return o;
}

std::string resolve_names(const std::string& hooks, const Analysis* an,
                          const std::function<std::vector<StateMachine>(uint64_t, uint64_t)>& harvest,
                          const std::function<std::vector<Vtable>()>& vtables,
                          std::vector<std::pair<std::string, uint64_t>>* named) {
    static const char* roles[3] = {"enter", "update", "exit"};
    std::istringstream in(hooks);
    std::vector<std::string> lines;
    std::optional<std::pair<uint64_t, uint64_t>> where;
    bool states_named = false, vtables_named = false;
    for (std::string ln; std::getline(in, ln);) {
        lines.push_back(ln);
        std::istringstream ws(ln.substr(0, ln.find('#')));
        std::string w0, w1, w2, w3;
        ws >> w0 >> w1 >> w2 >> w3;
        if (w0 == "states") {
            if (where || w1.empty() || w2.empty() || !w3.empty())
                throw std::runtime_error(cat("line ", dec(int64_t(lines.size())), ": '", std::string(strip(ln)),
                                             "': not `states <initialize> <setName>` once"));
            where = {std::stoull(w1, nullptr, 16), std::stoull(w2, nullptr, 16)};
            lines.back() = "# " + ln;
        }
        states_named |= starts_with(w0, "@");
        vtables_named |= starts_with(w0, "%");
    }
    if (!states_named && !vtables_named) return where ? join(lines, "\n") + "\n" : hooks;
    if (states_named && !where)
        throw std::runtime_error("a line names a state, and no `states <initialize> <setName>` line says where they are");
    const std::vector<StateMachine> machines = states_named ? harvest(where->first, where->second) : std::vector<StateMachine>{};
    const std::vector<Vtable> tables = vtables_named ? vtables() : std::vector<Vtable>{};
    for (size_t n = 0; n < lines.size(); n++) {
        std::string& ln = lines[n];
        const size_t b = ln.find_first_not_of(" \t");
        if (b == std::string::npos || (ln[b] != '@' && ln[b] != '%')) continue;
        const size_t e = ln.find_first_of(" \t#", b);
        const std::string word = ln.substr(b, e == std::string::npos ? std::string::npos : e - b);
        const auto bad = [&](const std::string& why) {
            return std::runtime_error(cat("line ", dec(int64_t(n + 1)), ": '", std::string(strip(ln)), "': ", why));
        };
        std::string body = word.substr(1);
        uint64_t off = 0;
        if (const size_t plus = body.find('+'); plus != std::string::npos) {
            off = std::stoull(body.substr(plus + 1), nullptr, 16);
            body.resize(plus);
        }
        const size_t dot = body.rfind('.');
        const std::string head = body.substr(0, dot), tail = dot == std::string::npos ? "" : body.substr(dot + 1);
        std::set<uint64_t> found;
        std::string what;  // what no function, or more than one, answers
        if (word[0] == '%') {
            if (head.empty() || !isdigits(tail)) throw bad("not `%class.slot[+offset]`");
            const size_t slot = std::stoul(tail);
            for (const Vtable& v : tables)
                if (v.names.count(head) && slot < v.slots.size()) found.insert(v.slots[slot]);
            what = cat("vtable named ", head, " has a slot ", tail);
        } else {
            const int role = tail == "enter" ? 0 : tail == "update" ? 1 : tail == "exit" ? 2 : -1;
            if (role < 0 || dot == std::string::npos) throw bad("not `@[other/]state.enter|update|exit[+offset]`");
            std::string state = head, other;
            if (const size_t slash = state.find('/'); slash != std::string::npos) other = state.substr(0, slash), state = state.substr(slash + 1);
            for (const StateMachine& sm : machines) {
                const auto has = [&](const std::string& s) {
                    return std::any_of(sm.states.begin(), sm.states.end(), [&](auto& kv) { return kv.second.name == s; });
                };
                if (!other.empty() && !has(other)) continue;
                for (auto& [k, s] : sm.states)
                    if (auto [p, adj] = s.functions[role]; s.name == state && p && !(adj & 1)) found.insert(p);
            }
            what = cat("machine has a state ", state, other.empty() ? "" : " and a state " + other, " with a direct ",
                       roles[role], " function");
            if (found.size() > 1) what = cat("state of its machine, @other/", state, ".", roles[role]);
        }
        if (found.size() != 1) {
            std::vector<std::string> fs;
            for (uint64_t f : found) fs.push_back(hxu(f).substr(2));
            throw bad(found.empty() ? cat("no ", what)
                      : word[0] == '@' ? cat(dec(int64_t(found.size())), " functions (", join(fs, ", "), "): name another ", what)
                                       : cat(dec(int64_t(found.size())), " functions (", join(fs, ", "), ") in slot ", tail,
                                             " of the vtables named ", head));
        }
        const uint64_t f = *found.begin(), a = f + off;
        if (an) {
            const Function* fn = an->function_at(a);
            if (!fn || fn->start != f) throw bad(cat(hxu(a).substr(2), " is not in the function ", hxu(f).substr(2)));
        }
        ln.replace(b, word.size(), hxu(a).substr(2));
        if (named) named->push_back({word, a});
    }
    return join(lines, "\n") + "\n";
}

}  // namespace rc
