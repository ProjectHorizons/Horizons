// Works on the emitted text: each line is split once into steps (roughly its statements) with the registers and flags
// they read and write, the dirty and the live ones follow from the steps, and the lines are written again from both.
#include "regcache.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string_view>

#include "pyfmt.h"

namespace rc {

namespace {

using sv = std::string_view;

enum : uint8_t { NF = 1, ZF = 2, CF = 4, VF = 8, LT = 16, CONTEXT_FLAGS = 15, ALL_FLAGS = 31 };  // LT: nx::Flags::lt

// Registers (as clobbers.h's masks: bit n for xn, 32 + n for vn) and flags
struct Set {
    uint64_t regs = 0;
    uint8_t flags = 0;
    Set operator|(Set o) const { return {regs | o.regs, uint8_t(flags | o.flags)}; }
    Set operator-(Set o) const { return {regs & ~o.regs, uint8_t(flags & ~o.flags)}; }
    bool operator==(const Set&) const = default;
};
constexpr Set EVERYTHING{~0ull, ALL_FLAGS};

// A register or flag in the text: c.x[8], c.v[0], c.zf. A flag helper's context, the "c" of "(c,", is a CONTEXT.
struct Ref {
    enum Kind : uint8_t { X, V, FLAG, CONTEXT } kind;
    uint8_t n;  // the register's number, the flag's bit
    uint32_t pos, end;
};

// What runs one after the other in a line. A call that sees the context, or a return, is a step of its own; the
// writes of any other come after its reads.
struct Step {
    enum Kind : uint8_t { PLAIN, CALL, TAIL_CALL, RETURN } kind = PLAIN;
    Set reads, writes;
    Set kills;                  // written whole, whatever happens
    uint32_t pos = 0, end = 0;  // of the call or the return
    uint32_t stop = 0;          // where its text ends
    Set spill, late;            // what the context gets before it, and after a tail call
    bool value = false;         // `x = ...;` and no more: not written when nobody reads x
    bool cond = false;          // may do nothing: `if (...) ...`, a switch
};

struct Line {
    std::string text;
    uint32_t cut = 0;       // where the comment starts
    uint32_t ref = 0, step = 0;  // its first ones; the next line's end them
    bool restores = false;  // where a longjmp lands: the context is right, no local is
    std::vector<uint32_t> next;
};

constexpr sv RESTORE = "js_[jr_].restore(c);";

bool w(char ch) { return is_word(ch); }
bool dig(char ch) { return ch >= '0' && ch <= '9'; }
bool at(sv s, size_t i, sv t) { return s.compare(i, t.size(), t) == 0; }
size_t skip_space(sv s, size_t i) {
    while (i < s.size() && s[i] == ' ') i++;
    return i;
}
bool plain_assign(sv s, size_t i) { return i < s.size() && s[i] == '=' && !(i + 1 < s.size() && s[i + 1] == '='); }
bool compound_assign(sv s, size_t i) {
    return i < s.size() && ((std::strchr("+-*/|&^", s[i]) && plain_assign(s, i + 1)) || at(s, i, "++") || at(s, i, "--"));
}
// Does a statement start at i, one that runs whenever its block does?
bool at_statement(sv s, size_t i) {
    while (i > 0 && s[i - 1] == ' ') i--;
    return i == 0 || s[i - 1] == ';' || s[i - 1] == '{' || s[i - 1] == '}';
}

// just past the ')' of the '(' at i
size_t close_paren(sv s, size_t i) {
    int depth = 0;
    for (; i < s.size(); i++) {
        if (s[i] == '(') {
            depth++;
        } else if (s[i] == ')') {
            if (--depth == 0) return i + 1;
        } else if (s[i] == '"') {
            i = s.find('"', i + 1);
            if (i == sv::npos) break;
        }
    }
    throw std::runtime_error("regcache: unbalanced: " + std::string(s));
}

uint64_t hex(sv s) {
    uint64_t v = 0;
    for (char ch : s) v = v << 4 | uint64_t(dig(ch) ? ch - '0' : ch - 'A' + 10);
    return v;
}

// "L_<address>:;"
std::optional<uint64_t> label_of(sv s) {
    s = strip(s);
    if (!starts_with(s, "L_") || !ends_with(s, ":;")) return std::nullopt;
    return hex(s.substr(2, s.size() - 4));
}

// The address in a recompiled function's symbol (main_0200B350), nothing when it is not one
std::optional<uint64_t> direct_address(sv name) {
    const size_t us = name.rfind('_');
    if (us == sv::npos || us == 0 || name.size() - us - 1 < 8 || name.find(':') != sv::npos) return std::nullopt;
    const sv digits = name.substr(us + 1);
    for (char ch : digits)
        if (!dig(ch) && !(ch >= 'A' && ch <= 'F')) return std::nullopt;
    return hex(digits);
}

sv callee(sv call) { return call.substr(0, call.find_first_of("(<")); }
bool indirect(sv name) { return name == "nx::call" || name == "nx_likely"; }

// What a flag helper of nx/cpu.h computes, a flag at a time; empty when it is not known here. a and b are read more than
// once: no calls.
std::string flag_value(sv fn, uint8_t flag, const std::string& a, const std::string& b, const std::string& carry) {
    const bool wide = ends_with(fn, "64");
    const std::string sign = wide ? "63" : "31", s = wide ? "int64_t(" : "int32_t(";
    if (fn == "nx::subs32" || fn == "nx::subs64") switch (flag) {
        case NF: return cat("(", a, " - ", b, ") >> ", sign);
        case ZF: return cat(a, " == ", b);
        case CF: return cat(a, " >= ", b);
        case LT: return cat(s, a, ") < ", s, b, ")");
        }
    if ((fn == "nx::adds32" || fn == "nx::adds64") && carry == "0") switch (flag) {
        case NF: return cat("(", a, " + ", b, ") >> ", sign);
        case ZF: return cat(a, " + ", b, " == 0");
        case CF: return cat(a, " + ", b, " < ", a);
        }
    if (fn == "nx::set_nzcv" && a.size() <= 2 && dig(a[0]) && dig(a.back())) {
        const int v = std::atoi(a.c_str()), nf = v >> 3 & 1, vf = v & 1;
        return dec(flag == NF ? nf : flag == ZF ? v >> 2 & 1 : flag == CF ? v >> 1 & 1 : flag == VF ? vf : nf != vf);
    }
    if (fn == "nx::logic32" || fn == "nx::logic64") switch (flag) {
        case NF: case LT: return cat("(", a, ") >> ", sign);
        case ZF: return cat("(", a, ") == 0");
        case CF: case VF: return "0";
        }
    if (starts_with(fn, "nx::fcmp")) switch (flag) {
        case NF: return cat(a, " < ", b);
        case ZF: return cat(a, " == ", b);
        case CF: return cat("!(", a, " < ", b, ")");
        case LT: return cat("!(", a, " >= ", b, ")");
        }
    return "";
}

constexpr const char* FLAG_NAME[] = {"nf", "zf", "cf", "vf", "lt"};

class Cache {
public:
    Cache(std::vector<std::string> source, const Clobbers* c, const Liveness* l, uint64_t start) : clobbers(c), live(l) {
        if (live)
            if (auto it = live->find(start); it != live->end()) own = &it->second;
        lines.resize(source.size());
        steps.reserve(2 * source.size()), refs.reserve(4 * source.size());
        for (size_t k = 0; k < lines.size(); k++) {
            lines[k].text = std::move(source[k]);
            lines[k].ref = uint32_t(refs.size()), lines[k].step = uint32_t(steps.size());
            scan(lines[k]);
        }
        lines.push_back({.ref = uint32_t(refs.size()), .step = uint32_t(steps.size())});
        locals = used;
        if (own) {  // the callee-saved registers its callees, its caller or it take from one another: locals here too
            uint64_t shared = own->in | own->changed;
            for (const uint64_t a : direct)
                if (auto it = live->find(a); it != live->end()) shared |= it->second.in | it->second.changed;
            locals.regs |= shared & OWN;
        }
    }

