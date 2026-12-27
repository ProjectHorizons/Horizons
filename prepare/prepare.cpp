// prepare.h: the stages, on a worker thread, Shaders and Packs beside Recompile and Compile (lane_of()). Each stage
// writes its files as <name>.part and renames them once whole, and .import/complete goes before a stage replaces or
// deletes anything a finished folder holds (uncomplete()), so a preparation cut short (cancelled, a crash, a full disk,
// a rename refused) leaves nothing that is taken for complete; run again on the same folder, it keeps what is right and
// does the rest.
#include "prepare.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>

#include "acnh_data.h"
#include "archive.h"
#include "gamelib.h"
#include "io_util.h"
#include "nso.h"
#include "recomp.h"
#include "romfs_pak.h"
#include "spirv_pak.h"

#ifdef _WIN32
#include <share.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace prep {

namespace fs = std::filesystem;
using nx::prepare::detail::str;
using nx::prepare::detail::u8;
namespace np = nx::prepare;

namespace {

const char* kTitle = "01006F8002326000";  // Animal Crossing: New Horizons (the application)

// The recompiler's version (prepare/recomp/SOURCE, by CMake): gen/recomp_source.txt, which
// tools/setup_acnh.py checks before it takes generated code from a game folder.
const char* kRecompSource = NX_RECOMP_SOURCE;

// The share of the whole each stage takes, as long as it lasts on a desktop: ACNH's recompile 25 s, one platform's files
// 310 s with 16 jobs. Shaders and Packs run beside them and add nothing of their own.
constexpr double kWeight[] = {0, 0.01, 0.01, 0.05, 0.01, 0.01, 0.90, 0.01, 0};
constexpr double kUnpackWeight = 0.1;  // Check's, when it unpacks a game package

constexpr unsigned kUnpackThreads = 8;  // 1 GB of 10,000 files: 13 s with one, 6.0 with 4, 5.4 with 8, 4.9 with 16

// Below this budget (gl::memory_budget()) the lanes' stages run one after another, in their order: the shader tool takes
// up to 660 MB beside ACNH's recompile (690 MB) or the first files of the compile (1700 MB).
constexpr uint64_t kBesideMb = 2500;

constexpr int kStages = int(Stage::Done) + 1;

// The stages run in two lanes, side by side: the game's code (Recompile, Compile), and what needs none of it (Shaders,
// Packs) and takes the cores and the disk the code leaves idle. Check and ExeFS come before both, Finish after.
int lane_of(Stage s) { return s == Stage::Shaders || s == Stage::Packs; }

struct Job {
    std::mutex m;
    std::thread th;
    std::atomic<bool> cancel{false};  // what the stages and their child processes poll
    bool cancelled = false;           // by the player, not by a lane that failed stopping the other
    Status st;                        // st.log: the lines not yet taken by status()
    Stage running[2] = {Stage::Idle, Stage::Idle};  // each lane's stage
    double fraction[kStages] = {};
    double weight[kStages] = {};      // kWeight, for the stages this preparation has
    std::string item[kStages];
    std::vector<LogLine> held[kStages];  // the lines of the stages after the one shown

    // The rest with m held.
    void enter(Stage s, const std::string& what) {
        leave(s);
        running[lane_of(s)] = s, item[int(s)] = what;
        held[int(s)].push_back(LogLine{s, ""});
        show();
    }
    void leave(Stage s) {  // the end of its lane's current stage
        Stage& r = running[lane_of(s)];
        fraction[int(r)] = 1;
        r = Stage::Idle;
    }
    // The stage shown is the first that has not ended: those before it are done, and it never goes back. The log reads
    // in the order of the stages: the lines of a later one wait for its turn.
    void show() {
        const Stage a = std::min(running[0], running[1]), s = a == Stage::Idle ? std::max(running[0], running[1]) : a;
        if (s == Stage::Idle) return;
        st.stage = st.first_open = s, st.fraction = fraction[int(s)], st.item = item[int(s)];
        double done = 0, whole = 0;
        for (int k = 0; k < kStages; k++) {
            whole += weight[k], done += weight[k] * (k < int(s) ? 1 : fraction[k]);
        }
        st.overall = std::min(1.0, done / whole);
        say(s);
    }
    void say(Stage last) {
        for (int k = 0; k <= int(last); k++) {
            st.log.insert(st.log.end(), held[k].begin(), held[k].end());
            held[k].clear();
        }
        if (st.log.size() > 2000) st.log.erase(st.log.begin(), st.log.begin() + long(st.log.size() - 2000));
    }
};
Job& job() {
    static Job j;
    return j;
}

// The stage this thread works for: where its progress and its log lines go.
thread_local Stage t_stage = Stage::Idle;

// The error of a stage, or a refusal: thrown, caught at the top of the worker.
struct Failure {
    int rc;
    std::string what;
};
[[noreturn]] void refuse(const std::string& what) { throw Failure{2, what}; }
[[noreturn]] void fail(const std::string& what) { throw Failure{1, what}; }

// ---- files ------------------------------------------------------------------------------------------------------

// A relative path as the folder's indexes write it: UTF-8, '/' separated.
std::string generic(const fs::path& p) {
    const std::u8string g = p.generic_u8string();
    return std::string(reinterpret_cast<const char*>(g.data()), g.size());
}

// Whether the file starts like a spirv.pak ("SPK1") with at least one shader in it.
bool is_spirv_pak(const fs::path& p) {
    FILE* f = np::detail::open_file(p, "rb");
    if (!f) return false;
    uint8_t h[8];
    const bool ok = std::fread(h, 1, 8, f) == 8 && std::memcmp(h, "SPK1", 4) == 0 && np::detail::rd32(h + 4) > 1;
    std::fclose(f);
    return ok;
}

bool present(const fs::path& p) {  // also a link that leads nowhere
    std::error_code ec;
    return fs::exists(fs::symlink_status(p, ec));
}

bool same_file(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return fs::exists(a, ec) && fs::exists(b, ec) && fs::equivalent(a, b, ec) && !ec;
}

// Whether `p` is `dir` or inside it (both made absolute and normal first).
bool within(const fs::path& p, const fs::path& dir) {
    std::error_code ec;
    const fs::path a = fs::weakly_canonical(fs::absolute(p, ec), ec), d = fs::weakly_canonical(fs::absolute(dir, ec), ec);
    auto ai = a.begin(), di = d.begin();
    for (; di != d.end(); ++di, ++ai) {
        if (di->empty()) continue;  // the trailing "" of a path ending in a separator
        if (ai == a.end() || *ai != *di) return false;
    }
    return true;
}

void write_text_atomic(const fs::path& p, const std::string& text) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    const fs::path part = p.u8string() + u8".part";
    {
        std::ofstream f(part, std::ios::binary | std::ios::trunc);
        f << text;
        if (!f.flush()) fail("cannot write " + str(part));
    }
    fs::rename(part, p, ec);
    if (ec) fail("cannot write " + str(p) + ": " + ec.message());
}

void write_bytes_atomic(const fs::path& p, const std::vector<uint8_t>& b) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    const fs::path part = p.u8string() + u8".part";
    FILE* f = np::detail::open_file(part, "wb");
    if (!f) fail("cannot write " + str(part));
    const bool ok = std::fwrite(b.data(), 1, b.size(), f) == b.size();
    if (std::fclose(f) != 0 || !ok) {
        fs::remove(part, ec);
        fail("cannot write " + str(part) + " (the disk full?)");
    }
    fs::rename(part, p, ec);
    if (ec) fail("cannot write " + str(p) + ": " + ec.message());
}

// The game folder kept to one preparation at a time, whatever process it is in: two would write the same gen/ and the same
// objects, and one's cache could take in the other's half-written file. Free again when the process ends, however it does.
class FolderLock {
public:
    // False when another one holds it. A file system without locks: true.
    bool take(const fs::path& file) {
        if (held()) return true;
        std::error_code ec;
        fs::create_directories(file.parent_path(), ec);
#ifdef _WIN32
        file_ = _wfsopen(file.c_str(), L"wN", _SH_DENYRW);  // N: not inherited by the tools started
        return file_ || errno != EACCES;
#else
        fd_ = open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        return fd_ < 0 || flock(fd_, LOCK_EX | LOCK_NB) == 0 || errno != EWOULDBLOCK;
#endif
    }
    FolderLock() = default;
    FolderLock(const FolderLock&) = delete;
#ifdef _WIN32
    ~FolderLock() { if (file_) std::fclose(file_); }

private:
    bool held() const { return file_; }
    FILE* file_ = nullptr;
#else
    ~FolderLock() { if (fd_ >= 0) close(fd_); }

private:
    bool held() const { return fd_ >= 0; }
    int fd_ = -1;
#endif
};

