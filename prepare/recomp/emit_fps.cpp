// The frame-rate rules of the hooks files. An instruction with a rule takes a value through the
// runtime's nx/fps.h (k updates per 1/30 s; at k = 1, as on the Switch, every helper gives the value back):
//   offset rule [value]    the value the instruction writes or compares with: its constant, or else what it loads or
//                          converts; value, when given, is what the constant must be
//   offset rule register   how this instruction alone reads that source register (w<n> or s<n>)
// Rules: frames (n*k), step (v/k; a general register's, an angle, the signed v/k), seconds (1/30 s, step), chase
// (1-(1-r)^(1/k)), decay (r^(1/k)), divisor (frames(N), N*k for a float, an umull and lsr division x / frames(N)),
// frames2 (two counts packed in a 64-bit constant, each half frames()), tick (an add/sub immediate added on the first
// update of each 1/30 s only, where the count is stepped before it is read in the update), tick_last (on the last
// update, where the count is read before it is stepped).
// A general register's constant is an integer, or a float's bits for chase, decay, seconds or a value written as a
// float; step and divisor on one need the value, to say which.
// A rule its instruction cannot take is an error, never a guess.
//   offset angle_chase     a function's angle chases (angle_chase_rules): the rules of each copy the compiler inlined
//                          of the game's turn toward an angle, found in the function that starts at offset
#include <algorithm>
#include <cmath>
#include <cstring>
#include <istream>
#include <optional>
#include <regex>

#include "emitter.h"