    std::vector<std::string> run() {
        if (locals == Set{}) {
            std::vector<std::string> out;
            for (size_t k = 0; k + 1 < lines.size(); k++) out.push_back(std::move(lines[k].text));
            return out;
        }
        link();
        find_spills();
        find_live();
        std::vector<std::string> out(2);  // the header, and the locals once it is known which
        out[0] = lines[0].text;
        for (size_t k = 1; k + 1 < lines.size(); k++) out.push_back(write(k));
        const Set entry = live_in[1];
        mentioned = mentioned | entry;
        // Does the entry's value count? An OWN register's the function only saves and restores is its caller's, not here.
        const uint64_t given = own ? ~OWN | own->in : ~0ull;
        auto declare = [&](const char* type, int first, const char* local, const char* context, const char* none) {
            std::string d;
            for (int r = 0; r < 32; r++) {
                const uint64_t bit = 1ull << (first + r);
                if (!(mentioned.regs & bit)) continue;
                d += cat(d.empty() ? "" : ", ", local, dec(r));
                if (entry.regs & bit) d += given & bit ? cat(" = ", context, dec(r), "]") : none;
            }
            if (!d.empty()) out[1] += cat(out[1].empty() ? "" : "\n", "    ", type, " ", d, ";");
        };
        declare("uint64_t", 0, "x", "c.x[", " = 0");
        if (mentioned.flags) out[1] += cat(out[1].empty() ? "" : "\n", "    nx::Flags fl_", entry.flags ? "{c.nf, c.zf, c.cf, c.vf, uint8_t(c.nf != c.vf)}" : "", ";");
        declare("nx::V128", 32, "vr", "c.v[", "{}");
        return out;
    }

private:
    const Clobbers* clobbers;
    const Liveness* live;
    const Live* own = nullptr;  // the function's
    std::vector<Line> lines;    // and one past the end
    std::vector<Ref> refs;
    std::vector<Step> steps;
    std::vector<uint64_t> direct;  // the functions it calls
    Set used;                      // what the text names
    Set locals;                    // what has a local
    Set mentioned;                 // what the output names
    std::vector<Set> live_in;