// The mark of a folder the preparation made in the game folder and replaces, empties and deletes as it goes (gen/,
// spirv/). It touches no such folder it did not make: in place, the folder of an extraction may be tools/setup_acnh.py's
// data folder, whose gen/ is a developer's NX_GEN_DIR and whose spirv/ its shaders.
const char* const kOwnMark = ".projecthorizons_prepare";
void mark_own(const fs::path& dir) {
    std::error_code ec;
    if (!fs::exists(dir / kOwnMark, ec))
        write_text_atomic(dir / kOwnMark, "made by Project Horizons' preparation (prepare/), which deletes or replaces what is in it\n");
}

// A file copied as <to>.part, then renamed; `tick` after each MiB.
void copy_file_atomic(const fs::path& from, const fs::path& to, const std::atomic<bool>& cancel,
                      const std::function<void(uint64_t)>& tick = {}) {
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    const fs::path part = to.u8string() + u8".part";
    FILE* in = np::detail::open_file(from, "rb");
    if (!in) fail("cannot read " + str(from));
    FILE* out = np::detail::open_file(part, "wb");
    if (!out) {
        std::fclose(in);
        fail("cannot write " + str(part));
    }
    std::vector<char> buf(1 << 20);
    bool ok = true;
    for (;;) {
        if (cancel) {
            ok = false;
            break;
        }
        size_t n = std::fread(buf.data(), 1, buf.size(), in);
        if (n == 0) {
            ok = !std::ferror(in);
            break;
        }
        if (std::fwrite(buf.data(), 1, n, out) != n) {
            ok = false;
            break;
        }
        if (tick) tick(n);
    }
    std::fclose(in);
    if (std::fclose(out) != 0) ok = false;
    if (!ok) {
        fs::remove(part, ec);
        if (cancel) throw Failure{4, "cancelled"};
        fail("cannot copy " + str(from) + " to " + str(to) + " (the disk full?)");
    }
    fs::rename(part, to, ec);
    if (ec) fail("cannot write " + str(to) + ": " + ec.message());
}

std::string read_text(const fs::path& p, size_t max = 1 << 20) {
    std::ifstream f(p, std::ios::binary);
    std::string s;
    if (!f) return s;
    s.resize(max);
    f.read(s.data(), std::streamsize(max));
    s.resize(size_t(f.gcount()));
    return s;
}

std::string tail_of(const fs::path& p, size_t max) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f) return "";
    const auto size = uint64_t(f.tellg());
    const uint64_t from = size > max ? size - max : 0;
    f.seekg(std::streamoff(from));
    std::string s(size_t(size - from), '\0');
    f.read(s.data(), std::streamsize(s.size()));
    return s;
}

// The last non-empty line of a log (the shader tool's progress).
std::string last_line(const fs::path& p) {
    std::string t = tail_of(p, 400);
    while (!t.empty() && (t.back() == '\n' || t.back() == '\r' || t.back() == ' ')) t.pop_back();
    const size_t nl = t.find_last_of("\r\n");
    return nl == std::string::npos ? t : t.substr(nl + 1);
}

// The build id game.ini gives, "" when there is none: read before it is written again, it is the main of the folder's
// last preparation, which libraries from before build.txt were built from.
std::string folder_build_id(const fs::path& out) {
    std::istringstream in(read_text(out / "game.ini", 64 << 10));
    std::string id;
    for (std::string ln; std::getline(in, ln);)
        if (ln.rfind("build_id = ", 0) == 0) {
            id = ln.substr(11);
            while (!id.empty() && (id.back() == '\r' || id.back() == ' ')) id.pop_back();
        }
    return id == "unknown" ? "" : id;
}

// Files and bytes under a folder (game packages left out, as the probe and the pack do).
struct Tree {
    std::vector<std::pair<fs::path, uint64_t>> files;  // relative path, size
    uint64_t bytes = 0;
};
Tree tree_of(const fs::path& dir) {
    Tree t;
    std::error_code ec;
    fs::recursive_directory_iterator it(dir, fs::directory_options::none, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (np::is_game_package(str(it->path().filename()))) {
            if (it->is_directory(e2)) it.disable_recursion_pending();
            continue;
        }
        if (it->is_directory(e2)) {
            if (it->is_symlink(e2)) it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(e2)) continue;
        const uint64_t size = it->file_size(e2);
        t.files.push_back({it->path().lexically_relative(dir), size});
        t.bytes += size;
    }
    if (ec) fail("cannot read " + str(dir) + ": " + ec.message());
    std::sort(t.files.begin(), t.files.end());
    return t;
}

// ---- ACNH's data ------------------------------------------------------------------------------------------------

// The hooks of main for this build id ("" when it is not 3.0.3's), and the hooks file's name in Project Horizons (acnh/...).
void hooks_for(const std::string& build_id, std::string& text, std::string& repo_path) {
    std::istringstream in(rc::acnh_data().at("versions.txt"));
    std::string ln;
    while (std::getline(in, ln)) {
        if (ln.empty() || ln[0] == '#') continue;
        std::istringstream ls(ln);
        std::string id, version, hooks;
        ls >> id >> version >> hooks;
        if (id != build_id || hooks.empty() || hooks == "-") continue;
        std::string file = hooks.substr(hooks.rfind('/') + 1);
        auto it = rc::acnh_data().find(file);
        if (it == rc::acnh_data().end()) return;
        text = it->second, repo_path = hooks;
        return;
    }
}

// ---- the worker -------------------------------------------------------------------------------------------------

class Runner {
public:
    explicit Runner(const Options& o) : o_(o), cancel_(job().cancel) {}

    void run() {
        check();
        exefs();
        const bool built = !fs::exists(gen_ / "main" / "table.cpp") && chosen_libraries_built();
        if (built) {
            log("every platform chosen has its library built from this main for this version of Project Horizons: kept");
        } else if (skip_recompile_) {
            log("recompile skipped (NX_PREPARE_SKIP_RECOMP): " +
                std::string(fs::exists(gen_ / "main" / "table.cpp") ? "the code in gen/ is built as it is"
                                                                     : "no code in gen/, no library is built"));
        }
        const bool recompile = !built && !skip_recompile_;
        const uint64_t memory = gl::memory_budget();
        const bool beside = !memory || memory >= kBesideMb;
        if (recompile) stage(Stage::Recompile, "main");
        const Stage code = t_stage;
        if (beside) stage(Stage::Shaders);  // entered here, before the other lane can be past it
        const auto files = [&] {
            lane(Stage::Shaders, [&] {
                if (!beside) stage(Stage::Shaders);
                shaders();
                packs();
            });
        };
        std::thread t;
        if (beside) t = std::thread(files);
        lane(code, [&] {
            if (!recompile) return;
            if (int rc = recompile_all()) throw Failure{rc, err_};
        });
        if (!beside) files();
        lane(code, [&] {
            if (built || !fs::exists(gen_ / "main" / "table.cpp")) return;
            if (int rc = compile_all()) throw Failure{rc, err_};
        });
        if (t.joinable()) t.join();
        if (failed_.rc) {
            t_stage = failed_at_;
            throw failed_;
        }
        finish();
    }

private:
    // Runs a lane's stages, on this thread, from `s` on. The first lane that fails gives the preparation's error, and
    // stops the other.
    void lane(Stage s, const std::function<void()>& stages) {
        t_stage = s;
        Failure e{0, ""};
        try {
            stages();
        } catch (const Failure& f) {
            e = f;
        } catch (const std::exception& x) {
            e = Failure{1, x.what()};
        }
        std::lock_guard<std::mutex> l(job().m);
        if (e.rc) {
            if (!failed_.rc) failed_ = e, failed_at_ = t_stage;
            cancel_ = true;
            return;
        }
        if (cancel_) return;  // the stage shown stays the one that failed, or was stopped
        job().leave(t_stage);
        job().show();
    }

