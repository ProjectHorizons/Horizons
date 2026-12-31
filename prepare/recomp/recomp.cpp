// ACNHRecomp's recomp/__main__.py, ported: analysis, emission on worker threads (one Emitter each, as the Python's
// forked workers each have their own), table.cpp and report.txt.
#include "recomp.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <tuple>

#include "emitter.h"
#include "parallel.h"
#include "states.h"

namespace rc {

namespace {

constexpr uint64_t FILE_SIZE = HOOKED_BLOCK;
constexpr uint64_t HOT_FILES = 16;  // the hot functions are few: one file for this many ranges
constexpr uint64_t REF_BASE = 0x4000000000ull;  // where --base addresses are measured from

// open_if_changed: writes the file unless it already holds exactly this text
void write_if_changed(const std::string& path, const std::string& text) {
    {
        std::ifstream f(nx::u8_path(path), std::ios::binary);
        if (f) {
            std::ostringstream ss;
            ss << f.rdbuf();
            if (ss.str() == text) return;
        }
    }
    std::string tmp = path + ".part";
    {
        std::ofstream o(nx::u8_path(tmp), std::ios::binary | std::ios::trunc);
        if (!o) throw std::runtime_error("cannot write " + path);
        o << text;
        if (!o.flush()) throw std::runtime_error("cannot write " + path);
    }
    std::error_code ec;
    std::filesystem::rename(nx::u8_path(tmp), nx::u8_path(path), ec);
    if (ec) throw std::runtime_error("cannot write " + path + " (" + ec.message() + ")");
}

std::string cstr_lit(const std::string& s) { return "\"" + replace_all(replace_all(s, "\\", "\\\\"), "\"", "\\\"") + "\""; }

std::string fmt_s(double s) {  // f"{s:.0f}"
    char b[32];
    std::snprintf(b, sizeof b, "%.0f", s);
    return b;
}

}  // namespace

std::map<std::string, std::vector<size_t>> translation_units(const std::vector<uint64_t>& starts, const std::vector<uint64_t>& hot) {
    const std::set<uint64_t> h(hot.begin(), hot.end());
    std::map<std::string, std::vector<size_t>> files;
    for (size_t k = 0; k < starts.size(); k++) {
        const uint64_t i = starts[k] / FILE_SIZE;
        char nm[32];
        if (h.count(starts[k])) std::snprintf(nm, sizeof nm, "hot_%03u.cpp", unsigned(i / HOT_FILES));
        else std::snprintf(nm, sizeof nm, "code_%03u.cpp", unsigned(i));
        files[nm].push_back(k);
    }
    return files;
}

RecompResult recompile(const RecompOptions& opt) {
    auto log = [&](const std::string& s) {
        if (opt.log) opt.log(s);
    };
    auto t = std::chrono::steady_clock::now();
    auto since = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(); };
    const std::string& name = opt.name;
    Module m = load_nso(opt.nso, name);
    Analysis an;
    analyze(m, an, log, opt.jobs);
    {
        char b[160];
        std::snprintf(b, sizeof b, "analysis: %zu functions, %zu jump tables (%.1fs)", an.functions.size(),
                      an.jump_tables.size(), since());
        log(b);
    }
    // The brs whose jump table is not known to be complete: a target it misses is fatal at run time ("call into the
    // middle of a function"). Logged too: a prepared game folder keeps no report.txt.
    std::vector<std::string> notes = {"  " + std::to_string(an.jump_notes.size()) + " br with a jump table not fully known"};
    for (auto& [a, note] : an.jump_notes) {
        const Function* f = an.function_at(a);
        notes.push_back(cat("  ", name, "+", hxu(a).substr(2), " (function ", hxu(f->start).substr(2), "-", hxu(f->end).substr(2), "): ", note));
    }
    for (size_t k = 0; k < notes.size() && k < 200; k++) log(notes[k]);
    Saves saves;
    std::future<Clobbers> changed = std::async(std::launch::async, [&] { return analyze_clobbers(an, &saves); });
    std::filesystem::create_directories(nx::u8_path(opt.out_dir));
    std::set<uint64_t> hooks;
    std::map<uint64_t, std::vector<Rule>> rules;
    std::vector<std::pair<std::string, uint64_t>> named;  // the hooks file's names, for the runtime (table.cpp)
    if (!opt.hooks.empty() || !opt.hooks_text.empty()) {
        std::istringstream text(opt.hooks_text);
        std::ifstream hf;
        if (!opt.hooks.empty()) {
            hf.open(nx::u8_path(opt.hooks));
            if (!hf) throw std::runtime_error("cannot open " + opt.hooks);
        }
        std::istream& in = opt.hooks.empty() ? static_cast<std::istream&>(text) : hf;
        std::istringstream resolved(resolve_names(
            std::string(std::istreambuf_iterator<char>(in), {}), &an,
            [&](uint64_t init, uint64_t set_name) {
                auto ms = harvest_states(m, init, set_name);
                write_if_changed(opt.out_dir + "/states.txt", states_text(ms));
                log(cat("  ", dec(int64_t(ms.size())), " state machines (", fmt_s(since()), "s)"));
                return ms;
            },
            [&] {
                auto vs = harvest_vtables(m);
                write_if_changed(opt.out_dir + "/vtables.txt", vtables_text(vs));
                log(cat("  ", dec(int64_t(vs.size())), " vtables (", fmt_s(since()), "s)"));
                return vs;
            },
            &named));
        std::tie(hooks, rules) = parse_hooks(resolved);
        log("  " + std::to_string(hooks.size()) + " hooks and " + std::to_string(rules.size()) + " frame-rate rules from " +
            (opt.hooks.empty() ? std::string("the game's list") : opt.hooks));
    }
    const Clobbers clobbers = changed.get();
    log("  " + std::to_string(clobbers.size()) + " functions may change callee-saved registers (" + fmt_s(since()) + "s)");
    Liveness live = analyze_liveness(an, clobbers, saves, opt.jobs);
    log("  what calls and returns read is known (" + fmt_s(since()) + "s)");
    std::vector<Function> funcs = an.functions;
    if (!opt.only.empty()) {
        std::set<uint64_t> want(opt.only.begin(), opt.only.end());
        funcs.erase(std::remove_if(funcs.begin(), funcs.end(), [&](const Function& f) { return !want.count(f.start); }), funcs.end());
    }
    Emitter e0(an, name);  // names only (fn)
    std::vector<uint64_t> starts;
    for (auto& f : an.functions) starts.push_back(f.start);
    std::sort(starts.begin(), starts.end());
    std::vector<size_t> hooked;  // the functions in each block
    const std::map<uint64_t, size_t> index = hooked_places(starts, m.text[0] + m.text[1], hooked);
    auto hooked_name = [&](size_t block) { return cat(name, "_hooked_", dec(int64_t(block))); };