    // The refs and steps of a line
    void scan(Line& ln) {
        const sv all = ln.text;
        ln.cut = uint32_t(std::min(all.find(" // "), all.size()));
        const sv s = all.substr(0, ln.cut);
        if (contains(s, RESTORE)) return void(ln.restores = true);
        const sv code = strip(s);
        const sv own_code = past_hook(code);
        const bool cond = starts_with(own_code, "if ") || starts_with(own_code, "switch");
        Step now;
        auto finish = [&](size_t stop) {
            now.cond = cond || (now.kind != Step::PLAIN && !at_statement(s, now.pos));  // `if (!run_) return;` after a call
            if (now.cond) now.kills.regs = 0;
            now.stop = uint32_t(stop);
            steps.push_back(now);
            now = {};
        };
        size_t call_end = 0, start = 0;
        for (size_t i = 0; i < s.size();) {
            const char ch = s[i];
            if (ch == '"') {
                i = s.find('"', i + 1);
                if (i == sv::npos) throw std::runtime_error("regcache: unterminated string");
                i++;
            } else if (dig(ch)) {
                while (i < s.size() && w(s[i])) i++;
            } else if (ch == ';') {
                i++;
                if (at(s, i, " else ")) continue;  // both arms write the flags (ccmp)
                const sv st = s.substr(start, i - start);  // (nx::ld_acq, nx::ldxr: loads that do more than give a value)
                now.value = !cond && now.kills.regs && now.kills == now.writes && starts_with(strip(st), "c.x[") &&
                            st.find_first_of("{}\"") == sv::npos && !contains(st, "(c,") && !contains(st, "nx::ld");
                start = i;
                finish(i);
            } else if (!w(ch)) {
                i++;
            } else {
                size_t e = i + 1;
                while (e < s.size() && (w(s[e]) || s[e] == ':')) e++;
                const sv name = s.substr(i, e - i);
                const bool member = i > 0 && (s[i - 1] == '.' || s[i - 1] == '>');
                if (name == "c" && !member && e < s.size() && s[e] == '.') {
                    i = context(s, i, now);
                } else if (name == "return" && s[skip_space(s, e)] == ';' && e < s.size() && s[e] == ';' && call_end + 1 != i) {
                    now.kind = Step::RETURN, now.pos = uint32_t(i), now.end = uint32_t(e + 1);
                    i = e;
                } else {
                    i = member ? e : call(s, i, e, now, call_end);
                }
            }
        }
        if (!(now.reads == Set{} && now.writes == Set{})) finish(s.size());
    }