    // ---- status ----
    void stage(Stage s, const std::string& item = "") {
        if (cancel_) throw Failure{4, "cancelled"};
        t_stage = s;
        std::lock_guard<std::mutex> l(job().m);
        job().enter(s, item);
    }
    // `s`: given by a callback that a stage's worker threads call.
    static void progress(double f, const std::string& item = "", Stage s = t_stage) {
        std::lock_guard<std::mutex> l(job().m);
        double& at = job().fraction[int(s)];
        at = std::max(at, std::min(f, 1.0));  // the threads of a stage tell it out of order
        if (!item.empty()) job().item[int(s)] = item;
        job().show();
    }
    static void log(const std::string& text, Stage s = t_stage) {
        std::lock_guard<std::mutex> l(job().m);
        job().held[int(s)].push_back(LogLine{s, text});
        job().show();
    }

    // Whether a folder holds only what the game keeps for the player, none of which the preparation touches: the
    // settings changed or the saves put back before the game was prepared (RecompLauncher does both).
    static bool only_the_players(const fs::path& folder) {
        std::error_code ec;
        fs::directory_iterator it(folder, ec), end;
        for (; !ec && it != end; it.increment(ec)) {
            std::error_code e2;
            const std::string n = str(it->path().filename());
            const fs::file_status st = it->symlink_status(e2);
            const bool file = n == "config.ini" || n == "users.txt" || n == "nx.log" || n == "nx.log.prev" ||
                              n == "nx_play.log" || n == "nx_play.log.prev" ||
                              n == ".DS_Store" || n == "desktop.ini";  // what Finder and Explorer leave in a folder
            if (e2 || !(n == "user" ? fs::is_directory(st) : file && fs::is_regular_file(st))) return false;
        }
        return !ec;
    }

    // The game folder: --out, else (in place) the one holding the probe's RomFS; empty when neither says which.
    fs::path game_folder() const {
        std::error_code ec;
        fs::path out = u8(o_.out);
        if (out.empty()) {
            if (!o_.in_place || r_.romfs.path.empty()) return {};
            out = fs::absolute(u8(r_.romfs.path), ec).parent_path();
            if (str(out.filename()) == "extract") out = out.parent_path();
        }
        return fs::weakly_canonical(fs::absolute(out, ec), ec);
    }

    void lock_folder(const fs::path& folder) {
        if (!lock_.take(folder / ".import" / "lock"))
            refuse("another preparation is running in " + str(folder) + ": wait until it ends, or stop it first");
    }

    // ---- Check ----
    void check() {
        stage(Stage::Check, "inputs");
        skip_recompile_ = o_.skip_recompile;
        if (const char* e = std::getenv("NX_PREPARE_SKIP_RECOMP"); e && e[0] == '1') skip_recompile_ = true;
        np::ProbeOptions po = o_.probe;
        po.dlc = o_.dlc;
        po.dlc_index = o_.dlc_index;
        r_ = np::probe(o_.inputs, po);
        if (std::error_code e; fs::exists(game_folder() / ".import", e)) lock_folder(game_folder());
        // Before the probe's errors are looked at: what it misses may be what a swap cut short left renamed.
        if (r_.layout != np::Layout::Archive && recover_add_ons(game_folder())) r_ = np::probe(o_.inputs, po);
        if (r_.layout == np::Layout::Archive && r_.ok) unpack_archive(po);
        {
            std::lock_guard<std::mutex> l(job().m);
            job().st.messages = r_.messages;
        }
        std::string errors;
        for (const np::Message& m : r_.messages) {
            const char* tag = m.severity == np::Severity::Error ? "error: " : m.severity == np::Severity::Warning ? "warning: " : "";
            log(tag + m.text);
            if (m.severity == np::Severity::Error) errors += (errors.empty() ? "" : "\n") + m.text;
        }
        if (!r_.ok) refuse(errors.empty() ? "the game's files cannot be prepared" : errors);
        build_id_ = r_.build_id, version_ = r_.version;
        {
            std::lock_guard<std::mutex> l(job().m);
            job().st.build_id = build_id_, job().st.version = version_;
        }

        // The game folder, and whether the RomFS is used where it is.
        std::error_code ec;
        const fs::path romfs = u8(r_.romfs.path);
        romfs_pak_ = fs::is_regular_file(romfs, ec);  // a game folder prepared before: its romfs.pak
        out_ = game_folder();
        if (out_.empty()) refuse("no game folder given: choose where the game folder goes");
        {
            std::lock_guard<std::mutex> l(job().m);
            job().st.out = str(out_);
        }
        gen_ = out_ / "gen";
        // What the folder held before: the last preparation's main (game.ini), and whether that one ended.
        previous_build_ = folder_build_id(out_);
        complete_before_ = fs::exists(out_ / ".import" / "complete", ec);
        const bool here = same_file(romfs, out_ / "romfs") || same_file(romfs, out_ / "extract" / "romfs") ||
                          same_file(romfs, out_ / "romfs.pak");
        if (o_.in_place && !here)
            refuse("in place, the RomFS (" + r_.romfs.path + ") must be the game folder's romfs/ (or extract/romfs/): " +
                   "it is not in " + str(out_) +
                   (str(romfs.filename()) != "romfs" && str(romfs.parent_path()) == str(out_)
                        ? " (rename its folder to romfs)" : "") +
                   ". Prepare the game folder somewhere else instead: the RomFS is then packed into its romfs.pak");
        if (here && !o_.in_place) log("the RomFS is in the game folder already: used where it is (in place)");
        in_place_ = here;
        if (romfs_pak_ && !here)
            refuse(r_.romfs.path + " is the romfs.pak of another game folder: pick the extracted RomFS folder instead");
        // the folder's own romfs.pak as the RomFS: only one packed for this main (a change of version cut short leaves
        // the new ExeFS beside the old romfs.pak)
        if (romfs_pak_) {
            const std::string id = made_for("romfs.pak");
            if (id != build_id_)
                refuse(str(out_ / "romfs.pak") + " was packed from the RomFS of " +
                       (id.empty() ? std::string("a preparation that did not end")
                                   : "another version of the game (" + id + ")") +
                       ", not of " + (version_.empty() ? build_id_ : version_) +
                       ": pick the extracted RomFS folder of this version to prepare the game folder");
            // a folder from before the record (made_for fell back to game.ini): recorded now, so a later stage cut
            // short (an add-on added, uncomplete) doesn't leave it refused as "a preparation that did not end"
            std::error_code rec;
            if (id == build_id_ && !fs::exists(out_ / ".import" / "romfs.pak.build_id", rec)) made("romfs.pak");
        }
        if (!romfs_pak_ && !here && within(out_, romfs))
            refuse("the game folder " + str(out_) + " cannot be inside the RomFS (" + r_.romfs.path + ")");
        if (!r_.exefs.empty() && same_file(out_, u8(r_.exefs)))
            refuse("the game folder cannot be the ExeFS folder itself (" + r_.exefs + "): choose another folder");
        if (fs::exists(out_, ec) && !fs::is_directory(out_, ec)) refuse(str(out_) + " is a file, not a folder");
        if (fs::is_directory(out_, ec) && !here && !fs::is_empty(out_, ec) && !fs::exists(out_ / "game.ini", ec) &&
            !fs::exists(out_ / ".import", ec) && !fs::exists(out_ / "exefs", ec) && !only_the_players(out_))
            refuse(str(out_) + " holds other things: choose an empty folder for the game (or one prepared before)");
        // gen/ and spirv/ are rewritten and deleted by the stages: only those the preparation made (in place too)
        for (const char* d : {"gen", "spirv"})
            if (fs::exists(out_ / d, ec) && !made_here(out_ / d))
                refuse(str(out_ / d) + " was not made by Project Horizons's preparation, which would overwrite and delete " +
                       "it (a folder of tools/setup_acnh.py?): move it out of " + str(out_) +
                       ", or prepare the game folder somewhere else");
        fs::create_directories(out_, ec);
        if (ec) refuse("cannot make the game folder " + str(out_) + ": " + ec.message());
        lock_folder(out_);

        // The platforms, the tools, the space.
        targets_ = o_.platforms;
        if (targets_.empty() && !gl::host_target().empty()) targets_.push_back(gl::host_target());
        if (targets_.empty()) refuse("no platform to build the game's code for: choose one (" + all_targets() + ")");
        for (const auto& t : targets_)
            if (!gl::find_target(t)) refuse("no such platform: " + t + " (" + all_targets() + ")");
        log("platforms: " + join(targets_));
        bool compile = !chosen_libraries_built() || fs::exists(gen_ / "main" / "table.cpp");
        if (skip_recompile_ && !fs::exists(gen_ / "main" / "table.cpp")) compile = false;
        if (compile) {
            if (o_.zig.empty()) refuse("the toolchain (zig) that compiles the game's code is missing");
            if (std::string why = gl::check_toolchain(o_.zig, o_.zig_lib); !why.empty()) refuse(why);
        } else {
            std::lock_guard<std::mutex> l(job().m);
            job().weight[int(Stage::Recompile)] = job().weight[int(Stage::Compile)] = 0;
        }
        // The shaders depend on the RomFS and on main (the tool extracts from analysis/main.bin too): kept only when
        // converted for this main, and with the program lists the pipeline builder reads (a folder converted before
        // the tool wrote them is converted again).
        const bool converted = (fs::exists(out_ / "spirv" / "summary.txt", ec) || is_spirv_pak(out_ / "spirv.pak")) &&
                               fs::exists(out_ / "spirv" / "programs.tsv", ec) &&
                               fs::exists(out_ / "spirv" / "compute.tsv", ec);
        const std::string shaders_for = converted ? made_for("shaders") : "";
        shaders_done_ = converted && shaders_for == build_id_;
        if (!shaders_done_) {
            if (o_.shader_tool.empty() || !fs::is_regular_file(u8(o_.shader_tool), ec))
                refuse("the shader tool (spirv_harness) is missing" +
                       (o_.shader_tool.empty() ? std::string() : ": " + o_.shader_tool));
            if (romfs_pak_)
                refuse("the shaders are converted from the extracted RomFS: pick its folder (this game folder has "
                       "only romfs.pak, and no shaders converted for this version)");
        }
        if (converted && !shaders_done_)
            log("the shaders were converted for " +
                (shaders_for.empty() ? std::string("a preparation that did not end")
                                     : "another version of the game (" + shaders_for + ")") +
                ": converted again");
        const uint64_t need = space_needed(r_, targets_.size(), in_place_, !shaders_done_, compile).need;
        fs::remove(out_ / "romfs.pak.part", ec);  // 10 GB, when a preparation was killed
        uint64_t have_already = 0;
        if (fs::is_regular_file(out_ / "romfs.pak", ec)) have_already += fs::file_size(out_ / "romfs.pak", ec);
        const fs::space_info sp = fs::space(out_, ec);
        if (!ec && sp.available != uintmax_t(-1) && sp.available + have_already < need)
            refuse("not enough free space for the game folder: " + np::detail::human_size(need) + " needed, " +
                   np::detail::human_size(sp.available) + " free on " + str(out_));

        // Whether the folder stays complete (it does while only libraries are added; a stage that replaces what it
        // holds removes the mark first, uncomplete(); a folder taking another version's files is not complete until
        // it is done).
        if (complete_before_ && previous_build_ != build_id_) {
            fs::remove(out_ / ".import" / "complete", ec);
            log("the game folder held another version of the game (" + previous_build_ + "): prepared again");
        }
        progress(1);
    }