    {
        std::string h = cat("#pragma once\n#include <nx/cpu.h>\n\n#undef NXB\n#define NXB (NX_BASE + ",
                            hx(int64_t(opt.base - REF_BASE)), "ull)\n\n");
        // guest memory: at any alignment, of any type
        for (const char* bits : {"8", "16", "32", "64"})
            h += cat("typedef uint", bits, "_t __attribute__((may_alias, aligned(1))) M", bits, ";\n",
                     "typedef int", bits, "_t __attribute__((may_alias, aligned(1))) S", bits, ";\n");
        // At the head of every loop: each round reads memory again, as on the Switch. C++ lets a compiler read a flag that
        // another thread sets only once, or drop the loop that waits for it (main+0x3872a64): it would spin forever, or
        // not wait. Costs no instruction.
        h += "\n#define NX_LOOP __atomic_signal_fence(__ATOMIC_SEQ_CST)\n";
        h += "\n";
        // hidden: read where it is, not through a pointer the linker fills in
        for (size_t b = 0; b < hooked.size(); b++) h += cat("extern __attribute__((visibility(\"hidden\"))) uint8_t ", hooked_name(b), "[];\n");
        h += "bool nx_detour(nx::CPU& c, uint64_t pc);\nvoid nx_hook(nx::CPU& c, uint64_t pc);\n"
             "void nx_hook_entry(nx::CPU& c, uint64_t pc, bool& run);\n\n";
        // An indirect call that mostly goes to one function: a branch the processor predicts instead of a table lookup.
        // An inline function, so that the caller's control flow, which the branch counts go by, stays the same.
        // Guarded: a precompiled header zig kept from another folder is not this file to #pragma once.
        h += "#ifndef NX_LIKELY\n#define NX_LIKELY\n"
             "template <nx::Fn F>\nNX_INLINE void nx_likely(nx::CPU& c, uint64_t likely, uint64_t target) {\n"
             "    if (target == likely) [[likely]] F(c);\n    else nx::call(c, target);\n}\n#endif\n\n";
        if (opt.probe_fstores) h += "void nx_probe_fstore(uint64_t pc, uint64_t a, uint32_t v);\n\n";
        write_if_changed(opt.out_dir + "/funcs.h", h);
    }