    // "c." at i: a register, a flag or another field; where it ends
    size_t context(sv s, size_t i, Step& now) {
        const char f = i + 2 < s.size() ? s[i + 2] : ' ';
        if ((f == 'x' || f == 'v') && at(s, i + 3, "[") && dig(s[i + 4])) {
            int n = 0;
            size_t e = i + 4;
            for (; dig(s[e]); e++) n = n * 10 + (s[e] - '0');
            if (s[e] != ']') return e;  // an index that is no number: k
            e++;
            refs.push_back({f == 'x' ? Ref::X : Ref::V, uint8_t(n), uint32_t(i), uint32_t(e)});
            const Set bit{1ull << (f == 'x' ? n : 32 + n), 0};
            used = used | bit;
            size_t to = skip_space(s, e);
            if (plain_assign(s, to)) {
                now.writes = now.writes | bit;
                if (at_statement(s, i)) now.kills = now.kills | bit;
                else now.reads = now.reads | bit;
                return e;
            }
            if (f == 'v' && s[e] == '.') {  // a lane: c.v[0].u32[1] =
                size_t k = e + 1;
                while (k < s.size() && w(s[k])) k++;
                if (at(s, k, "["))
                    if (const size_t end = s.find(']', k); end != sv::npos) to = skip_space(s, end + 1);
            }
            if (plain_assign(s, to) || compound_assign(s, to) || (i >= 8 && at(s, i - 8, "memcpy(&"))) now.writes = now.writes | bit;
            now.reads = now.reads | bit;
            return e;
        }
        for (int k = 0; k < 5; k++)
            if (at(s, i + 2, FLAG_NAME[k]) && !(i + 4 < s.size() && w(s[i + 4]))) {
                const Set bit{0, uint8_t(1 << k)};
                refs.push_back({Ref::FLAG, bit.flags, uint32_t(i), uint32_t(i + 4)});
                used = used | bit;
                if (plain_assign(s, skip_space(s, i + 4))) now.writes = now.writes | bit;
                else now.reads = now.reads | bit;
                return i + 4;
            }
        return i + 2;
    }