    // An NX or NUP file picked (or NSP and XCI files, decrypted with the player's keys): unpacked into the game
    // folder's extract/ (exefs/, romfs/, aoc/<index>/), then that folder is the input, its RomFS used in place (no
    // romfs.pak beside a second copy). Unpacked again only when the files are not the ones extract/.from_archive
    // names.
    void unpack_archive(const np::ProbeOptions& po) {
        if (o_.out.empty())
            refuse("NX, NUP, NSP and XCI files are unpacked into the game folder: choose where the game folder goes");
        std::error_code ec;
        const fs::path out = game_folder(), dest = out / "extract", mark = dest / ".from_archive";
        const fs::path src = fs::absolute(u8(r_.archive), ec);
        std::string id;
        for (const std::string& f : r_.archive_files) {
            const fs::path p = fs::absolute(u8(f), ec);
            // libc++ counts file times in __int128, which std::to_string has no overload for.
            const long long mtime = fs::last_write_time(p, ec).time_since_epoch().count();
            id += str(p) + "\n" + std::to_string(fs::file_size(p, ec)) + "\n" + std::to_string(mtime) + "\n";
        }
        if (read_text(mark, 1 << 20) == id) {
            log("unpacked from " + str(src) + " before: kept");
        } else {
            if (fs::exists(dest, ec) && !fs::exists(mark, ec))
                refuse(str(dest) + " holds files that were not unpacked from game files: move it out of " +
                       str(out) + ", or prepare the game folder somewhere else");
            if (fs::is_directory(out, ec) && !fs::is_empty(out, ec) && !fs::exists(out / "game.ini", ec) &&
                !fs::exists(out / ".import", ec) && !fs::exists(dest, ec) && !only_the_players(out))
                refuse(str(out) + " holds other things: choose an empty folder for the game (or one prepared before)");
            std::string err;
            std::unique_ptr<np::Archive> a = np::open_archive(r_.archive_files, po.prod_keys, po.title_keys, err);
            if (!a) refuse(r_.archive + ": " + err);
            struct Job {
                const np::ArchiveFile* f;
                fs::path to;
            };
            std::vector<Job> jobs;
            uint64_t total = 0;
            for (const np::ArchiveFile& f : a->exefs) jobs.push_back({&f, dest / "exefs" / u8(f.path)});
            for (const np::ArchiveFile& f : a->romfs) jobs.push_back({&f, dest / "romfs" / u8(f.path)});
            for (const np::ArchiveAddon& ad : a->addons) {
                // the index the probe gave it: the title's, else Happy Home Paradise's
                const int index = ad.title_id && (ad.title_id & 0xFFF) ? int(ad.title_id & 0xFFF) : np::kHappyHomeIndex;
                for (const np::ArchiveFile& f : ad.romfs)
                    jobs.push_back({&f, dest / "aoc" / std::to_string(index) / u8(f.path)});
            }
            for (const Job& j : jobs) total += j.f->size;
            fs::create_directories(out, ec);
            // the whole archive's content, then what the stages need (the RomFS stays where it is unpacked)
            const uint64_t need = total + space_needed(r_, 1, true).need;
            const fs::space_info sp = fs::space(out, ec);
            if (!ec && sp.available != uintmax_t(-1) && sp.available < need)
                refuse("not enough free space to unpack " + str(src.filename()) + " and prepare the game folder: " +
                       np::detail::human_size(need) + " needed, " + np::detail::human_size(sp.available) + " free on " +
                       str(out));
            log("unpacking " + str(src) + " (" + np::detail::human_size(total) + ") into " + str(dest));
            lock_folder(out);  // a new folder: check() found no .import to lock
            fs::remove(out / ".import" / "complete", ec);  // not playable until the end: its RomFS goes now
            fs::remove_all(dest, ec);
            if (ec) refuse("cannot empty " + str(dest) + ": " + ec.message());
            // Marked as ours before the first file and matching no archive until the last: an unpack cut short is
            // redone on the next run instead of being taken for someone else's files.
            write_text_atomic(mark, "unpacking\n");
            // Several files at a time: making 100,000 of them takes longer than their bytes, more so with an antivirus
            // that looks at each. Every thread reads through an archive of its own, whose tables are the same.
            {
                std::lock_guard<std::mutex> l(job().m);
                job().weight[int(Stage::Check)] = kUnpackWeight;
            }
            std::atomic<uint64_t> done{0};
            std::atomic<size_t> next{0};
            std::mutex m;
            std::string failed;
            auto unpack = [&](np::Archive* from) {
                std::string e;
                try {
                    std::unique_ptr<np::Archive> own;
                    if (!from) own = np::open_archive(r_.archive_files, po.prod_keys, po.title_keys, e), from = own.get();
                    for (size_t k; from && !cancel_ && (k = next++) < jobs.size();) {
                        progress(total ? double(done) / double(total) : 1, str(jobs[k].to.lexically_relative(dest)),
                                 Stage::Check);
                        if (!from->extract(*jobs[k].f, str(jobs[k].to), e, &cancel_)) break;
                        done += jobs[k].f->size;
                    }
                } catch (const std::exception& x) {
                    e = x.what();
                }
                if (e.empty()) return;
                next = jobs.size();
                std::lock_guard<std::mutex> l(m);
                if (failed.empty()) failed = e;
            };
            std::vector<std::thread> pool;
            for (unsigned k = 1; k < std::min(kUnpackThreads, std::thread::hardware_concurrency()); k++)
                pool.emplace_back(unpack, nullptr);
            unpack(a.get());
            for (std::thread& t : pool) t.join();
            if (cancel_) throw Failure{4, "cancelled"};
            if (!failed.empty()) throw Failure{1, "unpacking " + str(src.filename()) + ": " + failed};
            write_text_atomic(mark, id);
        }
        // the unpacked game in the archive's place; the probe let only add-on folders be picked beside it
        std::vector<std::string> inputs{str(dest)};
        for (const std::string& s : o_.inputs)
            if (!np::is_archive(str(u8(s).filename())) && !np::is_package(s)) inputs.push_back(s);
        np::ProbeOptions unpacked = po;  // the add-ons picked as NSP or XCI files are in extract/aoc/ now
        unpacked.dlc.clear(), unpacked.dlc_index.clear();
        for (size_t i = 0; i < po.dlc.size(); i++)
            if (!np::is_package(po.dlc[i]))
                unpacked.dlc.push_back(po.dlc[i]), unpacked.dlc_index.push_back(i < po.dlc_index.size() ? po.dlc_index[i] : -1);
        r_ = np::probe(inputs, unpacked);
        if (recover_add_ons(game_folder())) r_ = np::probe(inputs, unpacked);
    }