    // translation units by address, so a rerun rewrites only the files whose code changed, whatever the number of jobs
    // and even when a function appears, goes or moves its bounds
    std::vector<uint64_t> emitted;
    for (const Function& f : funcs) emitted.push_back(f.start);
    const auto files = translation_units(emitted, opt.hot);
    const std::vector<std::pair<std::string, std::vector<size_t>>> chunks(files.begin(), files.end());
    for (const auto& old : std::filesystem::directory_iterator(nx::u8_path(opt.out_dir))) {
        std::string nm = old.path().filename().string();
        const size_t digits = starts_with(nm, "hot_") ? 4 : 5;
        bool code = (digits == 4 || starts_with(nm, "code_")) && ends_with(nm, ".cpp") && nm.size() > digits + 4;
        for (size_t k = digits; code && k < nm.size() - 4; k++) code = nm[k] >= '0' && nm[k] <= '9';
        code |= nm == "code_variant.cpp";  // an older recompiler's
        std::error_code ec;
        if (code && !files.count(nm)) std::filesystem::remove(old.path(), ec);
    }
    unsigned jobs = threads_of(opt.jobs);
    jobs = std::max<unsigned>(1, std::min<size_t>(jobs, chunks.size()));
    log("  emitting " + std::to_string(funcs.size()) + " functions into " + std::to_string(chunks.size()) + " files with " +
        std::to_string(jobs) + " jobs");

    auto named_function = [&](uint64_t a) { return NamedFunction{e0.fn(a), opt.base - REF_BASE + a}; };
    Exports exports;
    for (const Symbol& s : m.symbols)
        if (!s.imported() && s.bind && index.count(s.value)) exports.emplace(s.name, named_function(s.value));
    std::map<uint64_t, NamedFunction> likely;
    for (const auto& [at, target] : opt.likely)
        if (index.count(target)) likely[at] = named_function(target);
    Exports known = opt.imports;
    known.insert(exports.begin(), exports.end());
    for (const auto* stubs : {&an.plt, &an.plt_local})
        for (const auto& [a, symbol] : *stubs)
            if (const auto f = known.find(symbol); f != known.end()) likely[a + 12] = f->second;  // the stub's br