    // The name [i, e): a flag helper's, a call's that sees the context, a goto or any other; where to go on
    size_t call(sv s, size_t i, size_t e, Step& now, size_t& call_end) {
        sv name = s.substr(i, e - i);
        size_t open = e;
        if (name == "js_" && at(s, e, "[")) {  // js_[0].save(c)
            open = s.find("].", e);
            if (open == sv::npos) return e;
            open += 2;
            while (open < s.size() && w(s[open])) open++;
        } else if (open < s.size() && s[open] == '<') {
            while (open < s.size() && !std::strchr("<>()", s[++open])) {}
            if (at(s, open, ">")) open++;
        }
        if (!at(s, open, "(c") || open + 2 >= s.size() || (s[open + 2] != ',' && s[open + 2] != ')')) return e;
        auto one_of = [&](std::initializer_list<sv> l) { return std::find(l.begin(), l.end(), name) != l.end(); };
        const bool get = name == "nx::get_nzcv";
        if (get || one_of({"nx::subs32", "nx::subs64", "nx::adds32", "nx::adds64", "nx::logic32", "nx::logic64", "nx::set_nzcv",
                           "nx::fcmp", "nx::fcmpe"})) {
            refs.push_back({Ref::CONTEXT, 0, uint32_t(open + 1), uint32_t(open + 2)});
            used.flags |= ALL_FLAGS;
            if (get) now.reads.flags |= CONTEXT_FLAGS;
            else now.writes.flags = now.kills.flags = ALL_FLAGS;
            return open + 2;
        }
        if (one_of({"nx::clrex", "nx::ldxr", "nx::stxr", "nx::ldxp", "nx::stxp", "nx::mrs", "nx::msr"})) return open + 2;  // no register
        size_t end = close_paren(s, open);
        if (!at(s, end, ";")) throw std::runtime_error("regcache: call inside an expression: " + std::string(strip(s)));
        call_end = ++end;
        now.kind = at(s, end, " return;") ? Step::TAIL_CALL : Step::CALL;
        now.pos = uint32_t(i), now.end = uint32_t(end);
        if (own && live)
            if (const auto a = direct_address(name)) direct.push_back(*a);
        return open + 2;
    }

    // The instruction's own statement, behind the call of its hook
    static sv past_hook(sv s) {
        if (starts_with(s, "nx_hook(")) return strip(s.substr(s.find(';') + 1));
        if (starts_with(s, "{ bool run_")) return strip(s.substr(s.find("return; }") + 9));
        return s;
    }

    // Does the line never go on to the next?
    static bool terminal(sv s) {
        s = past_hook(strip(s));
        return starts_with(s, "goto ") || s == "return;" || starts_with(s, "throw") ||
               (starts_with(s, "{") && ends_with(s, "return; }") && !starts_with(s, "{ if")) ||
               (starts_with(s, "switch (") && contains(s, "default: nx::call")) || starts_with(s, "nx::unimpl(");
    }

    void link() {
        std::vector<std::pair<uint64_t, uint32_t>> labels;  // sorted: the lines are in the order of their addresses
        for (uint32_t k = 0; k + 1 < lines.size(); k++)
            if (const auto a = label_of(lines[k].text)) labels.push_back({*a, k});
        std::sort(labels.begin(), labels.end());
        for (uint32_t k = 0; k + 1 < lines.size(); k++) {
            Line& ln = lines[k];
            const sv s = sv(ln.text).substr(0, ln.cut);
            if (k > 0 && !ln.restores) {
                for (size_t i = 0; (i = s.find("goto L_", i)) != sv::npos;) {
                    const size_t e = s.find(';', i += 7);
                    const uint64_t a = hex(s.substr(i, e - i));
                    auto it = std::lower_bound(labels.begin(), labels.end(), std::pair(a, 0u));
                    if (it != labels.end() && it->first == a) ln.next.push_back(it->second);
                }
                if (terminal(s)) continue;
            }
            if (k + 2 < lines.size()) ln.next.push_back(k + 1);
        }
    }