namespace rc {

namespace {

const char* const KINDS[] = {"frames", "frames2", "step", "seconds", "chase", "decay", "divisor", "tick", "tick_last",
                             "angle_chase"};

// How a value is read through each rule: {general 32-bit register, float register}; "" where it does not apply
std::pair<std::string, std::string> wrap_of(const std::string& kind) {
    if (kind == "frames2" || kind == "tick" || kind == "tick_last") return {"", ""};
    if (kind == "frames" || kind == "divisor") return {"nx::fps::frames({})", "({} * float(nx::fps::k()))"};
    if (kind == "step") return {"uint32_t(int32_t({}) / nx::fps::k())", "nx::fps::step({})"};
    if (kind == "seconds") return {"", "nx::fps::step({})"};
    return {"", "nx::fps::" + kind + "({})"};  // chase, decay
}

std::string fill(const std::string& wrap, const std::string& v) { return replace_first(wrap, "{}", v); }

double f32(uint64_t bits) {
    uint32_t b = uint32_t(bits);
    float f;
    std::memcpy(&f, &b, 4);
    return f;
}

std::string ax(uint64_t a) { return hxu(a).substr(2); }  // f"{a:x}"

[[noreturn]] void fail(const std::string& what) { throw std::runtime_error(what); }

// Python's shortest digits of the float, which read back as the same float
std::string flit(double v) {
    if (!std::isfinite(v)) fail(pyfloat(v) + " is not a finite number");
    return pyfloat(v) + "f";
}

bool is_branch(const std::string& mn) {
    for (const char* b : {"b", "bl", "br", "blr", "ret", "cbz", "cbnz", "tbz", "tbnz"})
        if (mn == b) return true;
    return starts_with(mn, "b.");
}

// What a value may be written as, the same in both recompilers: a decimal or 0x hex integer, a decimal number
int64_t want_int(const std::string& want, const std::string& where) {
    static const std::regex text("-?(0x[0-9a-fA-F]+|[0-9]+)");
    if (!std::regex_match(want, text)) fail(cat(where, ": ", want, " is not a decimal or 0x hex integer"));
    const bool neg = want[0] == '-';
    const std::string body = want.substr(neg ? 1 : 0);
    const int64_t v = int64_t(starts_with(body, "0x") ? std::stoull(body.substr(2), nullptr, 16) : std::stoull(body, nullptr, 10));
    return neg ? -v : v;
}

double want_float(const std::string& want, const std::string& where) {
    static const std::regex text(R"(-?([0-9]+\.?[0-9]*|\.[0-9]+)([eE][-+]?[0-9]+)?)");
    if (!std::regex_match(want, text)) fail(cat(where, ": ", want, " is not a decimal number"));
    return double(float(std::stod(want)));
}

bool float_text(const std::string& want) {
    std::string l = want;
    for (char& ch : l) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return !want.empty() && !starts_with(l, "0x") && !starts_with(l, "-0x") &&
           want.find_first_of(".eE") != std::string::npos;
}

bool is_source(const std::string& w) {  // w<n> or s<n>
    return w.size() > 1 && (w[0] == 'w' || w[0] == 's') && isdigits(std::string_view(w).substr(1));
}

// An instruction as text: its mnemonic and its operands (op_str split at ", ", as Python's split gives them)
struct Text {
    std::string mn;
    std::vector<std::string> ops;
};
using Texts = std::map<uint64_t, Text>;  // absent: undecodable

std::vector<std::string> split_ops(const std::string& s) {
    std::vector<std::string> out;
    size_t k = 0;
    for (size_t e; (e = s.find(", ", k)) != std::string::npos; k = e + 2) out.push_back(s.substr(k, e - k));
    out.push_back(s.substr(k));
    return out;
}

int gp_no(const std::string& op) {  // a general register's number (w<n> or x<n>), else -1
    return op.size() > 1 && (op[0] == 'w' || op[0] == 'x') && isdigits(std::string_view(op).substr(1)) ? std::stoi(op.substr(1)) : -1;
}

bool no_write(const std::string& mn) {
    for (const char* k : {"cmp", "cmn", "tst", "ccmp", "ccmn", "fcmp", "fcmpe", "fccmp", "fccmpe", "b", "br", "ret", "cbz",
                          "cbnz", "tbz", "tbnz", "prfm"})
        if (mn == k) return true;
    return starts_with(mn, "b.") || starts_with(mn, "st");
}

// Whether the instruction may change general register n (a call: the registers it need not keep)
bool writes(const Text& i, int n) {
    if (i.mn == "bl" || i.mn == "blr") return n <= 18 || n == 30;
    if (no_write(i.mn)) return false;
    bool pair = false;
    for (const char* k : {"ldp", "ldnp", "ldxp", "ldaxp"}) pair |= starts_with(i.mn, k);
    for (size_t k = 0; k < (pair ? 2u : 1u) && k < i.ops.size(); k++)
        if (gp_no(i.ops[k]) == n) return true;
    return false;
}

// The instruction before a that last sets float register n, within 16 instructions, or null
const Text* fp_def(const Texts& t, uint64_t start, uint64_t a, int n) {
    const uint64_t lo = std::max<uint64_t>(start, a >= 64 ? a - 64 : 0);
    for (uint64_t b = a - 4; b >= lo && b < a; b -= 4) {
        auto it = t.find(b);
        if (it == t.end() || no_write(it->second.mn)) continue;
        const std::string& d = it->second.ops[0];
        const std::string num = d.size() > 1 ? d.substr(1, d.find('.') == std::string::npos ? std::string::npos : d.find('.') - 1) : "";
        if (d.size() > 1 && std::string_view("bhsdqv").find(d[0]) != std::string_view::npos && !num.empty() && isdigits(num) &&
            std::stoi(num) == n)
            return &it->second;
    }
    return nullptr;
}

bool is_sreg(const std::string& r) { return r.size() > 1 && r[0] == 's' && isdigits(std::string_view(r).substr(1)); }

// (where, value), the constant general register n holds at a, set by a mov (and a movk of its
// top half) before it in the function
std::optional<std::pair<uint64_t, uint32_t>> const_of(const Texts& t, uint64_t start, uint64_t a, int n) {
    std::optional<uint64_t> hi, at;
    for (uint64_t b = a - 4; b >= start && b < a; b -= 4) {
        auto it = t.find(b);
        if (it == t.end() || !writes(it->second, n)) continue;
        const Text& i = it->second;
        auto imm = [](const std::string& o) {  // #<int>, decimal or 0x hex, maybe negative: its low 32 bits
            const bool neg = o.size() > 1 && o[1] == '-';
            const uint64_t v = std::stoull(o.substr(neg ? 2 : 1), nullptr, 0);
            return uint32_t(neg ? 0 - v : v);
        };
        if (!hi && i.mn == "movk" && i.ops.size() == 3 && i.ops[2] == "lsl #16") {
            hi = imm(i.ops[1]), at = b;
            continue;
        }
        if (i.mn != "mov" || i.ops.size() < 2 || !starts_with(i.ops[1], "#")) return std::nullopt;
        const uint32_t v = imm(i.ops[1]);
        if (!hi) return std::pair<uint64_t, uint32_t>{b, v};
        return std::pair<uint64_t, uint32_t>{*at, uint32_t((v & 0xFFFF) | *hi << 16)};
    }
    return std::nullopt;
}

// The rules of the angle chases in a function, each a copy of one inlined
// template that turns an angle (a u32, 2^32 = 360 degrees) toward a target. In 30 Hz units:
//     diff = target - angle
//     if diff + bias < window: angle = target     window = twice the bias (+1): snap within the bias of the target
//     else: angle += clamp(int(rate * diff), min, max), a sign's bounds picked by two selects
// Per update at k updates per 1/30 s: the window, the bias and the bounds step by 1/k, the rate chases. A copy may have
// no snap (a target compared another way) or no bounds (the selects pick 0 and the most a step can be).
std::vector<std::pair<uint64_t, Rule>> angle_chase_rules(const Texts& t, uint64_t start, uint64_t end) {
    auto at = [&](uint64_t a) -> const Text* {
        auto it = a >= start && a < end ? t.find(a) : t.end();
        return it == t.end() ? nullptr : &it->second;
    };
    std::vector<std::pair<uint64_t, Rule>> out;
    for (uint64_t b = start; b < end; b += 4) {  // the snaps: the difference plus the bias, compared with the window
        const Text* j = at(b);
        if (!(j && j->mn == "cmp" && j->ops.size() == 2 && starts_with(j->ops[0], "w") && starts_with(j->ops[1], "w") &&
              gp_no(j->ops[0]) >= 0 && gp_no(j->ops[1]) >= 0))
            continue;
        const int x = gp_no(j->ops[0]);
        uint64_t c = b - 4, less = 0;
        const Text* d;
        while ((d = at(c)) && (!writes(*d, x) || (d->mn == "sub" && d->ops.size() > 2 && gp_no(d->ops[1]) == x &&
                                                  starts_with(d->ops[2], "#")))) {  // through a sub of a constant
            if (writes(*d, x)) less += std::stoull(d->ops[2].substr(1), nullptr, 0);
            c -= 4;
        }
        if (!(d && d->mn == "add" && d->ops.size() == 3 && gp_no(d->ops[2]) >= 0)) continue;
        const auto bias = const_of(t, start, c, gp_no(d->ops[2])), window = const_of(t, start, b, gp_no(j->ops[1]));
        if (!(bias && window && bias->second > less)) continue;
        const uint64_t twice = 2 * (bias->second - less);
        if (window->second != twice && window->second != twice + 1) continue;
        out.push_back({window->first, {"step", "", cat("0x", ax(window->second))}});
        out.push_back({c, {"step", d->ops[2], ""}});
    }
    std::map<uint64_t, std::string> clamps;  // the clamps' cmp with 0 -> the step it clamps
    auto is = [](const Text* j, const char* mn, size_t n) { return j && j->mn == mn && j->ops.size() == n; };
    for (uint64_t a = start; a < end; a += 4) {
        const Text* i = at(a);
        if (!(is(i, "cmp", 2) && i->ops[1] == "#0")) continue;
        const std::string& v = i->ops[0];
        std::vector<uint64_t> sels;
        uint64_t b = a + 4;
        for (; sels.size() < 2 && at(b) && b < a + 48; b += 4) {  // the two selects, the bounds' constants around them
            const std::string& mn = at(b)->mn;
            if (mn == "csel" || mn == "csinc") sels.push_back(b);
            else if (mn != "mov" && mn != "movk") break;
        }
        const Text *t0 = at(b), *t1 = at(b + 4), *t2 = at(b + 8), *t3 = at(b + 12);
        if (sels.size() < 2 || !(is(t0, "cmp", 2) && is(t1, "csel", 4) && is(t2, "cmp", 2) && is(t3, "csel", 4))) continue;
        const std::string &s = t0->ops[1], &u = t2->ops[0];  // the most and the least the step may be
        const Text *hi = nullptr, *lo = nullptr;
        for (uint64_t e : sels) {
            if (at(e)->ops[0] == s && !hi) hi = at(e);
            if (at(e)->ops[0] == u && !lo) lo = at(e);
        }
        if (!(hi && lo && hi != lo && is(hi, "csel", 4) && hi->ops[3] == "gt" && lo->ops.size() == 4 &&
              (lo->ops[3] == "le" || lo->ops[3] == "gt")))
            continue;
        if (!(t0->ops == std::vector<std::string>{v, s} && t2->ops == std::vector<std::string>{u, v} &&
              std::vector<std::string>(t1->ops.begin() + 1, t1->ops.end()) == std::vector<std::string>{v, s, "lt"} &&
              t3->ops[1] == u && t3->ops[3] == "gt"))
            continue;
        for (uint64_t e : sels)
            for (const std::string& r : std::set<std::string>{at(e)->ops[1], at(e)->ops[2]})
                if (r != "wzr") out.push_back({e, {"step", r, ""}});
        clamps[a] = v;
    }
    for (uint64_t a = start + 4; a < end; a += 4) {  // the rate: what multiplies the difference, converted to the clamped step
        const Text *i = at(a), *mul = at(a - 4);
        if (!(i && mul && i->mn == "fcvtzs" && mul->mn == "fmul" && i->ops.size() > 1 && i->ops[1] == mul->ops[0])) continue;
        const Text* nxt = at(a + 4);
        const uint64_t to = nxt && nxt->mn == "b" ? std::stoull(nxt->ops[0].substr(1), nullptr, 16) : a + 4;
        auto c = clamps.find(to);
        if (c == clamps.end() || c->second != i->ops[0]) continue;
        if (mul->ops.size() < 3 || !is_sreg(mul->ops[1]) || !is_sreg(mul->ops[2])) continue;  // a vector element
        const std::string &x = mul->ops[1], &y = mul->ops[2];
        std::vector<std::string> diff;
        for (const std::string& r : {x, y})
            if (const Text* d = fp_def(t, start, a - 4, std::stoi(r.substr(1))); d && d->mn == "scvtf") diff.push_back(r);
        if (diff.size() == 1) out.push_back({a - 4, {"chase", diff[0] == x ? y : x, ""}});
    }
    if (clamps.empty()) fail(cat(ax(start), ": no angle chase in the function"));
    std::vector<std::pair<uint64_t, Rule>> once;  // a window two snaps compare with: its rule once
    for (auto& r : out)
        if (std::none_of(once.begin(), once.end(), [&](auto& o) {
                return o.first == r.first && o.second.kind == r.second.kind && o.second.reg == r.second.reg &&
                       o.second.want == r.second.want;
            }))
            once.push_back(r);
    return once;
}

}  // namespace

void Emitter::expand_angle_chase(const Function& f) {
    auto it = rules.find(f.start);
    if (it == rules.end() || it->second.size() != 1 || it->second[0].kind != "angle_chase") return;
    rules.erase(it);
    Texts t;
    Insn i;
    for (uint64_t a = f.start; a < f.end; a += 4)
        if (decode(f, a, i)) t[a] = {i.mnemonic, split_ops(i.op_str)};
    std::map<uint64_t, std::vector<Rule>> add;
    for (auto& [a, r] : angle_chase_rules(t, f.start, f.end)) add[a].push_back(r);
    for (auto& [a, r] : add)
        if (rules.count(a)) fail(cat(prefix, "+", ax(a), ": a rule of its own in the angle chases of ", ax(f.start)));
    rules.insert(add.begin(), add.end());
}

std::pair<std::set<uint64_t>, std::map<uint64_t, std::vector<Rule>>> parse_hooks(std::istream& in) {
    std::set<uint64_t> hooks;
    std::map<uint64_t, std::vector<Rule>> rules;
    std::string ln;
    for (int n = 1; std::getline(in, ln); n++) {
        std::vector<std::string> w;
        std::string_view body = std::string_view(ln).substr(0, ln.find('#'));
        for (size_t k = 0; k < body.size();) {
            while (k < body.size() && std::isspace(static_cast<unsigned char>(body[k]))) k++;
            size_t e = k;
            while (e < body.size() && !std::isspace(static_cast<unsigned char>(body[e]))) e++;
            if (e > k) w.emplace_back(body.substr(k, e - k));
            k = e;
        }
        if (w.empty()) continue;
        uint64_t a = std::stoull(w[0], nullptr, 16);
        bool kind = false;
        for (const char* k : KINDS) kind |= w.size() > 1 && w[1] == k;
        if (w.size() == 1) {
            hooks.insert(a);
        } else if (kind && w.size() <= (w[1] == "angle_chase" ? 2u : 3u)) {
            bool reg = w.size() == 3 && is_source(w[2]);
            std::vector<Rule>& have = rules[a];
            bool again = !have.empty() && (!reg || have[0].reg.empty());
            for (const Rule& r : have) again |= reg && r.reg == w[2];
            if (again)
                fail(cat("line ", dec(n), ": '", strip(ln), "': a second rule for ", ax(a),
                         " (only reads of other registers may add up)"));
            have.push_back({w[1], reg ? w[2] : "", w.size() == 3 && !reg ? w[2] : ""});
        } else {
            fail(cat("line ", dec(n), ": '", strip(ln), "': not `offset [rule [register | value]]`, rule one of ",
                     "frames, frames2, step, seconds, chase, decay, divisor, tick, tick_last, angle_chase"));
        }
    }
    return {hooks, rules};
}

bool Emitter::decode(const Function& f, uint64_t a, Insn& out) {
    return a >= f.start && a < f.end && cs.one(m.image.data() + a, a, out);
}

std::set<int> Emitter::gp_mentioned(const Insn& i) const {
    std::set<int> out;
    for (const Op& o : i.operands) {
        if (o.type == ARM64_OP_REG) {
            Reg r(i.reg_name(o.reg));
            if (r.gp()) out.insert(r.n);
        } else if (o.type == ARM64_OP_MEM) {
            for (unsigned r : {o.mem.base, o.mem.index})
                if (r) out.insert(Reg(i.reg_name(r)).n);
        }
    }
    return out;
}

uint64_t Emitter::def_before(const Function& f, uint64_t a, const Reg& r) {
    const uint64_t lo = std::max<uint64_t>(f.start, a >= 64 ? a - 64 : 0);
    Insn j;
    for (uint64_t b = a - 4; b >= lo && b < a; b -= 4) {
        if (!decode(f, b, j) || is_branch(j.mnemonic)) break;
        if (gp_mentioned(j).count(r.n)) {
            if (!j.operands.empty() && j.operands[0].type == ARM64_OP_REG && Reg(j.reg_name(j.operands[0].reg)).n == r.n)
                return b;
            break;
        }
    }
    fail(cat(ax(a), ": what sets the rest of ", r.name, " is not right before it"));
}

bool Emitter::chain_goes_on(const Function& f, uint64_t a, const Reg& r) {
    Insn j;
    for (uint64_t b = a + 4; b < f.end && b < a + 64; b += 4) {
        if (!decode(f, b, j) || is_branch(j.mnemonic)) return false;
        if (gp_mentioned(j).count(r.n)) return j.mnemonic == "movk" && Reg(j.reg_name(j.operands[0].reg)).n == r.n;
    }
    return false;
}

bool Emitter::reg_const(const Function& f, uint64_t a, const Reg& r, uint64_t& value, uint64_t& start) {
    Insn i;
    decode(f, a, i);
    const std::string& mn = i.mnemonic;
    const Ops& ops = i.operands;
    Reg d(i.reg_name(ops[0].reg));
    if (d.n != r.n || !d.gp()) fail(cat(ax(a), ": ", mn, " ", i.op_str, " does not set ", r.name));
    const uint64_t mask = mask_bits(d.bits());
    const unsigned sh = ops.size() > 1 && ops.back().shift.type ? ops.back().shift.value : 0;
    start = a;
    if (mn == "ldr" && ops[1].type == ARM64_OP_IMM) {  // literal
        value = 0;
        for (int k = d.bits() / 8 - 1; k >= 0; k--) value = value << 8 | m.image[size_t(ops[1].imm) + size_t(k)];
        return true;
    }
    if (mn == "mov" && ops[1].type == ARM64_OP_IMM) return value = uint64_t(ops[1].imm) & mask, true;
    if (mn == "movz") return value = shl64(uint64_t(ops[1].imm), sh) & mask, true;
    if (mn == "movn") return value = ~shl64(uint64_t(ops[1].imm), sh) & mask, true;
    if (mn == "orr" && ops.size() == 3 && ops[2].type == ARM64_OP_IMM && Reg(i.reg_name(ops[1].reg)).zr())
        return value = uint64_t(ops[2].imm) & mask, true;
    if (mn == "movk") {
        uint64_t prev;
        if (!reg_const(f, def_before(f, a, d), d, prev, start)) fail(cat(ax(a), ": movk on a register that holds no constant"));
        value = ((prev & ~shl64(0xFFFF, sh)) | shl64(uint64_t(ops[1].imm) & 0xFFFF, sh)) & mask;
        return true;
    }
    return false;
}

Emitter::RuleConst Emitter::rule_const(const Function& f, const Insn& i) {
    const std::string& mn = i.mnemonic;
    const Ops& ops = i.operands;
    if (ops.empty() || ops[0].type != ARM64_OP_REG) fail(cat(ax(i.address), ": ", mn, " ", i.op_str, " holds no value a rule can take"));
    Reg d(i.reg_name(ops[0].reg));
    RuleConst out;
    out.start = i.address;
    bool imm_form = false;
    for (const char* k : {"cmp", "cmn", "add", "sub", "adds", "subs", "ccmp", "ccmn"}) imm_form |= mn == k;
    if (imm_form && d.gp()) {
        const Op& o = mn == "ccmp" || mn == "ccmn" ? ops[1] : ops.back();
        if (o.type == ARM64_OP_IMM) {
            out.form = "imm";
            out.value = shl64(uint64_t(o.imm), o.shift.type == ARM64_SFT_LSL ? o.shift.value : 0);
            return out;
        }
    }
    if (mn == "umull" && d.gp()) {
        Insn nxt;
        if (!(decode(f, i.address + 4, nxt) && nxt.mnemonic == "lsr" && nxt.operands[2].type == ARM64_OP_IMM &&
              Reg(nxt.reg_name(nxt.operands[0].reg)).n == d.n && d.n == Reg(nxt.reg_name(nxt.operands[1].reg)).n))
            fail(cat(ax(i.address), ": umull without the lsr of a division right after it"));
        const int64_t s = nxt.operands[2].imm;
        Reg regs[2] = {Reg(i.reg_name(ops[1].reg)), Reg(i.reg_name(ops[2].reg))};
        for (int k = 0; k < 2; k++) {  // the magic number in one, the dividend in the other
            const Reg &x = regs[k], &y = regs[1 - k];
            uint64_t magic = 0, start = 0;
            try {
                if (!reg_const(f, def_before(f, i.address, y), y, magic, start)) magic = 0;
            } catch (const std::runtime_error&) {
                continue;
            }
            const uint64_t n = magic ? uint64_t(std::nearbyint(std::ldexp(1.0, int(s)) / double(magic))) : 0;
            // floor(x * magic / 2^s) == floor(x / n) for every 32-bit x (Granlund and Montgomery)
            const uint64_t lo = shl64(1, s), prod = magic * n, slack = s >= 32 ? shl64(1, s - 32) : 0;
            if (n && prod >= lo && prod - lo <= slack) {
                out.form = "div", out.value = n, out.start = start, out.dividend = x.name;
                return out;
            }
        }
        fail(cat(ax(i.address), ": umull by no magic number of a division by a constant"));
    }
    if (d.gp() && (mn == "mov" || mn == "movz" || mn == "movn" || mn == "movk" || mn == "orr" || mn == "ldr")) {
        if (reg_const(f, i.address, d, out.value, out.start)) {
            if (chain_goes_on(f, i.address, d))
                fail(cat(ax(i.address), ": a movk after it still changes ", d.name, ": the rule goes on the last one"));
            out.form = "int";
            return out;
        }
        out.start = i.address;
    }
    if (d.kind == "s" && mn == "fmov" && ops[1].type == ARM64_OP_FP) {
        out.form = "float", out.fvalue = ops[1].fp;
        return out;
    }
    if (d.kind == "s" && mn == "ldr" && ops[1].type == ARM64_OP_IMM) {
        uint64_t bits = 0;
        for (int k = 3; k >= 0; k--) bits = bits << 8 | m.image[size_t(ops[1].imm) + size_t(k)];
        out.form = "float", out.fvalue = f32(bits);
        return out;
    }
    bool result = false;
    for (const char* k : {"ldr", "ldur", "ldrb", "ldurb", "ldrh", "ldurh", "ldrsw", "ldursw", "fcvtzu", "fcvtzs", "fmov",
                          "scvtf", "ucvtf"})
        result |= mn == k;
    if (result && ops.size() == 2 && (d.kind == "w" || d.kind == "s")) {
        out.form = "result";
        return out;
    }
    fail(cat(ax(i.address), ": ", mn, " ", i.op_str, " holds no value a rule can take"));
}

std::string Emitter::rule_stmt(const Function& f, const Insn& i) {
    const uint64_t a = i.address;
    const std::vector<Rule>& all = rules.at(a);
    if (all[0].kind == "angle_chase") fail(cat(prefix, "+", ax(a), " angle_chase: no function starts there"));
    if (!all[0].reg.empty()) {  // reads
        rule_reads.clear(), rule_uses.clear();
        for (const Rule& r : all) {
            std::string wrap = Reg(r.reg.c_str()).kind == "w" ? wrap_of(r.kind).first : wrap_of(r.kind).second;
            if (wrap.empty()) fail(cat(prefix, "+", ax(a), " ", r.kind, ": ", r.kind, " does not apply to ", r.reg));
            rule_reads[r.reg] = wrap;
        }
        std::string stmt;
        try {
            stmt = insn(f, i);
        } catch (...) {
            rule_reads.clear();
            throw;
        }
        rule_reads.clear();
        for (const Rule& r : all)
            if (std::find(rule_uses.begin(), rule_uses.end(), r.reg) == rule_uses.end())
                fail(cat(prefix, "+", ax(a), " ", r.kind, ": ", i.mnemonic, " ", i.op_str, " does not read ", r.reg));
        return stmt;
    }
    const Rule& rule = all[0];
    const std::string& kind = rule.kind;
    const std::string& want = rule.want;
    const std::string where = cat(prefix, "+", ax(a), " ", kind);
    RuleConst c = rule_const(f, i);
    Reg d(i.reg_name(i.operands[0].reg));
    if (c.form == "result") {
        std::string wrap = d.gp() ? wrap_of(kind).first : wrap_of(kind).second;
        if (wrap.empty() || !want.empty())
            fail(cat(where, ": ", kind, want.empty() ? "" : " " + want, " does not apply to what ", i.mnemonic, " ",
                     i.op_str, " writes"));
        std::string after = d.gp() ? d.w(fill(wrap, d.r())) : fw(d, fill(wrap, fr(d)));
        return cat(insn(f, i), " ", after);
    }
    const bool fkind = kind == "seconds" || kind == "chase" || kind == "decay";
    bool bits = false;
    std::string expr;
    if (kind == "tick" || kind == "tick_last" || kind == "frames2") {
        const std::string& mn = i.mnemonic;
        if (kind != "frames2" && !(c.form == "imm" && (mn == "add" || mn == "sub" || mn == "adds" || mn == "subs")))
            fail(cat(where, ": ", kind, " takes the immediate of an add or sub"));
        if (kind == "frames2" && !(c.form == "int" && d.bits() == 64))
            fail(cat(where, ": frames2 takes a 64-bit constant, two counts"));
        if (!want.empty() && [&] { const int64_t w = want_int(want, where); return w < 0 || uint64_t(w) != c.value; }())
            fail(cat(where, ": the constant is ", hxu(c.value), ", not ", want));
        expr = kind != "frames2" ? cat("(nx::fps::", kind == "tick" ? "first" : "last", "_tick() ? ",
                                       dec(int64_t(c.value)), "u : 0u)")
                              : cat("uint64_t(nx::fps::frames(", dec(int64_t(c.value >> 32)), "u)) << 32 | nx::fps::frames(",
                                    dec(int64_t(c.value & 0xFFFFFFFF)), "u)");
    } else {
        if (c.form == "int" && (kind == "step" || kind == "divisor") && want.empty())
            fail(cat(where, ": give the value, an integer (0xb60b5f) or a float (3.1415927): ", d.name, " could hold either"));
        bits = c.form == "int" && (fkind || float_text(want));
        if (bits) {
            if (d.bits() != 32) fail(cat(where, ": ", d.name, " holds no float"));
            c.fvalue = f32(c.value), c.form = "float";
        }
        if (c.form == "float") {
            if (!want.empty() && want_float(want, where) != c.fvalue)
                fail(cat(where, ": the constant is ", pyfloat(c.fvalue), ", not ", want));
            if (kind == "seconds" && c.fvalue != double(float(1.0 / 30)))
                fail(cat(where, ": ", pyfloat(c.fvalue), " is not 1/30"));
            expr = fill(wrap_of(kind).second, flit(c.fvalue));
        } else {
            if (fkind) fail(cat(where, ": ", i.mnemonic, " ", i.op_str, " holds no float"));
            if (!want.empty() && [&] { const int64_t w = want_int(want, where); return w < 0 || uint64_t(w) != c.value; }())
                fail(cat(where, ": the constant is ", hxu(c.value), ", not ", want));
            if (c.value >> 32) fail(cat(where, ": ", hxu(c.value), " is wider than 32 bits"));
            if (c.form == "div" && kind != "divisor") fail(cat(where, ": a division takes the divisor rule"));
            expr = fill(wrap_of(kind).first, kind != "step" ? dec(int64_t(c.value)) + "u" : hxu(c.value) + "u");
        }
    }
    if (c.start != a || c.form == "div") rule_spans.push_back({c.start, c.form == "div" ? a + 4 : a, where});
    if (c.form == "imm") {
        rule_imm = expr;
        std::string stmt;
        try {
            stmt = insn(f, i);
        } catch (...) {
            rule_imm.clear();
            throw;
        }
        rule_imm.clear();
        return stmt;
    }
    if (c.form == "div") {
        rule_skip.insert(a + 4);
        return d.w(cat(Reg(c.dividend.c_str()).r(), " / ", expr));
    }
    if (d.kind == "s") return fw(d, expr);
    return d.w(bits ? cat("std::bit_cast<uint32_t>(", expr, ")") : expr);
}

void Emitter::rule_check_spans() {
    for (const RuleSpan& s : rule_spans)
        for (uint64_t t : labels)
            if (s.start < t && t <= s.end)
                fail(cat(s.where, ": a branch lands at ", ax(t), ", inside ", ax(s.start), "-", ax(s.end), ", which it rewrites"));
}

}  // namespace rc