    std::mutex mx;
    std::atomic<size_t> next{0};
    uint64_t handled = 0;
    std::map<std::string, uint64_t> unhandled;
    std::vector<std::pair<uint64_t, std::string>> auto_rules;
    size_t done = 0;
    std::string error;
    auto worker = [&] {
        try {
            Emitter e(an, name);
            e.hooks = hooks, e.index = index;
            e.comments = opt.comments;
            e.probe_fstores = opt.probe_fstores;
            e.rules = rules;
            e.clobbers = &clobbers;
            e.live = &live;
            e.saves = &saves;
            e.likely = likely;
            for (;;) {
                if (opt.cancel && opt.cancel->load()) return;
                size_t c = next++;
                if (c >= chunks.size()) return;
                const auto& [file, members] = chunks[c];
                e.handled = 0, e.unhandled.clear(), e.auto_rules.clear();
                std::vector<std::string> code;
                for (size_t k : members) code.push_back(e.function(funcs[k]));
                const std::string text = join(code, "\n\n");
                // the frame-rate rules' helpers in the few files that use them: a change there leaves the others' objects
                const char* fps = text.find("nx::fps::") != std::string::npos ? "#include <nx/fps.h>\n" : "";
                write_if_changed(opt.out_dir + "/" + file, cat("#include \"funcs.h\"\n", fps, "\n", text, "\n"));
                std::lock_guard<std::mutex> l(mx);
                handled += e.handled;
                for (auto& [k, v] : e.unhandled) unhandled[k] += v;
                auto_rules.insert(auto_rules.end(), e.auto_rules.begin(), e.auto_rules.end());
                size_t count = members.size();
                done += count;
                if (done / 8000 != (done - count) / 8000)
                    log("  emitted " + std::to_string(done) + "/" + std::to_string(funcs.size()) + " functions (" + fmt_s(since()) + "s)");
                if (opt.progress) opt.progress(done, funcs.size());
            }
        } catch (const std::exception& ex) {
            std::lock_guard<std::mutex> l(mx);
            if (error.empty()) error = ex.what();
            next = chunks.size();
        }
    };
    std::vector<std::thread> pool;
    for (unsigned k = 0; k < jobs; k++) pool.emplace_back(worker);
    for (auto& th : pool) th.join();
    if (!error.empty()) throw std::runtime_error(error);
    if (opt.cancel && opt.cancel->load()) throw std::runtime_error("cancelled");
    if (!rules.empty()) {  // the rules the function-level and counter kinds made, to review (tools/setup_acnh.py)
        std::sort(auto_rules.begin(), auto_rules.end());
        std::string o = "# The frame-rate rules the hooks file's angle_chase, step_chase and counter lines made\n";
        for (auto& [a, ln] : auto_rules) o += ln + "\n";
        write_if_changed(opt.out_dir + "/auto_rules.txt", o);
    }