    const Live* live_of(sv name) const {
        const auto a = own ? direct_address(name) : std::nullopt;
        if (!a) return nullptr;
        const auto it = live->find(*a);
        return it == live->end() ? nullptr : &it->second;
    }
    // what a call reads or passes on, as a liveness mask
    uint64_t read_by(sv call, bool blr) const {
        if (!own) return ~0ull;
        if (indirect(callee(call)))  // x8 says where a result goes, unless blr took its target from it
            return ~TRACKED | (blr && ends_with(call, " c.x[8]);") ? 0 : 1ull << 8) | own->call;
        const Live* l = live_of(callee(call));
        return l ? ~TRACKED | l->in : ~0ull;
    }
    // The context's OWN registers are anybody's: whatever this function last wrote there may be gone, so each one
    // wanted is written again.
    uint64_t rewritten() const { return own ? OWN : 0; }
    // The registers still equal to their locals after a call (never the flags: an outlined callee may have set them).
    // A hook may run guest code, which uses the context's OWN registers as its own.
    uint64_t kept_by(sv call) const {
        const sv name = callee(call);
        if (indirect(name)) return KEPT;
        if (name == "nx_hook" || name == "nx_hook_entry") return rewritten();
        const auto a = clobbers ? direct_address(name) : std::nullopt;
        if (!a) return 0;
        const auto it = clobbers->find(*a);
        return KEPT & ~(it == clobbers->end() ? 0 : it->second);
    }
    sv text(const Line& ln, const Step& s) const { return sv(ln.text).substr(s.pos, s.end - s.pos); }

    // What each call and return writes to the context: the locals that may differ from it (dirty) and are wanted there
    void find_spills() {
        const size_t n = lines.size() - 1;
        std::vector<Set> dirty(n);
        auto after = [&](size_t k, Set d) {
            for (uint32_t q = lines[k].step; q < lines[k + 1].step; q++) {
                d = d | steps[q].writes;
                if (steps[q].kind != Step::PLAIN && steps[q].kind != Step::RETURN && !steps[q].cond) d = {};
            }
            return d;
        };
        for (bool again = true; again;) {
            again = false;
            for (size_t k = 0; k < n; k++) {
                const Set o = lines[k].restores ? Set{} : after(k, dirty[k]);
                for (uint32_t to : lines[k].next)
                    if (const Set d = dirty[to] | o; !(d == dirty[to])) dirty[to] = d, again = true;
            }
        }
        for (size_t k = 0; k < n; k++) {
            Set d = dirty[k];
            for (uint32_t q = lines[k].step; q < lines[k + 1].step; q++) {
                Step& s = steps[q];
                if (s.kind == Step::PLAIN) {
                    d = d | s.writes;
                    continue;
                }
                const Line& ln = lines[k];
                const uint64_t wanted = s.kind != Step::RETURN ? read_by(text(ln, s), s.kind == Step::CALL)
                                        : own                  ? ~TRACKED | own->out | own->changed
                                                               : ~0ull;
                s.spill.regs = (d.regs | rewritten()) & (wanted | NZCV) & locals.regs;  // here the bit is x18, always wanted
                if (d.flags && wanted & NZCV) s.spill.flags = CONTEXT_FLAGS;
                if (s.kind == Step::TAIL_CALL && own) {  // OWN registers its caller finds changed: the callee may have used the context for others
                    const Live* l = live_of(callee(text(ln, s)));
                    s.late.regs = own->changed & ~(l ? l->changed : 0) & OWN & locals.regs;
                }
                s.reads = s.reads | s.spill | s.late;
                if (s.kind != Step::RETURN && !s.cond) d = {};
                d = d | s.writes;
            }
        }
    }

    // What is read before s, when `after` is after it. Its call gives new values to all that is live and not kept.
    Set before(const Line& ln, const Step& s, Set after) const {
        if (!s.cond) {
            if (s.kind == Step::CALL) after = after - Set{~kept_by(text(ln, s)), ALL_FLAGS};
            else if (s.kind != Step::PLAIN) after = {};
        }
        if (s.value && (after.regs & s.kills.regs) == 0) return after;
        return (after - s.kills) | s.reads;
    }

    void find_live() {
        const size_t n = lines.size() - 1;
        live_in.assign(n + 1, {});
        for (bool again = true; again;) {
            again = false;
            for (size_t k = n; k-- > 0;) {
                Set in;
                for (uint32_t to : lines[k].next) in = in | live_in[to];
                for (uint32_t q = lines[k + 1].step; q-- > lines[k].step;) in = before(lines[k], steps[q], in);
                if (lines[k].restores) in = {};
                if (!(in == live_in[k])) live_in[k] = in, again = true;
            }
        }
    }