    // Whether the preparation made this folder of the game folder (gen/, spirv/): its mark, the recompile stage's
    // gen/recomp_source.txt (this preparation's or ACNHRecomp-Importer's), or a folder a preparation finished before
    // (game.ini naming Project Horizons, .import/: this one's before the mark).
    bool made_here(const fs::path& dir) const {
        std::error_code ec;
        if (fs::exists(dir / kOwnMark, ec)) return true;
        if (dir.filename() == "gen" && fs::exists(dir / "recomp_source.txt", ec)) return true;
        std::string first = read_text(out_ / "game.ini", 400);
        first = first.substr(0, first.find('\n'));
        return first.find("Project Horizons") != std::string::npos && fs::is_directory(out_ / ".import", ec);
    }

    // The build id of the main the folder's romfs.pak or shaders were made for: .import/<what>.build_id, written with
    // them (made()); for a folder from before those records, the main of its last preparation (game.ini) when that one
    // ended (.import/complete). "" when not known: made again.
    std::string made_for(const std::string& what) const {
        std::error_code ec;
        const fs::path rec = out_ / ".import" / (what + ".build_id");
        if (fs::exists(rec, ec)) {
            std::istringstream in(read_text(rec, 200));
            std::string id;
            in >> id;
            return id;
        }
        return complete_before_ ? previous_build_ : "";
    }
    void made(const std::string& what) {
        write_text_atomic(out_ / ".import" / (what + ".build_id"), build_id_ + "\n");
    }
    void unmade(const std::string& what) {
        std::error_code ec;
        fs::remove(out_ / ".import" / (what + ".build_id"), ec);
    }

    // Before a stage replaces or deletes what a finished game folder holds (an add-on, romfs.pak, the shaders): the
    // folder is no longer complete until finish() says so again.
    void uncomplete(const std::string& what) {
        std::error_code ec;
        if (fs::remove(out_ / ".import" / "complete", ec))
            log(what + ": the game folder is taken as complete again once this preparation ends");
    }

    // ---- ExeFS ----
    void exefs() {
        stage(Stage::ExeFS);
        std::error_code ec;
        const fs::path ex = out_ / "exefs", an = out_ / "analysis";
        fs::create_directories(ex, ec);
        fs::create_directories(an, ec);
        size_t k = 0;
        for (const np::ModuleInfo& m : r_.modules) {
            progress(double(k++) / double(r_.modules.size() + 1), m.name);
            if (m.name == "rtld") continue;  // the runtime does not load rtld (HLE): neither in exefs/ nor analysis/
            if (!m.valid) {  // a damaged optional module: the probe said so, the game does not need it
                log("exefs: " + m.name + " left out (damaged)");
                continue;
            }
            const fs::path src = u8(m.path), dst = ex / u8(m.name);
            if (!same_file(src, dst)) copy_file_atomic(src, dst, cancel_);
            std::vector<uint8_t> image;
            np::NsoHeader h;
            np::NsoStatus st = np::nso_file_to_flat(str(dst), image, &h);
            if (!st.ok()) fail("exefs/" + m.name + ": " + st.what);
            // the loader maps it whole and checks its size against the recompiled table's data segment end
            if (image.size() != uint64_t(h.seg[2].mem_offset) + h.seg[2].size)
                fail("exefs/" + m.name + ": its data segment does not end its image");
            write_bytes_atomic(an / u8(m.name + ".bin"), image);
            log("exefs: analysis/" + m.name + ".bin (" + std::to_string(image.size()) + " bytes)");
            if (cancel_) throw Failure{4, "cancelled"};
        }
        const fs::path npdm = u8(r_.npdm);
        if (!same_file(npdm, ex / "main.npdm")) copy_file_atomic(npdm, ex / "main.npdm", cancel_);
        copy_file_atomic(ex / "main.npdm", an / "main.npdm", cancel_);
        progress(1);
    }

    // ---- Recompile ----
    // The game's code as C++ (the recompile stage): gen/{sdk,subsdk0,main}, with the profile.txt and
    // recomp_source.txt that tools/setup_acnh.py checks before using it.
    int recompile_all() {
        std::string hooks_text, hooks_path;
        hooks_for(build_id_, hooks_text, hooks_path);
        struct Mod {
            const char* name;
            uint64_t base;
        } mods[] = {{"sdk", 0x4010000000ull}, {"subsdk0", 0x4018000000ull}, {"main", 0x4000000000ull}};
        rc::Exports exports;
        const double weight[] = {0.08, 0.04, 0.88};  // main is ~90% of the functions
        double before = 0;
        try {
            fs::create_directories(gen_);
            mark_own(gen_);
            for (int k = 0; k < 3; k++) {
                const Mod& m = mods[k];
                rc::RecompOptions ro;
                ro.nso = str(out_ / "exefs" / m.name);
                ro.out_dir = str(gen_ / m.name);
                ro.name = m.name;
                ro.base = m.base;
                ro.cancel = &cancel_;
                const bool main = std::string(m.name) == "main";
                if (main) ro.hooks_text = hooks_text, ro.likely = gl::likely_calls(build_id_);
                ro.hot = gl::hot_functions(build_id_, m.name);
                ro.log = [](const std::string& s) { log(s, Stage::Recompile); };
                ro.progress = [before, w = weight[k], name = m.name](uint64_t done, uint64_t total) {
                    progress(before + w * (total ? double(done) / double(total) : 1.0), name, Stage::Recompile);
                };
                progress(before, m.name);
                ro.imports = exports;
                exports.merge(rc::recompile(ro).exports);
                const std::string profile = main && !hooks_path.empty() ? "--hooks " + hooks_path : "none";
                write_text_atomic(gen_ / m.name / "profile.txt", profile + "\n");
                before += weight[k];
            }
            write_text_atomic(gen_ / "recomp_source.txt", std::string(kRecompSource) + "\n");
        } catch (const Failure&) {
            throw;
        } catch (const std::exception& e) {
            if (cancel_) return err_ = "cancelled (prepare again to continue where it stopped)", 4;
            err_ = std::string("recompile: ") + e.what();
            return 1;
        }
        return 0;
    }

    // ---- Shaders ----
    // The shaders, from the RomFS and main to SPIR-V (the shader stage, its translator built native):
    // spirv/<hash>.spv, results.tsv, summary.txt.
    void shaders() {
        std::error_code ec;
        if (shaders_done_) {
            if (!fs::exists(out_ / ".import" / "shaders.build_id", ec)) made("shaders");  // a folder from before it
            log("shaders: converted before, kept");
            return;
        }
        const unsigned jobs = std::max(1u, std::thread::hardware_concurrency());
        const fs::path work = out_ / ".import" / "shaders_extracted", lg = out_ / ".import" / "shaders.log";
        uncomplete("the shaders");
        // what an earlier conversion left (of another version, or cut short) goes: spirv/ (the preparation's, check()),
        // spirv.pak
        unmade("shaders");
        fs::remove_all(work, ec);
        fs::remove_all(out_ / "spirv", ec);
        fs::remove(out_ / "spirv.pak", ec);
        fs::create_directories(out_ / ".import", ec);
        fs::create_directories(out_ / "spirv", ec);
        mark_own(out_ / "spirv");
        // extracted from the RomFS and main, then translated (spirv_harness --prepare)
        const std::vector<std::string> argv = {o_.shader_tool, "--prepare", r_.romfs.path, str(out_ / "analysis" / "main.bin"),
                                               "--out", str(work), "--spirv", str(out_ / "spirv"), "--jobs",
                                               std::to_string(jobs), "--no-val"};
        std::atomic<bool> done{false};
        int rc = -1;
        std::thread t([&] {
            rc = gl::run(argv, str(lg), {}, &cancel_);
            done = true;
        });
        while (!done) {  // the tool's last line as the item
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            if (std::string ln = last_line(lg); !ln.empty()) progress(0.5, ln.substr(0, 200));
        }
        t.join();
        if (cancel_) throw Failure{4, "cancelled"};
        if (rc != 0) fail("the shader tool failed (" + std::to_string(rc) + "; log: " + str(lg) + "):\n" + tail_of(lg, 1500));
        size_t spv = 0;
        for (const auto& e : fs::directory_iterator(out_ / "spirv", ec))
            spv += e.path().extension() == ".spv";
        if (!fs::exists(out_ / "spirv" / "summary.txt", ec) || spv == 0)
            fail("the shader tool converted no shader (log: " + str(lg) + "): the game would draw nothing");
        fs::remove_all(work, ec);
        made("shaders");
        std::string summary = tail_of(out_ / "spirv" / "summary.txt", 200);
        while (!summary.empty() && (summary.back() == '\n' || summary.back() == '\r')) summary.pop_back();
        log("shaders: " + std::to_string(spv) + " converted; " + summary);
        progress(1);
    }