    // table.cpp
    {
        std::string o = "#include \"funcs.h\"\n#include <nx/module.h>\n\n";
        for (uint64_t a : starts) o += cat("void ", e0.fn(a), "(nx::CPU& c);\n");
        o += "\nstatic const nx::FuncEntry funcs[] = {\n";
        for (uint64_t a : starts) o += cat("    {", hxu(a), ", ", e0.fn(a), "},\n");
        o += "};\n\n";
        std::vector<std::string> blocks;
        for (size_t b = 0; b < hooked.size(); b++) {
            o += cat("uint8_t ", hooked_name(b), "[", dec(int64_t(std::max<size_t>(1, hooked[b]))), "];\n");
            blocks.push_back(hooked_name(b));
        }
        o += cat("static uint8_t* const hooked[] = {", join(blocks, ", "), "};\n\n");
        o += "static const nx::Reloc relocs[] = {\n";
        for (const Reloc& r : m.relocs) o += cat("    {", hxu(r.offset), ", ", dec(r.type), ", ", dec(r.sym), ", ", dec(r.addend), "ll},\n");
        o += "};\n\n";
        o += "static const nx::Symbol symbols[] = {\n";
        for (const Symbol& s : m.symbols)
            o += cat("    {", cstr_lit(s.name), ", ", hxu(s.value), ", ", dec(int64_t(s.size)), ", ", dec(s.type), ", ", dec(s.bind), ", ",
                     dec(s.imported() ? 1 : 0), "},\n");
        o += "};\n\n";
        std::vector<std::string> ia, fa;
        for (uint64_t a : m.init_array) ia.push_back(hxu(a));
        ia.push_back("0x0");
        for (uint64_t a : m.fini_array) fa.push_back(hxu(a));
        fa.push_back("0x0");
        o += cat("static const uint64_t init_array[] = {", join(ia, ", "), "};\n");
        o += cat("static const uint64_t fini_array[] = {", join(fa, ", "), "};\n\n");
        if (!named.empty()) {
            o += "static const nx::NamedOffset names[] = {\n";
            for (auto& [n, a] : named) o += cat("    {", cstr_lit(n), ", ", hxu(a), "},\n");
            o += "};\n\n";
        }
        o += cat("extern const nx::ModuleInfo nx_module_", name, " = {\n");
        o += cat("    ", cstr_lit(name), ", NX_BASE + ", hx(int64_t(opt.base - REF_BASE)), "ull,\n");
        o += cat("    ", hxu(m.text[0]), ", ", hxu(m.text[1]), ", ", hxu(m.ro[0]), ", ", hxu(m.ro[1]), ", ", hxu(m.data[0]), ", ",
                 hxu(m.data[1]), ", ", hxu(m.bss[0]), ", ", hxu(m.bss[1]), ",\n");
        o += cat("    funcs, ", dec(int64_t(starts.size())), ",\n");
        o += cat("    relocs, ", dec(int64_t(m.relocs.size())), ",\n");
        o += cat("    symbols, ", dec(int64_t(m.symbols.size())), ",\n");
        o += cat("    init_array, ", dec(int64_t(m.init_array.size())), ", fini_array, ", dec(int64_t(m.fini_array.size())), ",\n");
        o += cat("    hooked, ", dec(int64_t(HOOKED_BLOCK)), ",\n");
        o += named.empty() ? "    nullptr, 0,\n" : cat("    names, ", dec(int64_t(named.size())), ",\n");
        o += "};\n";
        write_if_changed(opt.out_dir + "/table.cpp", o);
    }

    uint64_t total_unhandled = 0;
    for (auto& [k, v] : unhandled) total_unhandled += v;
    // most_common(): by count, the first seen first among equals (here: by name; the report is not compiled)
    std::vector<std::pair<std::string, uint64_t>> mc(unhandled.begin(), unhandled.end());
    std::stable_sort(mc.begin(), mc.end(), [](auto& a, auto& b) { return a.second > b.second; });
    {
        std::string r = cat("functions ", std::to_string(funcs.size()), ", handled ", std::to_string(handled), ", unhandled ",
                            std::to_string(total_unhandled), "\n");
        r += cat("jump tables ", std::to_string(an.jump_tables.size()), ", unresolved br (indirect tail calls) ",
                 std::to_string(an.unresolved_br.size()), "\n", join(notes, "\n"), "\n\n");
        for (auto& [mn, n] : mc) {
            char b[64];
            std::snprintf(b, sizeof b, "%8llu ", (unsigned long long)n);
            r += b + mn + "\n";
        }
        std::ofstream(nx::u8_path(opt.out_dir + "/report.txt"), std::ios::binary | std::ios::trunc) << r;
    }
    log("done: " + std::to_string(chunks.size()) + " files, handled " + std::to_string(handled) + ", unhandled " +
        std::to_string(total_unhandled) + " (" + fmt_s(since()) + "s)");
    for (size_t k = 0; k < mc.size() && k < 30; k++) {
        char b[64];
        std::snprintf(b, sizeof b, "  %7llu ", (unsigned long long)mc[k].second);
        log(b + mc[k].first);
    }
    return {funcs.size(), chunks.size(), handled, total_unhandled, std::move(exports)};
}

}  // namespace rc