    std::string stores(Set s) {
        mentioned = mentioned | s;
        std::string o;
        for (int r = 0; r < 32; r++)
            if (s.regs >> r & 1) o += cat("c.x[", dec(r), "] = x", dec(r), "; ");
        for (int r = 0; r < 32; r++)
            if (s.regs >> (32 + r) & 1) o += cat("c.v[", dec(r), "] = vr", dec(r), "; ");
        if (s.flags) o += "c.nf = fl_.nf; c.zf = fl_.zf; c.cf = fl_.cf; c.vf = fl_.vf; ";
        return o;
    }
    std::string loads(Set s) {
        s.regs &= locals.regs;
        mentioned = mentioned | s;
        std::string o;
        for (int r = 0; r < 32; r++)
            if (s.regs >> r & 1) o += cat(" x", dec(r), " = c.x[", dec(r), "];");
        for (int r = 0; r < 32; r++)
            if (s.regs >> (32 + r) & 1) o += cat(" vr", dec(r), " = c.v[", dec(r), "];");
        for (int f = 0; f < 4; f++)
            if (s.flags >> f & 1) o += cat(" fl_.", FLAG_NAME[f], " = c.", FLAG_NAME[f], ";");
        if (s.flags & LT) o += " fl_.lt = c.nf != c.vf;";
        return o;
    }

    // [from, to) of the line with the locals in place of the context's registers; r: the next ref, moved past them
    void locals_in(std::string& o, const Line& ln, size_t from, size_t to, uint32_t& r, uint32_t end) {
        for (; r < end && refs[r].pos < to; r++) {
            const Ref& f = refs[r];
            o.append(ln.text, from, f.pos - from);
            from = f.end;
            switch (f.kind) {
            case Ref::X: o += cat("x", dec(f.n)), mentioned.regs |= 1ull << f.n; break;
            case Ref::V: o += cat("vr", dec(f.n)), mentioned.regs |= 1ull << (32 + f.n); break;
            case Ref::FLAG: o += "fl_", o.append(ln.text, f.pos + 1, 3), mentioned.flags |= f.n; break;
            case Ref::CONTEXT: o += "fl_", mentioned.flags = ALL_FLAGS; break;
            }
        }
        o.append(ln.text, from, to - from);
    }

    // The flag helper's statement whose context is refs[r], with only the flags in `live` computed: into o, where it
    // starts at `start`. Where the text goes on; 0 when the whole helper is needed.
    size_t narrow(std::string& o, const Line& ln, size_t start, uint32_t& r, uint32_t end, uint8_t live_flags) {
        const sv s = sv(ln.text).substr(0, ln.cut), fn = s.substr(start, refs[r].pos - 1 - start);
        const size_t open = refs[r].pos - 1, close = close_paren(s, open);
        if (!at(s, close, ";") || s[open + 2] != ',') return 0;
        std::vector<std::pair<size_t, size_t>> args;
        for (size_t k = open + 3, from = k, depth = 0; k < close; k++) {
            if (s[k] == '(') depth++;
            if ((s[k] == ',' && !depth) || k == close - 1) args.push_back({skip_space(s, from), k}), from = k + 1;
            if (s[k] == ')' && depth) depth--;
        }
        const sv operands = s.substr(open, close - open);
        if (live_flags && (contains(operands, "nx::") || contains(operands, "std::") || args.empty())) return 0;
        uint32_t q = r + 1;
        std::string a, b, carry;
        const Set was = mentioned;
        locals_in(a, ln, args[0].first, args[0].second, q, end);
        if (args.size() > 1) locals_in(b, ln, args[1].first, args[1].second, q, end);
        if (args.size() > 2) carry = s.substr(args[2].first, args[2].second - args[2].first);
        std::string sum;
        int count = 0;
        for (int f = 0; f < 5; f++) {
            if (!(live_flags >> f & 1)) continue;
            const std::string v = flag_value(fn, uint8_t(1 << f), a, b, carry);
            if (v.empty() || ++count > 3) return mentioned = was, 0;
            sum += cat(count > 1 ? " " : "", "fl_.", FLAG_NAME[f], " = ", v, ";");
        }
        if (!live_flags) mentioned = was;
        mentioned.flags |= live_flags;
        while (q < end && refs[q].pos < close) q++;
        r = q;
        const bool alone = at_statement(s, start);
        o += alone && count ? sum : alone ? "" : cat("{ ", sum, " }");
        return close + 1;
    }