    // ---- Packs ----
    void packs() {
        stage(Stage::Packs);
        std::error_code ec;
        const double romfs_share = in_place_ ? 0 : 0.85, dlc_share = in_place_ ? 0.9 : 0.1;
        if (!in_place_) romfs_pak(romfs_share);
        add_ons(romfs_share, dlc_share);
        spirv_pak();
        progress(1);
    }

    void romfs_pak(double share) {
        std::error_code ec;
        const fs::path pak = out_ / "romfs.pak";
        np::RomfsPakLayout l;
        std::string e;
        if (!np::romfs_pak_layout(r_.romfs.path, l, e, r_.romfs.exclude_root, true)) fail("romfs.pak: " + e);
        const std::string id = made_for("romfs.pak");
        if (fs::is_regular_file(pak, ec) && fs::file_size(pak, ec) == l.size && pak_count(pak) == l.files.size() &&
            id == build_id_) {
            if (!fs::exists(out_ / ".import" / "romfs.pak.build_id", ec)) made("romfs.pak");
            log("romfs.pak: written before from this RomFS (" + std::to_string(l.files.size()) + " files), kept");
            return;
        }
        progress(0, "romfs.pak");
        uncomplete("romfs.pak");
        unmade("romfs.pak");
        np::RomfsPakOptions po;
        po.exclude_root = r_.romfs.exclude_root;
        po.skip_packages = true;
        po.cancel = &cancel_;
        po.progress = [&](const np::PakProgress& p) {
            progress(share * (p.bytes_total ? double(p.bytes_done) / double(p.bytes_total) : 1), "romfs.pak");
        };
        np::PakResult pr = np::write_romfs_pak(r_.romfs.path, str(pak), po);
        if (pr.cancelled) throw Failure{4, "cancelled"};
        if (!pr.ok) fail("romfs.pak: " + pr.error);
        made("romfs.pak");
        log("romfs.pak: " + std::to_string(pr.files) + " files, " + np::detail::human_size(pr.bytes));
    }

    static uint64_t pak_count(const fs::path& p) {
        FILE* f = np::detail::open_file(p, "rb");
        if (!f) return UINT64_MAX;
        uint8_t h[12];
        const bool ok = std::fread(h, 1, 12, f) == 12 && std::memcmp(h, "NXRP\x01\0\0\0", 8) == 0;
        std::fclose(f);
        return ok ? np::detail::rd32(h + 8) : UINT64_MAX;
    }

    // Add-on content: aoc/<index>/, a copy of each add-on's RomFS. Nothing in aoc/ is ever deleted: it may be the
    // player's own, and an add-on's source may even be inside the folder that its copy replaces. The copies are all made
    // first, in .import/addons/ (the preparation's own, deleted before and after); only then the folders are renamed:
    // the one that was there to aoc/<index>.old (kept; names that are not only digits are no add-ons, for the probe and
    // for the player), the copy in its place. .import/addons.swap says which one is being replaced, for recover_add_ons().
    static fs::path addons_work(const fs::path& folder) { return folder / ".import" / "addons"; }
    static fs::path addons_swap(const fs::path& folder) { return folder / ".import" / "addons.swap"; }

    void add_ons(double before, double share) {
        struct Todo {
            std::string n;
            fs::path src, moved;  // moved: the folder renamed, if there is one
            fs::path fresh;       // empty: aoc/1 renamed
            std::string said;
        };
        std::vector<Todo> todo;
        std::error_code ec;
        const fs::path aoc = out_ / "aoc", old1 = aoc / "1", work = addons_work(out_);
        for (const np::DlcInfo& d : r_.dlc)
            if (within(u8(d.path), work)) fail("the add-on " + d.path + " is a temporary copy of the preparation: pick another folder");
        if (present(addons_swap(out_)))  // recover_add_ons() removes it: never without it
            fail("an earlier preparation was cut short (" + str(addons_swap(out_)) + "): prepare again");
        fs::remove_all(work, ec);
        if (present(work)) fail("cannot empty " + str(work) + ": " + ec.message());
        uint64_t total = 0, done = 0;
        for (const np::DlcInfo& d : r_.dlc) total += d.bytes;
        for (const np::DlcInfo& d : r_.dlc) {
            const std::string n = std::to_string(d.index), name = "aoc/" + n;
            const fs::path src = u8(d.path), dst = aoc / n, fresh = work / n;
            // 0.11 and 0.12.0 wrote Happy Home Paradise as aoc/1, where the game does not look for it. The probe lists
            // aoc/1 itself only when it holds the RomFS directly; one deeper in it is copied below.
            if (d.index == np::kHappyHomeIndex && same_file(src, old1) && !present(dst)) {
                todo.push_back({n, src, old1, {}, {}});
                done += d.bytes;
                continue;
            }
            if (same_file(src, dst)) {
                log(name + ": in the game folder already");
                index_aoc(n);
                done += d.bytes;
                continue;
            }
            const Tree from = tree_of(src);
            if (fs::is_directory(dst, ec) && tree_of(dst).files == from.files) {
                log(name + ": copied before (" + std::to_string(from.files.size()) + " files), kept");
                index_aoc(n);
                done += d.bytes;
                continue;
            }
            if (fs::is_symlink(aoc, ec))
                fail(str(aoc) + " is a link: the add-on " + n + " is not written where it leads. Make aoc a folder of " +
                     str(out_) + " or put the add-on's files in " + name + " yourself");
            for (const auto& [rel, size] : from.files) {
                copy_file_atomic(src / rel, fresh / rel, cancel_, [&](uint64_t b) {
                    done += b;
                    progress(before + share * (total ? double(done) / double(total) : 1), name);
                });
            }
            todo.push_back({n, src, dst, fresh, name + ": " + std::to_string(from.files.size()) + " files, " +
                                          np::detail::human_size(from.bytes) + " (add-on " + n + ")"});
        }
        // A folder is renamed only once every other add-on whose source is in it is in place: cut short in between, the
        // next preparation still finds them all (the probe doesn't look in a <n>.old). In it by its path as written too:
        // a link in the folder moves with it, wherever it leads.
        auto in_folder = [](const fs::path& p, const fs::path& dir) {
            std::error_code e;
            const fs::path rel = fs::absolute(p, e).lexically_normal().lexically_relative(fs::absolute(dir, e).lexically_normal());
            return within(p, dir) || (!rel.empty() && *rel.begin() != "..");
        };
        std::vector<Todo> order;
        while (!todo.empty()) {
            const auto next = std::find_if(todo.begin(), todo.end(), [&](const Todo& t) {
                return std::none_of(todo.begin(), todo.end(),
                                    [&](const Todo& o) { return &o != &t && in_folder(o.src, t.moved); });
            });
            if (next == todo.end()) {
                fs::remove_all(work, ec);  // only the copies just made
                fail("the add-ons " + todo[0].n + " and " + todo[1].n + " are in folders that each other's would replace (" +
                     str(todo[0].src) + ", " + str(todo[1].src) + "): move one of them out of aoc first");
            }
            order.push_back(*next);
            todo.erase(next);
        }
        for (const Todo& t : order) {
            const std::string name = "aoc/" + t.n;
            const fs::path dst = aoc / t.n;
            if (t.fresh.empty()) {  // aoc/1 itself, also when it is a link (never what it leads to)
                ec.clear();
                if (!fs::is_symlink(aoc, ec)) {
                    ec.clear();
                    fs::rename(old1, dst, ec);
                    if (!ec) {
                        log("aoc/1: Happy Home Paradise, renamed to " + name);
                        index_aoc(t.n);
                        continue;
                    }
                }
                log("aoc/1: Happy Home Paradise, left there (the game reads it as add-on " + t.n + ")");
                index_aoc("1");
                continue;
            }
            ec.clear();
            fs::create_directories(aoc, ec);
            if (ec) fail("cannot make " + str(aoc) + ": " + ec.message());
            uncomplete(name);
            fs::path old;
            if (present(dst)) {
                for (int k = 1; old.empty() || present(old); k++)
                    old = aoc / (t.n + ".old" + (k > 1 ? "-" + std::to_string(k) : ""));
                write_text_atomic(addons_swap(out_), t.n + " " + str(old.filename()) + "\n");
                ec.clear();
                fs::rename(dst, old, ec);
                if (ec) {
                    std::error_code e2;
                    fs::remove(addons_swap(out_), e2);
                    fail("cannot rename " + str(dst) + ": " + ec.message());
                }
            }
            ec.clear();
            fs::rename(t.fresh, dst, ec);
            if (ec) {
                std::error_code back;
                if (!old.empty()) fs::rename(old, dst, back);
                if (back)  // addons.swap stays: the next preparation puts it back
                    fail("cannot write " + str(dst) + ": " + ec.message() + ". What was there is whole in " + str(old) +
                         ": prepare again, or rename it back to " + t.n);
                fs::remove(addons_swap(out_), back);
                fail("cannot write " + str(dst) + ": " + ec.message());
            }
            fs::remove(addons_swap(out_), ec);
            log(t.said);
            if (!old.empty())
                log(name + ": what was there is kept as aoc/" + str(old.filename()) +
                    " (the game does not use it). It can hold other files of yours: keep what you need before deleting it");
            index_aoc(t.n);
        }
        fs::remove_all(work, ec);
    }

    // A swap of add_ons() cut short between its two renames: the folder that was there is put back, whole as it was
    // (never a copy of the preparation's: it may be unfinished or old), and the preparation starts over from it. When the
    // copy is no longer in .import/addons, the swap had ended. True when a folder was put back: to be probed again.
    bool recover_add_ons(const fs::path& folder) {
        if (folder.empty() || !present(addons_swap(folder))) return false;
        // One that cannot be read is kept: without it, what it says to put back would be left out.
        std::string text(200, '\0');
        FILE* f = np::detail::open_file(addons_swap(folder), "rb");
        const size_t got = f ? std::fread(text.data(), 1, text.size(), f) : 0;
        const bool read = f && !std::ferror(f);
        if (f) std::fclose(f);
        if (!read)
            refuse("cannot read " + str(addons_swap(folder)) + ", the record of a preparation that was cut short: make it "
                   "readable and prepare again");
        text.resize(got);
        std::istringstream in(text);
        std::string n, old;
        std::error_code ec;
        in >> n >> old;
        const bool ours = !n.empty() && n.find_first_not_of("0123456789") == std::string::npos &&
                          old.rfind(n + ".old", 0) == 0 && old.find_first_of("/\\") == std::string::npos;
        const fs::path dst = folder / "aoc" / n, was = folder / "aoc" / old;
        bool back = false;
        if (ours && !present(dst) && present(was)) {
            if (present(addons_work(folder) / n)) {
                fs::rename(was, dst, ec);
                if (ec) refuse("cannot put " + str(was) + " back as " + n + " (a preparation was cut short): " + ec.message());
                log("aoc/" + n + ": put back (a preparation was cut short)");
                back = true;
            } else {
                log("warning: aoc/" + n + " is missing. What was there before the last preparation is in " + str(was) +
                    ": rename it back to " + n + " if you need it");
            }
        } else if (!ours) {
            log("warning: " + str(addons_swap(folder)) + " cannot be read: if an add-on is missing in " +
                str(folder / "aoc") + ", look for it in a folder there whose name has .old");
        }
        fs::remove(addons_swap(folder), ec);
        if (present(addons_swap(folder))) refuse("cannot remove " + str(addons_swap(folder)) + ": " + ec.message());
        return back;
    }

    // spirv.pak from spirv/, then the .spv files it holds go (results.tsv and summary.txt stay: the record of the
    // conversion). With no .spv left (packed before), spirv.pak is kept as it is.
    void spirv_pak() {
        std::error_code ec;
        const fs::path dir = out_ / "spirv", pak = out_ / "spirv.pak";
        np::SpirvPakLayout l;
        std::string e;
        if (!fs::is_directory(dir, ec) && is_spirv_pak(pak)) return log("spirv.pak: written before, kept");
        if (!np::spirv_pak_layout(str(dir), l, e)) fail("spirv.pak: " + e);
        size_t spv = 0;
        for (const auto& f : l.files) spv += f.key != "results.tsv";
        const auto packed = [&] {
            for (const auto& f : l.files)
                if (f.key != "results.tsv") fs::remove(u8(f.source), ec);
        };
        // A pack is whole, and of this conversion (shaders() removes the last one's): .spv files beside it are those a
        // preparation cut short had not removed yet
        if (is_spirv_pak(pak)) return packed(), log("spirv.pak: written before, kept");
        if (spv == 0) fail("spirv.pak: no converted shader in " + str(dir));
        progress(0.95, "spirv.pak");
        uncomplete("spirv.pak");
        np::PakOptions po;
        po.cancel = &cancel_;
        np::PakResult pr = np::write_spirv_pak(str(dir), str(pak), po);
        if (pr.cancelled) throw Failure{4, "cancelled"};
        if (!pr.ok) fail("spirv.pak: " + pr.error);
        packed();
        log("spirv.pak: " + std::to_string(spv) + " shaders, " + np::detail::human_size(pr.bytes));
    }

    // ---- Compile ----
    fs::path objects_of(const std::string& target) const { return out_ / ".import" / "objects" / target; }

    bool chosen_libraries_built() const {
        if (targets_.empty()) return false;
        for (const auto& t : targets_)
            if (!gl::library_current(str(out_), t, build_id_, o_.x86_level)) return false;
        return true;
    }

    // The game's code for each chosen platform: game/<platform>/libacnh_game (gamelib.h), then the recompiled
    // sources go (the player needs the library only). A chosen platform whose library is already built from this
    // main for this runtime is kept.
    int compile_all() {
        stage(Stage::Compile);
        const bool own_cache = o_.cache.empty();
        const std::string cache = own_cache ? str(out_ / ".import" / "zig-cache") : o_.cache;
        const size_t n = targets_.size();
        for (size_t k = 0; k < n; k++) {
            {
                std::lock_guard<std::mutex> l(job().m);
                job().st.platform = int(k + 1), job().st.platforms = int(n);
            }
            if (gl::library_current(str(out_), targets_[k], build_id_, o_.x86_level)) {  // from an earlier preparation
                log(targets_[k] + ": its library is already built from this game's main, kept");
                continue;
            }
            gl::Options g;
            g.zig = o_.zig, g.zig_lib = o_.zig_lib, g.cache = cache;
            g.gen = str(gen_), g.out = str(out_), g.work = str(out_ / ".import" / ("build-" + targets_[k]));
            if (o_.keep_objects) g.objects = str(objects_of(targets_[k]));
            g.target = targets_[k];
            g.build_id = build_id_;
            g.x86_level = o_.x86_level;
            g.jobs = o_.jobs;
            g.cancel = &cancel_;
            g.log = [](const std::string& s) { log(s, Stage::Compile); };
            const std::string tag = targets_[k] + " (" + std::to_string(k + 1) + "/" + std::to_string(n) + ")";
            g.progress = [k, n, tag](uint64_t done, uint64_t total, const std::string& item) {
                progress((double(k) + (total ? double(done) / double(total) : 0)) / double(n), tag + ": " + item,
                         Stage::Compile);
            };
            progress(double(k) / double(n), tag);
            std::string e;
            int rc = gl::build(g, e);
            if (rc) return err_ = (rc == 4 ? std::string("cancelled") : "compile (" + targets_[k] + "): " + e), rc;
            log(targets_[k] + ": " + gl::find_target(targets_[k])->lib_name + " built");
            std::error_code ec;
            if (own_cache) fs::remove_all(u8(cache), ec);  // its objects, of no use to the next platform
        }
        // A platform not chosen this time whose library was built from another main (the folder prepared again with
        // another update) would crash its player: it goes, and that platform needs preparing again.
        std::error_code ec;
        for (const gl::Target& t : gl::targets()) {
            if (!fs::exists(out_ / "game" / t.name / t.lib_name, ec)) continue;
            std::string id = gl::library_build_id(str(out_), t.name);
            if (id.empty()) id = previous_build_;  // no build.txt (the Importer's 1.0.6 and earlier): the last main
            if (id.empty() || id == build_id_ || build_id_.empty() || id == "unknown") continue;
            fs::remove_all(out_ / "game" / t.name, ec);
            fs::remove_all(objects_of(t.name), ec);
            log(std::string(t.name) + ": its library was built from another version of the game (" + id + "), removed");
        }
        fs::remove_all(gen_, ec);  // the libraries are built: the C++ is no longer needed
        if (own_cache) fs::remove_all(u8(cache), ec);
        progress(1);
        return 0;
    }