    std::string write(size_t k) {
        const Line& ln = lines[k];
        const uint32_t first = ln.step, last = lines[k + 1].step, end = lines[k + 1].ref;
        if (ln.restores) return ln.text + loads(EVERYTHING);
        Set after;
        for (uint32_t to : ln.next) after = after | live_in[to];
        std::vector<Set> live_after(last - first);
        for (uint32_t q = last; q-- > first;) live_after[q - first] = after, after = before(ln, steps[q], after);
        std::string o;
        size_t from = 0;
        uint32_t r = ln.ref;
        const sv s = sv(ln.text).substr(0, ln.cut);
        // up to `to`, the flag helpers' statements on the way narrowed
        auto copy = [&](size_t to) {
            uint32_t q = first;
            for (uint32_t h = r; h < end && refs[h].pos < to; h++) {
                if (refs[h].kind != Ref::CONTEXT) continue;
                while (steps[q].stop <= refs[h].pos) q++;
                size_t start = refs[h].pos - 1;
                if (s[start - 1] == '>') start = s.rfind('<', start);
                while (start > 0 && (w(s[start - 1]) || s[start - 1] == ':')) start--;
                const size_t p = start;
                if (!at_statement(s, start) && !at(s, p - 2, ") ") && !(p >= 5 && at(s, p - 5, "else "))) continue;
                locals_in(o, ln, from, start, r, h);
                r = h;
                if (const size_t go = narrow(o, ln, start, r, end, live_after[q - first].flags)) from = go, h = r - 1;
                else from = start;
            }
            locals_in(o, ln, from, to, r, end);
            from = to;
        };
        for (uint32_t q = first; q < last; q++) {
            const Step& st = steps[q];
            if (st.value && (live_after[q - first].regs & st.kills.regs) == 0) {
                const size_t start = q == first ? 0 : steps[q - 1].stop;
                copy(start);
                while (r < end && refs[r].pos < st.stop) r++;
                from = st.stop;
            }
            if (st.kind == Step::PLAIN) continue;
            copy(st.pos);
            const bool alone = at_statement(s, st.pos);
            const std::string sp = stores(st.spill);
            std::string back = st.kind == Step::CALL ? loads(live_after[q - first] - Set{kept_by(text(ln, st)), 0}) : "";
            if (st.kind == Step::TAIL_CALL && st.late.regs) back = " " + stores(st.late), back.pop_back();
            const bool braces = !alone && !(sp.empty() && back.empty());
            if (braces) o += "{ ";
            o += sp;
            copy(st.end);
            o += back;
            if (braces) o += " }";
        }
        copy(s.size());
        if (starts_with(strip(o), "if (") && ends_with(o, ") {  } else {  }")) o = "    ;";  // a ccmp nobody reads
        if (o.empty()) o = "    ;";
        return o.append(ln.text, ln.cut, std::string::npos);
    }
};

}  // namespace

std::vector<std::string> regcache_apply(std::vector<std::string> lines, const Clobbers* clobbers, const Liveness* live,
                                        uint64_t start) {
    return Cache(std::move(lines), clobbers, live, start).run();
}

}  // namespace rc