    // ---- Finish ----
    // .import/index.tsv's lines for the loose files of the game in the folder (the RomFS in place, the add-ons):
    // hle_fs.cpp says one of them gone from the folder in nx.log. "kind \t size \t crc \t path", no CRC here.
    void index_aoc(const std::string& folder) {
        const std::string base = "aoc/" + folder;
        for (const auto& [rel, size] : tree_of(out_ / u8(base)).files)
            index_ += "romfs\t" + std::to_string(size) + "\t-\t" + base + "/" + generic(rel) + "\n";
    }

    void finish() {
        stage(Stage::Finish);
        std::error_code ec;
        if (!o_.keep_objects) fs::remove_all(out_ / ".import" / "objects", ec);
        if (in_place_ && !romfs_pak_) {
            const fs::path romfs = u8(r_.romfs.path);
            const std::string base = same_file(romfs, out_ / "romfs") ? "romfs" : "extract/romfs";
            for (const auto& [rel, size] : tree_of(romfs).files)
                index_ += "romfs\t" + std::to_string(size) + "\t-\t" + base + "/" + generic(rel) + "\n";
        }
        write_text_atomic(out_ / ".import" / "index.tsv", index_);
        std::string ini = "# Project Horizons game folder, prepared from the game's own extracted ExeFS and RomFS\n";
        ini += std::string("title = ") + kTitle + "\n";
        if (!version_.empty()) ini += "version = " + version_ + "\n";
        ini += "build_id = " + build_id_ + "\n";
        write_text_atomic(out_ / "game.ini", ini);
        uint64_t files = in_place_ ? r_.romfs.files : pak_count(out_ / "romfs.pak");
        write_text_atomic(out_ / ".import" / "complete", "Project Horizons prepare " + build_id_ + "\n" + std::to_string(files) +
                                                            " romfs files" + (in_place_ ? " (in place)" : " (romfs.pak)") + "\n");
        std::string libs;
        for (const auto& t : targets_)
            if (gl::library_current(str(out_), t, build_id_, o_.x86_level)) libs += (libs.empty() ? "" : ", ") + t;
        log("done: " + str(out_) + " (" + (version_.empty() ? build_id_ : version_) + "; " +
            (libs.empty() ? std::string("no library") : "the game's code for " + libs) + ")");
        progress(1);
    }

    static std::string join(const std::vector<std::string>& v) {
        std::string s;
        for (const auto& x : v) s += (s.empty() ? "" : ", ") + x;
        return s.empty() ? "none" : s;
    }
    static std::string all_targets() {
        std::string s;
        for (const gl::Target& t : gl::targets()) s += (s.empty() ? "" : ", ") + std::string(t.name);
        return s;
    }

    const Options& o_;
    std::atomic<bool>& cancel_;
    FolderLock lock_;
    np::ProbeResult r_;
    fs::path out_, gen_;
    std::vector<std::string> targets_;
    std::string build_id_, version_, previous_build_, err_, index_;
    Failure failed_{0, ""};  // the first lane's to fail, at failed_at_
    Stage failed_at_ = Stage::Idle;
    bool in_place_ = false, romfs_pak_ = false, shaders_done_ = false, skip_recompile_ = false, complete_before_ = false;
};

void worker(Options o) {
    int rc = 0;
    std::string error;
    try {
        Runner(o).run();
    } catch (const Failure& f) {
        rc = f.rc, error = f.what;
    } catch (const std::exception& e) {
        rc = 1, error = e.what();
    }
    std::lock_guard<std::mutex> l(job().m);
    if (rc && job().cancelled) rc = 4, error = "cancelled";
    Status& st = job().st;
    job().say(Stage::Done);
    if (rc && rc != 4) st.stage = t_stage;  // the one that failed, also with an earlier one still running
    if (rc == 0) st.stage = Stage::Done, st.fraction = 1, st.overall = 1, st.item.clear();
    st.rc = rc;
    st.error = error;
    if (rc) st.log.push_back(LogLine{st.stage, rc == 4 ? std::string("cancelled") : "error: " + error});
    st.running = false;
    st.finished = true;
}

}  // namespace

const char* stage_name(Stage s) {
    switch (s) {
        case Stage::Idle: return "idle";
        case Stage::Check: return "check";
        case Stage::ExeFS: return "exefs";
        case Stage::Recompile: return "recompile";
        case Stage::Shaders: return "shaders";
        case Stage::Packs: return "packs";
        case Stage::Compile: return "compile";
        case Stage::Finish: return "finish";
        case Stage::Done: return "done";
    }
    return "?";
}

bool start(const Options& o) {
    Job& j = job();
    std::lock_guard<std::mutex> l(j.m);
    if (j.st.running) return false;
    if (j.th.joinable()) j.th.join();  // the last one, finished
    j.cancel = j.cancelled = false;
    j.st = Status{};
    std::fill(std::begin(j.running), std::end(j.running), Stage::Idle);
    std::fill(std::begin(j.fraction), std::end(j.fraction), 0.0);
    std::copy(std::begin(kWeight), std::end(kWeight), j.weight);
    j.st.running = true;
    j.th = std::thread(worker, o);
    return true;
}

Status status() {
    Job& j = job();
    std::lock_guard<std::mutex> l(j.m);
    Status s = j.st;
    j.st.log.clear();
    return s;
}

void cancel() {
    std::lock_guard<std::mutex> l(job().m);
    job().cancel = job().cancelled = true;
}

void wait() {
    Job& j = job();
    std::thread t;
    {
        std::lock_guard<std::mutex> l(j.m);
        if (!j.th.joinable()) return;
        t = std::move(j.th);
    }
    t.join();
}

Space space_needed(const np::ProbeResult& r, size_t platforms, bool in_place, bool shaders, bool compile) {
    Space s;
    uint64_t kept = 300ull << 20;  // exefs, analysis, the logs
    if (!in_place) kept += r.romfs.walked ? r.romfs.bytes + r.romfs.files * 64 : 10'600'000'000ull;  // romfs.pak
    for (const np::DlcInfo& d : r.dlc) kept += d.bytes;
    s.need = s.result = kept;
    if (shaders) s.need += 600ull << 20, s.result += 300ull << 20;  // the shader tool's work, then spirv.pak
    // gen/, one platform's objects and zig cache at a time (the cache goes once its library is built); the libraries, and
    // the objects kept for the next time (objcache.h, 100 MB)
    if (compile) s.need += (1250ull << 20) + (800ull << 20) + platforms * (450ull << 20);
    s.result += platforms * (450ull << 20);
    return s;
}

bool parse_platforms(const std::string& list, std::vector<std::string>& out, std::string& bad) {
    out.clear();
    std::istringstream ls(list);
    for (std::string t; std::getline(ls, t, ',');) {
        while (!t.empty() && t.front() == ' ') t.erase(t.begin());
        while (!t.empty() && t.back() == ' ') t.pop_back();
        if (t.empty()) continue;
        if (t == "this") {
            if (gl::host_target().empty()) return bad = "this (this device has no platform of its own)", false;
            t = gl::host_target();
        }
        if (t == "all") {
            for (const gl::Target& g : gl::targets())
                if (std::find(out.begin(), out.end(), g.name) == out.end()) out.push_back(g.name);
            continue;
        }
        if (!gl::find_target(t)) return bad = t, false;
        if (std::find(out.begin(), out.end(), t) == out.end()) out.push_back(t);
    }
    return true;
}

}  // namespace prep
