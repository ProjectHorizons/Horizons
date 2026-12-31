// gamelib.h: the game's library from gen/, compiled and linked with zig as child processes, the biggest files first so
// the longest ones do not end the build alone; funcs.h (nx/cpu.h and what it includes) precompiled once per
// module and level. Plain C++ and the OS's process calls (posix_spawn, CreateProcessW): it runs on Android as on the desktop.
#include "gamelib.h"

#include "platform/library_level.h"
#include "branch_profile.h"
#include "objcache.h"
#include "util/sha256.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>
#include <unordered_map>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <cerrno>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace fs = std::filesystem;

namespace gl {

#ifndef _WIN32
void (*g_tool_group)(int) = nullptr;
#endif

namespace {
// A UTF-8 string as a path (fs::u8path is deprecated in C++20), and a path as UTF-8 with '/' separators: every path
// given to a child process, opened or said goes through these, never path::string() (on Windows, the ANSI code page:
// a folder named "ção" would come out as other bytes, which run_once reads back as UTF-8).
fs::path u8p(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string u8s(const fs::path& p) {
    auto u = p.generic_u8string();  // std::u8string in C++20
    return std::string(u.begin(), u.end());
}
}  // namespace

namespace {

// Project Horizons' runtime headers (runtime/include/nx/cpu.h, module.h, fps.h), runtime/src/core/game_abi.cpp and
// cpu_model.c, hot_counts.c, soft_fma.c and soft_fma.h, built in (gamelib_data.inc, made by prepare/prepare.cmake)
struct Embedded {
    const char* path;
    const char* text;
};
const Embedded kRuntime[] = {
#include "gamelib_data.inc"
};

// The functions seen running in profiles of the game, per build of main (main's build id): "<module> <offset in hex>" lines
// (prepare/gamelib/hot/<build id>.txt, built in as gamelib_hot.inc by CMake; tools/profile/hot_functions.py makes them). After the
// offset, for most: clang's hash of the function's control flow and how often each of its branches was taken
// (tools/profile/hot_profile.py).
struct HotList {
    const char* build_id;
    const char* text;
};
const HotList kHotLists[] = {
#include "gamelib_hot.inc"
    {nullptr, nullptr}};
// The function each indirect call of main was seen to call most: "<call> <function>" lines, offsets in hex
// (prepare/gamelib/calls/<build id>.txt; tools/profile/hot_calls.py makes them).
const HotList kCallLists[] = {
#include "gamelib_calls.inc"
    {nullptr, nullptr}};

// One argument of a response file: quoted, forward slashes (Windows takes them; a backslash is an escape there).
std::string rsp_quote(std::string a) {
#ifdef _WIN32
    for (char& ch : a)
        if (ch == '\\') ch = '/';
#endif
    std::string q = "\"";
    for (char ch : a) {
        if (ch == '"' || ch == '\\') q += '\\';
        q += ch;
    }
    return q + "\"";
}

std::string slurp_tail(const std::string& path, size_t max) {
    std::ifstream f(u8p(path), std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    std::string s = ss.str();
    return s.size() > max ? s.substr(s.size() - max) : s;
}

}  // namespace

namespace {

// Variables that change where a compiler or linker looks (other toolchains installed on the computer set them): the
// toolchain the preparation carries uses its own headers and libraries only.
bool foreign_env(const std::string& kv) {
    static const char* const kDrop[] = {"CPATH", "C_INCLUDE_PATH", "CPLUS_INCLUDE_PATH", "OBJC_INCLUDE_PATH",
                                        "OBJCPLUS_INCLUDE_PATH", "LIBRARY_PATH", "INCLUDE", "LIB", "LIBPATH", "CL",
                                        "_CL_", "LINK", "_LINK_", "CCC_OVERRIDE_OPTIONS", "NIX_CFLAGS_COMPILE",
                                        "NIX_LDFLAGS", "ZIG_LIB_DIR", "ZIG_LIBC", "ZIG_GLOBAL_CACHE_DIR",
                                        "ZIG_LOCAL_CACHE_DIR", "SDKROOT", "MACOSX_DEPLOYMENT_TARGET"};
    size_t eq = kv.find('=');
    if (eq == 0 || eq == std::string::npos) return false;  // Windows' "=C:=C:\..." entries
    std::string name = kv.substr(0, eq);
    for (const char* d : kDrop) {
#ifdef _WIN32
        if (_stricmp(name.c_str(), d) == 0) return true;
#else
        if (name == d) return true;
#endif
    }
    return false;
}

void note_failure(const std::string& log, const std::string& what) {
    std::ofstream(u8p(log), std::ios::binary | std::ios::app) << what << "\n";
}

}  // namespace

namespace {

#ifdef _WIN32
// The tools take every core for minutes: below normal priority, which the processes they start inherit, keeps the PC
// usable (beside 16 busy processes, 4 ms of another program's work took 80 to 110 ms, below normal 10). Not where some
// cores are slower than others: there Windows may keep a process of reduced priority on the slow ones.
DWORD tool_priority() {
    static const DWORD priority = [] {
        ULONG n = 0;
        GetSystemCpuSetInformation(nullptr, 0, &n, GetCurrentProcess(), 0);
        std::vector<uint8_t> sets(n);
        const auto at = [&](ULONG o) { return reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION*>(sets.data() + o); };
        if (!n || !GetSystemCpuSetInformation(reinterpret_cast<SYSTEM_CPU_SET_INFORMATION*>(sets.data()), n, &n,
                                              GetCurrentProcess(), 0))
            return DWORD(0);
        for (ULONG o = 0; o < n; o += at(o)->Size)
            if (at(o)->CpuSet.EfficiencyClass != at(0)->CpuSet.EfficiencyClass) return DWORD(0);
        return DWORD(BELOW_NORMAL_PRIORITY_CLASS);
    }();
    return priority;
}
#endif

// cancel: polled while the child runs; once set, the child is stopped with every process it started (zig runs a
// `zig clang` per object, which outlived a signal to zig alone): a Job Object on Windows (TerminateJobObject), the
// child's own process group elsewhere (SIGTERM, then SIGKILL, to the group).
int run_once(const std::vector<std::string>& argv, const std::string& log, const std::vector<std::string>& env_extra,
             const std::atomic<bool>* cancel) {
#ifdef _WIN32
    auto widen = [](const std::string& s) {
        int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
        std::wstring w(size_t(n), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
        return w;
    };
    auto narrow = [](const std::wstring& w) {
        int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
        std::string s(size_t(n), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
        return s;
    };
    std::wstring cmd;
    for (const auto& a : argv) {  // CommandLineToArgvW's quoting
        std::wstring w = widen(a);
        cmd += L'"';
        size_t bs = 0;
        for (wchar_t ch : w) {
            if (ch == L'\\') {
                bs++;
                continue;
            }
            if (ch == L'"') cmd.append(bs * 2 + 1, L'\\');
            else cmd.append(bs, L'\\');
            bs = 0;
            cmd += ch;
        }
        cmd.append(bs * 2, L'\\');
        cmd += L"\" ";
    }
    // The child's environment: this process's without the foreign toolchain variables, plus env_extra (built here:
    // the jobs run on several threads, so the process's own environment is never changed).
    std::wstring envb;
    if (wchar_t* block = GetEnvironmentStringsW()) {
        for (const wchar_t* e = block; *e; e += wcslen(e) + 1) {
            std::wstring w(e);
            std::string kv = narrow(w);
            bool replaced = false;
            for (const auto& x : env_extra)
                if (_strnicmp(kv.c_str(), x.c_str(), x.find('=') + 1) == 0) replaced = true;
            if (!replaced && !foreign_env(kv)) envb += w + L'\0';
        }
        FreeEnvironmentStringsW(block);
    }
    for (const auto& e : env_extra) envb += widen(e) + L'\0';
    envb += L'\0';
    if (cmd.size() >= 32767) {
        note_failure(log, "command line too long (" + std::to_string(cmd.size()) + " characters): " + argv[0]);
        return -1;
    }
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    // Shared for writing and deletion: a second try opens the log again, maybe before the first one's processes are gone.
    HANDLE out = CreateFileW(widen(log).c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &sa,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdOutput = si.StartupInfo.hStdError = out;
    // The child inherits its log and nothing else: a file that another thread has open (romfs.pak.part, written beside
    // the compile) could not be renamed while a child that inherited it runs.
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<uint8_t> attributes(size);
    si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
    InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size);
    const bool logged = out != INVALID_HANDLE_VALUE;
    if (logged)
        UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &out, sizeof out, nullptr, nullptr);
    // The child and everything it starts in a job of their own, assigned before the child runs (CREATE_SUSPENDED):
    // TerminateJobObject ends them all, and closing the job's handle (not inherited) ends what is left of it.
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li)) CloseHandle(job), job = nullptr;
    }
    // CREATE_NO_WINDOW starts a conhost.exe for each child (about 36 ms of CPU). The compiler itself needs no console, and
    // starts nothing; a child that starts others does: theirs would open windows.
    const DWORD console = argv.size() > 1 && argv[1] == "-cc1" ? DETACHED_PROCESS : CREATE_NO_WINDOW;
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, logged,
                             console | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT | tool_priority() |
                                 (job ? CREATE_SUSPENDED : 0),
                             envb.data(), nullptr, &si.StartupInfo, &pi);
    DWORD err = ok ? 0 : GetLastError();
    DeleteProcThreadAttributeList(si.lpAttributeList);
    if (logged) CloseHandle(out);
    if (!ok) {
        if (job) CloseHandle(job);
        std::string why = "cannot start " + argv[0] + " (Windows error " + std::to_string(err) + ")";
        if (err == 4551 || err == 1260)  // ERROR_SYSTEM_INTEGRITY_POLICY_VIOLATION, ERROR_ACCESS_DISABLED_BY_POLICY
            why += std::string(": ") + kBlockedProgram + " (for example with Smart App Control or a rule of your PC's "
                   "administrator). It can do that to programs that are not signed, like this one. This is not about your "
                   "game files. Check that the package came from the project's GitHub page, with the SHA-256 it shows "
                   "there. Turning off Windows' protection is not recommended";
        note_failure(log, why);
        return -1;
    }
    if (job) {
        // not assigned (a job of the caller's that takes no nested one, before Windows 8): the child alone is stopped
        if (!AssignProcessToJobObject(job, pi.hProcess)) CloseHandle(job), job = nullptr;
        ResumeThread(pi.hThread);
    }
    if (!cancel) {
        WaitForSingleObject(pi.hProcess, INFINITE);
    } else {
        while (WaitForSingleObject(pi.hProcess, 50) == WAIT_TIMEOUT)
            if (cancel->load()) {
                if (job) TerminateJobObject(job, 1);
                TerminateProcess(pi.hProcess, 1);
                WaitForSingleObject(pi.hProcess, INFINITE);
                break;
            }
    }
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    if (job) CloseHandle(job);  // JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE: a process the child left running ends with it
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return int(code);
#else
    std::vector<char*> args;
    for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    std::vector<std::string> envs;
    for (char** e = environ; *e; e++) {
        std::string kv = *e;
        bool replaced = false;
        for (const auto& x : env_extra)
            if (kv.compare(0, x.find('=') + 1, x, 0, x.find('=') + 1) == 0) replaced = true;
        if (!replaced && !foreign_env(kv)) envs.push_back(kv);
    }
    for (const auto& e : env_extra) envs.push_back(e);
    std::vector<char*> envp;
    for (auto& e : envs) envp.push_back(e.data());
    envp.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    // stdin from /dev/null: in a process group of its own the child is not the terminal's foreground (a read from the
    // terminal would stop it)
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    posix_spawn_file_actions_adddup2(&fa, 1, 2);
    // With `cancel`: the child leads a process group of its own (Android 9 and up too), which every process it starts
    // joins, so a cancel stops them all.
    posix_spawnattr_t at;
    posix_spawnattr_init(&at);
    if (cancel) {
        posix_spawnattr_setflags(&at, POSIX_SPAWN_SETPGROUP);
        posix_spawnattr_setpgroup(&at, 0);
    }
    pid_t pid;
    int rc = posix_spawn(&pid, argv[0].c_str(), &fa, &at, args.data(), envp.data());
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    if (rc != 0) {
        note_failure(log, "cannot start " + argv[0] + ": " + std::strerror(rc));
        return -1;
    }
    int st = 0;
    if (cancel) {
        // Also from here: where posix_spawn returns before the child ran (a fork, bionic), the group exists at once.
        // Once the child has run exec, this fails (EACCES) and changes nothing.
        setpgid(pid, pid);
        if (g_tool_group) g_tool_group(pid);
        // The group, else the child alone (no group: setpgid not run yet). A process group's id is not given to a new
        // process while the group has a member, so -pid names only these, also once the child itself is reaped.
        auto stop = [pid](int sig) {
            if (kill(-pid, sig) != 0) kill(pid, sig);
        };
        int signalled = 0;  // 0 not yet; then SIGTERM, then SIGKILL two seconds later
        auto since = std::chrono::steady_clock::now();
        for (;;) {
            pid_t w = waitpid(pid, &st, WNOHANG);
            if (w == pid || (w < 0 && errno != EINTR)) break;
            if (cancel->load()) {
                if (!signalled) stop(SIGTERM), signalled = SIGTERM, since = std::chrono::steady_clock::now();
                else if (signalled == SIGTERM && std::chrono::steady_clock::now() - since > std::chrono::seconds(2))
                    stop(SIGKILL), signalled = SIGKILL;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));  // a compile step ends within 10 ms of its child
        }
        if (signalled) kill(-pid, SIGKILL);  // a process of the group that outlived the child (ESRCH: none left)
        if (g_tool_group) g_tool_group(-pid);
    } else {
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {
        }
    }
    // A step ended by a signal leaves no word of its own (a phone's low-memory killer: SIGKILL): said in its log
    if (WIFSIGNALED(st) && !(cancel && cancel->load()))
        note_failure(log, argv[0] + " stopped by signal " + std::to_string(WTERMSIG(st)) +
                              (WTERMSIG(st) == SIGKILL ? " (killed: out of memory?)" : ""));
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
#endif
}

std::string read_log(const std::string& log) {
    std::ifstream f(u8p(log), std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    for (char& ch : text)
        if (ch == '\\') ch = '/';
    return text;
}

// The toolchain's own header or source "not found" (Windows: an antivirus scanning or holding the files just
// unpacked).
bool toolchain_file_missing(const std::string& log) {
    std::string text = read_log(log);
    auto has = [&](const char* a) { return text.find(a) != std::string::npos; };
    return has("zig/lib/") && (has("file not found") || has("FileNotFound"));
}

}  // namespace

std::string toolchain_lib_dir(const std::string& zig, const std::string& zig_lib) {
    fs::path lib = zig_lib.empty() ? u8p(zig).parent_path() / "lib" : u8p(zig_lib);
    auto u = lib.lexically_normal().generic_u8string();  // std::u8string in C++20
    std::string s(u.begin(), u.end());
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

// A step that failed in the toolchain's own files: one of them not found, or an error reported in one. Those headers
// compile for every target (CI builds the game's code with them on each system), so an error located in one means the
// file is not what the package holds: an antivirus or a cleaner that emptied or removed a libc header gives errors
// rather than "not found" (e.g. "use of undeclared identifier 'FP_NAN'" in libcxx's math.h).
// A diagnostic line names the file it is in, so "In file included from" and note lines do not count, and an error in
// the game's code that only mentions a toolchain header in a note is not taken for one.
bool toolchain_broken(const std::string& log, const std::string& lib_dir) {
    if (toolchain_file_missing(log)) return true;
    std::string text = read_log(log), lib = lib_dir + "/";
#ifdef _WIN32
    auto fold = [](std::string v) {
        for (char& ch : v) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        return v;
    };
    text = fold(text), lib = fold(lib);
#endif
    std::istringstream in(text);
    for (std::string ln; std::getline(in, ln);) {
        bool in_toolchain = (!lib_dir.empty() && ln.find(lib) != std::string::npos) || ln.find("zig/lib/") != std::string::npos;
        if (!in_toolchain || ln.rfind("In file included from", 0) == 0 || ln.rfind("in file included from", 0) == 0) continue;
        if (ln.find("error:") != std::string::npos || ln.find("file not found") != std::string::npos || ln.find("FileNotFound") != std::string::npos ||
            ln.find("filenotfound") != std::string::npos)
            return true;
    }
    return false;
}

// sizes.txt: "<size>\t<path>" lines under a "#" comment, paths relative to the zig folder ("lib/std/std.zig", "zig").
std::string check_toolchain(const std::string& zig, const std::string& zig_lib) {
    std::error_code ec;
    const fs::path exe = u8p(zig), lib = u8p(toolchain_lib_dir(zig, zig_lib));
    if (zig.empty() || !fs::is_regular_file(exe, ec)) return "the zig executable is missing (" + zig + ")";
    if (fs::file_size(exe, ec) < (1u << 20)) return "the zig executable " + zig + " is damaged (" + std::to_string(fs::file_size(exe, ec)) + " bytes)";
    if (!fs::is_directory(lib, ec)) return "zig's lib folder is missing (" + u8s(lib) + ")";
    std::ifstream sizes(lib.parent_path() / "sizes.txt");
    if (!sizes) sizes.open(lib / "sizes.txt");
    size_t bad = 0, listed = 0;
    std::string first;
    auto wrong = [&](const std::string& what) {
        if (bad++ < 3) first += (first.empty() ? "" : ", ") + what;
    };
    if (!sizes) {  // no list: what every target needs
        for (const char* f : {"std/std.zig", "compiler_rt.zig", "libcxx/include/cmath", "libcxx/include/__config",
                              "include/stddef.h"})
            if (!fs::is_regular_file(lib / f, ec) || fs::file_size(lib / f, ec) == 0) wrong("lib/" + std::string(f));
    }
    // The sizes as the folders list them: asking each of the 12,000 files for its own takes 4 s on Windows.
    std::unordered_map<std::string, uint64_t> there;
    if (sizes)
        for (fs::recursive_directory_iterator it(lib, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code fe;
            if (it->is_regular_file(fe)) there[u8s(it->path())] = it->file_size(fe);
        }
    for (std::string ln; sizes && std::getline(sizes, ln);) {
        if (ln.empty() || ln[0] == '#') continue;
        const size_t tab = ln.find('\t');
        if (tab == std::string::npos) continue;
        const uint64_t want = std::strtoull(ln.c_str(), nullptr, 10);
        std::string rel = ln.substr(tab + 1);
        if (!rel.empty() && rel.back() == '\r') rel.pop_back();
        fs::path p;
        if (rel.rfind("lib/", 0) == 0) p = lib / u8p(rel.substr(4));
        else if (rel == u8s(exe.filename())) p = exe;  // Android's libzig.so is not listed: not checked
        else continue;  // LICENSE, README.md; runtime/: a build does without it (built_runtime)
        listed++;
        if (const auto at = there.find(u8s(p)); at != there.end() && at->second == want) continue;
        const uint64_t have = fs::is_regular_file(p, ec) ? fs::file_size(p, ec) : UINT64_MAX;
        if (have != want) wrong(rel + (have == UINT64_MAX ? " missing" : " changed"));
    }
    if (!bad) return "";
    return "the toolchain (" + u8s(lib.parent_path()) + ") is damaged: " + std::to_string(bad) +
           (listed ? " of its " + std::to_string(listed) + " files" : " files") + " missing or changed (" + first +
           "). An antivirus or a cleaner may have removed or emptied them: check that the package's SHA-256 is the "
           "one on its GitHub release page, restore only those files in the antivirus, or put the toolchain back "
           "(tools/fetch_zig.py, or Project Horizons's package again)";
}

std::vector<std::string> built_runtime(const std::string& zig, const Target& t, std::string& why) {
    const fs::path root = u8p(zig).parent_path(), dir = root / "runtime" / t.name;
    std::ifstream in(dir / "link.txt");
    std::string ln, made = t.triple;
    if (!std::getline(in, ln)) return {};
    for (const auto& f : t.ldflags) made += " " + f;
    if (ln.substr(ln.find(':') + 1) != made) return why = "made for " + ln, std::vector<std::string>{};
    std::vector<std::string> args;
    while (std::getline(in, ln)) {
        if (ln[0] == '#') {  // "#<size>\t<file>": zig itself, which says its version, and each library
            const std::string file = ln.substr(ln.find('\t') + 1);
            std::error_code ec;
            if (fs::file_size(root / u8p(file), ec) != std::strtoull(ln.c_str() + 1, nullptr, 10))
                return why = file + " missing or changed", std::vector<std::string>{};
        } else {
            if (ln.rfind("{runtime}", 0) == 0) ln.replace(0, 9, u8s(dir));
            args.push_back(ln);
        }
    }
    return args;
}

// A step that failed only because a toolchain file could not be opened is run again, a little later, a few times.
int run(const std::vector<std::string>& argv, const std::string& log, const std::vector<std::string>& env_extra,
        const std::atomic<bool>* cancel) {
    int rc = run_once(argv, log, env_extra, cancel);
    for (int attempt = 1; rc != 0 && attempt <= 3 && toolchain_file_missing(log); attempt++) {
        std::this_thread::sleep_for(std::chrono::seconds(2 * attempt));
        if (cancel && cancel->load()) break;
        rc = run_once(argv, log, env_extra, cancel);
    }
    return rc;
}

uint64_t memory_budget() {
    uint64_t avail_mb = 0;
#ifdef _WIN32
    MEMORYSTATUSEX ms{sizeof ms};
    // at least half the memory: Windows counts little of it as available once the game's 10 GB went through its file
    // cache, and the biggest files are few
    if (GlobalMemoryStatusEx(&ms)) avail_mb = std::max(ms.ullAvailPhys, ms.ullTotalPhys / 2) >> 20;
#elif defined(__APPLE__)
    long pages = sysconf(_SC_PHYS_PAGES), page = sysconf(_SC_PAGE_SIZE);
    avail_mb = uint64_t(pages) * uint64_t(page) / 2 >> 20;
#else
    std::ifstream f("/proc/meminfo");
    std::string k;
    uint64_t v;
    std::string unit;
    while (f >> k >> v >> unit)
        if (k == "MemAvailable:") avail_mb = v / 1024;
#endif
    return avail_mb > 1000 ? avail_mb - 1000 : avail_mb;
}

namespace {

// The cores, or as many as the memory holds. ACNH's files with zig 0.17, on Windows: main's table.cpp, which comes first,
// takes 780 MB, the hot files (-O2) and the other two table.cpp up to 190 MB, the rest 36 to 136 MB.
unsigned default_jobs() {
    const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
    const uint64_t budget = memory_budget();
    if (!budget) return cores;
    return unsigned(std::min<uint64_t>(cores, budget > 1700 ? 3 + (budget - 1700) / 140 : 1));
}

// The compiler's own command (-cc1) in what a zig c++ command given -### printed ({} when there is none): each argument
// in quotes, with a backslash before its own `"`, `\` and `$`. Run instead of that command, it makes the same object
// without what zig does first for each file: reading again every header the PCH was made from (2,700 reads), and one or
// two more processes. Its options are no stable interface, so it always comes from the zig that runs it.
std::vector<std::string> cc1_command(const std::string& log) {
    std::istringstream in(slurp_tail(log, SIZE_MAX));
    std::string line, ln;
    while (std::getline(in, ln))
        if (ln.find("\" \"-cc1\" ") != std::string::npos) line = ln;
    std::vector<std::string> args;
    bool quoted = false;
    for (size_t k = 0; k < line.size(); k++) {
        if (line[k] == '"') {
            quoted = !quoted;
            if (quoted) args.emplace_back();
        } else if (quoted) {
            if (line[k] == '\\' && k + 1 < line.size()) k++;
            args.back() += line[k];
        }
    }
    // the name of zig's own copy of the object, which goes in its .debug$S section only
    std::erase_if(args, [](const std::string& a) { return a.rfind("-object-file-name=", 0) == 0; });
    return args;
}

// The compiler flags of an optimisation level (empty: no such level).
//   fast: clang's -O1 (zig turns a plain -O1 into -O2: cc1 takes the last one), instructions selected by FastISel,
//         no machine scheduler and no vectorizers: about a third less compile time than -O2 for this code (the
//         recompiled functions are big, straight and full of memory accesses through the guest's registers), with
//         code as compact. Not FastISel for arm64: LLVM 22's and 23's crashes on some of this code (an address made of
//         a value masked to 32 bits in another block is taken from the unmasked value, which has no register there).
//   -O2:  what Project Horizons' own build uses.  -O0: debugging only (about 8 times the code).
std::vector<std::string> opt_flags(const std::string& opt, bool x86) {
    if (opt == "fast") {
        std::vector<std::string> v = {"-O2", "-Xclang", "-O1", "-mllvm", "-enable-misched=false", "-fno-slp-vectorize", "-fno-vectorize"};
        if (x86) v.insert(v.end(), {"-mllvm", "-fast-isel=true"});
        return v;
    }
    // The code outside the hot list: "fast" without the passes that find least to do in recompiled code (its loops are
    // gotos over guest registers and memory). A name the compiler does not know is ignored.
    if (opt == "cold") {
        std::vector<std::string> v = opt_flags("fast", x86);
        v.insert(v.end(), {"-mllvm", "-opt-disable=instcombine,simple-loop-unswitch,licm,loop-rotate,loop-idiom,indvars,"
                                     "loop-deletion,loop-unroll-full,loop-unroll,loop-vectorize,ipsccp,globalopt,"
                                     "function-attrs,rpo-function-attrs,memcpyopt,reassociate,sccp,bdce,adce,vector-combine",
                           "-mllvm", "-opt-bisect-verbose=false"});  // or it prints every pass it skips
        return v;
    }
    if (opt == "-O2") return {"-O2"};
    // GlobalISel's Localizer takes minutes on big functions; zig turns on UBSan at -O0, whose handlers no player has
    if (opt == "-O0") return {"-O0", "-fno-global-isel", "-fno-sanitize=all"};
    return {};
}

}  // namespace

const char* abi() { return GL_GAME_ABI; }

std::vector<uint64_t> hot_functions(std::string build_id, const std::string& module) {
    for (char& ch : build_id) ch = char(std::toupper(static_cast<unsigned char>(ch)));
    std::vector<uint64_t> v;
    for (const HotList* l = kHotLists; l->build_id; l++) {
        if (build_id != l->build_id) continue;
        std::istringstream in(l->text);
        for (std::string m, off, counts; in >> m >> off && std::getline(in, counts);)
            if (m == module) v.push_back(std::strtoull(off.c_str(), nullptr, 16));
    }
    return v;
}

std::map<uint64_t, uint64_t> likely_calls(std::string build_id) {
    for (char& ch : build_id) ch = char(std::toupper(static_cast<unsigned char>(ch)));
    std::map<uint64_t, uint64_t> calls;
    if (std::getenv("NX_GL_COUNT")) return calls;  // a library to count them with (tools/profile/hot_calls.py)
    for (const HotList* l = kCallLists; l->build_id; l++) {
        if (build_id != l->build_id) continue;
        std::istringstream in(l->text);
        for (uint64_t call, function; in >> std::hex >> call >> function;) calls[call] = function;
    }
    return calls;
}

// The hot list's branch counts as a profile (branch_profile.h). A function whose recompiled code has another control flow
// by now is compiled as one without counts.
static std::string branch_profile(std::string build_id) {
    for (char& ch : build_id) ch = char(std::toupper(static_cast<unsigned char>(ch)));
    std::vector<CountedFunction> functions;
    for (const HotList* l = kHotLists; l->build_id; l++) {
        if (build_id != l->build_id) continue;
        std::istringstream in(l->text);
        for (std::string m, off, counts; in >> m >> off && std::getline(in, counts);) {
            std::istringstream c(counts);
            CountedFunction f;
            if (!(c >> f.control_flow)) continue;
            for (double n; c >> n;) f.counts.push_back(uint64_t(n));  // 123e5
            char name[64];
            std::snprintf(name, sizeof name, "%s_%08llX", m.c_str(), std::strtoull(off.c_str(), nullptr, 16));
            f.name = "_Z" + std::to_string(std::strlen(name)) + name + "RN2nx3CPUE";
            functions.push_back(std::move(f));
        }
    }
    return functions.empty() ? "" : indexed_profile(functions);
}

// The start of the error build() gives when the toolchain's own files are at fault (toolchain_broken)
static const char* const kToolchainFault = "the toolchain files the preparation carries";

// The revision written beside each library (rev.txt), the Importer's numbering continued. A library below
// first_good_revision is built again: raise both when the recompiler or the hooks change the generated code (6: main
// 3.0.3's amiibo camp gate hooks, acnh/hooks.txt; 7: the arm64 targets without RCPC).
constexpr int kRevision = 7;
static int first_good_revision(const std::string& target) {
    return target == "android-arm64" || target == "macos-arm64" ? 7 : 6;
}

static bool x86_target(const Target& t) { return std::string(t.triple).rfind("x86_64", 0) == 0; }

// iOS's player hashes its headers' "ios-only" lines too (the top CMakeLists.txt): its ABI is another.
static const char* target_abi(const Target& t) { return std::string(t.name) == "ios-arm64" ? GL_GAME_ABI_IOS : GL_GAME_ABI; }

int default_x86_level() {
    const int host = nx::x86::host();
    return host == nx::x86::kNotX86 || host >= nx::x86::kV3 ? nx::x86::kV3 : nx::x86::kV2;
}

int library_x86_level(const std::string& out, const std::string& target) {
    const Target* t = find_target(target);
    std::error_code ec;
    if (!t || !x86_target(*t) || !fs::exists(u8p(out) / "game" / t->name / t->lib_name, ec)) return 0;
    return nx::x86::library_level(u8p(out) / "game" / t->name);
}

bool library_current(const std::string& out, const std::string& target, const std::string& build_id, int x86_level) {
    const Target* t = find_target(target);
    if (!t) return false;
    if (x86_target(*t) && library_x86_level(out, target) != (x86_level ? x86_level : default_x86_level())) return false;
    std::error_code ec;
    fs::path dir = u8p(out) / "game" / t->name;
    if (!fs::exists(dir / t->lib_name, ec)) return false;
    int rev = 1;  // libraries from before rev.txt
    std::ifstream(dir / "rev.txt") >> rev;
    if (rev < first_good_revision(t->name)) return false;
    // built against other runtime headers: this Project Horizons' player would refuse it (game_folder.cpp)
    std::string built_abi;
    std::ifstream(dir / "abi.txt") >> built_abi;
    if (built_abi != target_abi(*t)) return false;
    return build_id.empty() || library_build_id(out, target) == build_id;
}

// The whole text or the file as it was: written beside it, then renamed over it.
static bool write_text(const fs::path& file, const std::string& text, std::string& error) {
    const fs::path part = u8p(u8s(file) + ".part");
    std::error_code ec;
    std::ofstream f(part, std::ios::binary | std::ios::trunc);
    f << text;
    f.close();
    if (f) {
        fs::rename(part, file, ec);
        if (!ec) return true;
    }
    error = "cannot write " + u8s(file) + (ec ? ": " + ec.message() : "");
    fs::remove(part, ec);
    return false;
}

bool install_library(const std::string& out, const std::string& target, const std::string& part,
                     const std::string& build_id, int x86_level, std::string& error) {
    const Target* t = find_target(target);
    if (!t) return error = "no such target: " + target, false;
    const fs::path dir = u8p(out) / "game" / t->name, lib = dir / t->lib_name, cpu = dir / "cpu.txt",
                   aside = dir / "cpu.txt.old";
    const bool v2 = x86_level == nx::x86::kV2;
    std::error_code ec, e2;
    // At every step, the files say x86-64-v2 (library_level.h) only of a library that is: cpu.txt goes before a
    // library that is not takes the place of one that may be, comes back when it could not, and is written last.
    fs::remove(aside, ec);
    bool moved = false;
    if (!v2) {
        fs::rename(cpu, aside, ec);
        moved = !ec;
        if (ec && ec != std::errc::no_such_file_or_directory)
            return error = "cannot write " + u8s(cpu) + ": " + ec.message(), false;
    }
    fs::rename(u8p(part), lib, ec);
    if (ec) {
        if (moved) fs::rename(aside, cpu, e2);
        return error = "cannot write " + u8s(lib) + ": " + ec.message(), false;
    }
    fs::remove(aside, e2);
    // build.txt: main's build id, a re-import of another update builds the library again
    return write_text(dir / "abi.txt", std::string(target_abi(*t)) + "\n", error) &&
           write_text(dir / "rev.txt", std::to_string(kRevision) + (v2 ? " x86-64-v2\n" : "\n"), error) &&
           write_text(dir / "build.txt", build_id + "\n", error) &&
           (!x86_level || write_text(cpu, nx::x86::name(x86_level) + std::string("\n"), error));
}

std::string library_build_id(const std::string& out, const std::string& target) {
    const Target* t = find_target(target);
    std::error_code ec;
    if (!t || !fs::exists(u8p(out) / "game" / t->name / t->lib_name, ec)) return "";
    std::string id;
    std::ifstream(u8p(out) / "game" / t->name / "build.txt") >> id;
    return id;
}

// ios-arm64: zig has no iOS SDK, so the library is built for macOS (same arm64 code, same libSystem) and then marked
// iOS: LC_BUILD_VERSION's platform (or an LC_VERSION_MIN_MACOSX) is rewritten, else dyld on iOS refuses it. Its
// code signature then no longer matches: the app's signing (Sideloadly, SideStore, AltStore) signs it again.
bool mark_ios(const fs::path& lib, std::string& error) {
    std::fstream f(lib, std::ios::in | std::ios::out | std::ios::binary);
    auto rd = [&](uint64_t off) {
        uint32_t v = 0;
        f.seekg(std::streamoff(off));
        f.read(reinterpret_cast<char*>(&v), 4);
        return v;
    };
    auto wr = [&](uint64_t off, uint32_t v) {
        f.seekp(std::streamoff(off));
        f.write(reinterpret_cast<const char*>(&v), 4);
    };
    if (!f || rd(0) != 0xFEEDFACFu || rd(4) != 0x0100000Cu) return error = "ios: not an arm64 Mach-O: " + u8s(lib), false;
    constexpr uint32_t kIosMin = 0x000F0000u, kIosSdk = 0x001A0000u;  // iOS 15.0, SDK 26.0
    const uint32_t ncmds = rd(16);
    uint64_t off = 32;
    int marked = 0;
    for (uint32_t i = 0; i < ncmds && f; i++) {
        const uint32_t cmd = rd(off), size = rd(off + 4);
        if (size < 8) break;
        if (cmd == 0x32) {  // LC_BUILD_VERSION: platform, minos, sdk
            wr(off + 8, 2), wr(off + 12, kIosMin), wr(off + 16, kIosSdk);
            marked++;
        } else if (cmd == 0x24) {  // LC_VERSION_MIN_MACOSX -> LC_VERSION_MIN_IPHONEOS: version, sdk
            wr(off, 0x25), wr(off + 8, kIosMin), wr(off + 12, kIosSdk);
            marked++;
        }
        off += size;
    }
    if (!f.flush() || marked == 0) return error = "ios: no platform load command in " + u8s(lib), false;
    return true;
}

const std::vector<Target>& targets() {
    // The flags of Project Horizons' CMakeLists.txt for each platform's game_<module> libraries
    static const std::vector<Target> t = {
        {"linux-x64", "x86_64-linux-gnu.2.28", "libacnh_game.so",
         {"-mcpu=x86_64_v3", "-fPIC", "-fvisibility=hidden", "-ffp-contract=off"},
         {"-shared", "-nostdlib++", "-Wl,--allow-shlib-undefined"},
         {}},
        // No RCPC: with it, clang lowers cpu.h's acquire loads (guest LDAR) to LDAPR, which may be ordered before an
        // earlier STLR to another address; LDAR may not
        {"android-arm64", "aarch64-linux-musl", "libacnh_game.so",
         {"-mcpu=cortex_a76-rcpc", "-fPIC", "-fvisibility=hidden", "-fno-semantic-interposition", "-ffp-contract=off"},
         // --no-as-needed: the stubs define nothing, so --as-needed would drop every DT_NEEDED entry and Android's
         // linker would find neither libc++_shared.so's symbols nor the runtime's ("cannot locate symbol")
         {"-shared", "-nostdlib", "-Wl,--allow-shlib-undefined", "-Wl,-z,max-page-size=16384", "-Wl,--no-as-needed"},
         {"libacnh.so", "libc++_shared.so", "libm.so", "libc.so", "libdl.so"}},
        // Windows: a DLL cannot leave the runtime's calls to the loader; game_abi.cpp defines them through the table
        // the player hands over (nx_game_bind). The player is MSVC-built, so the DLL keeps its own C++ runtime.
        // -s: its built runtime (tools/fetch_zig.py) without debug information, a third of the size and without the
        // paths of the PC it was made on; there is none of the game's code (-g0).
        {"windows-x64", "x86_64-windows-gnu", "acnh_game.dll",
         {"-mcpu=x86_64_v3", "-ffp-contract=off"},
         {"-shared", "-s"},
         {}},
        {"macos-arm64", "aarch64-macos.11.0", "libacnh_game.dylib",
         // zig adds RCPC back for apple_m1-rcpc (its v8.3a+ base implies it); clang's own feature list does not
         {"-mcpu=apple_m1", "-Xclang", "-target-feature", "-Xclang", "-rcpc", "-fPIC", "-fvisibility=hidden", "-ffp-contract=off"},
         {"-shared", "-nostdlib++", "-Wl,-undefined,dynamic_lookup"},
         {}},
        // iPhone: built as macOS, marked iOS after linking (mark_ios). NX_IOS: NX_BASE is the player's nx_guest_base
        // (nx/cpu.h). The app's signing puts it in the app's Frameworks (tools/ios/README.md). apple_a14: iPhone 12 on.
        {"ios-arm64", "aarch64-macos.11.0", "libacnh_game.dylib",
         {"-mcpu=apple_a14", "-Xclang", "-target-feature", "-Xclang", "-rcpc", "-fPIC", "-fvisibility=hidden", "-ffp-contract=off", "-DNX_IOS=1"},
         {"-shared", "-nostdlib++", "-Wl,-undefined,dynamic_lookup", "-Wl,-install_name,@rpath/libacnh_game.dylib"},
         {}},
    };
    return t;
}

const Target* find_target(const std::string& name) {
    for (const Target& t : targets())
        if (name == t.name) return &t;
    return nullptr;
}

std::string host_target() {
#if defined(__ANDROID__) && defined(__aarch64__)
    return "android-arm64";
#elif defined(__APPLE__) && defined(__aarch64__)
    return "macos-arm64";
#elif defined(__linux__) && defined(__x86_64__)
    return "linux-x64";
#elif defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
    return "windows-x64";
#else
    return "";
#endif
}

int build(const Options& o, std::string& error) {
    const Target* t = find_target(o.target);
    if (!t) return error = "no such target: " + o.target, 1;
    auto log = [&](const std::string& s) {
        if (o.log) o.log(s);
    };
    auto cancelled = [&] { return o.cancel && o.cancel->load(); };
    std::error_code ec;
    fs::path work = u8p(o.work), gen = u8p(o.gen);
    fs::create_directories(work / "runtime" / "nx", ec);
    for (const Embedded& e : kRuntime) std::ofstream(work / "runtime" / u8p(e.path), std::ios::binary) << e.text;
    std::vector<std::string> env = {"ZIG_GLOBAL_CACHE_DIR=" + o.cache, "ZIG_LOCAL_CACHE_DIR=" + o.cache};
    if (!o.zig_lib.empty()) env.push_back("ZIG_LIB_DIR=" + o.zig_lib);
#ifdef _WIN32
    // For a windows-x64 object clang looks for a MinGW gcc in every folder of PATH, once per PATHEXT extension: about
    // 10,000 file operations for each of the 1,600 files on a PC with 67 folders there. zig runs nothing from PATH.
    env.push_back("PATH=");
#endif

    // Each step through run() (which runs one again when a toolchain file could not be opened). One that still fails
    // in the toolchain's own files (toolchain_broken) has it checked against its sizes.txt (check_toolchain), said in
    // the log, and the build's error names the toolchain: nothing here puts its files back.
    const std::string lib_dir = toolchain_lib_dir(o.zig, o.zig_lib);
    std::mutex broken_m;
    std::atomic<bool> still_broken{false};
    auto step = [&](const std::vector<std::string>& argv, const std::string& lg) {
        int rc = run(argv, lg, env, o.cancel);
        if (rc == 0 || cancelled() || !toolchain_broken(lg, lib_dir)) return rc;
        std::lock_guard<std::mutex> l(broken_m);
        if (!still_broken.exchange(true)) {
            std::string why = check_toolchain(o.zig, o.zig_lib);
            log("the toolchain's own files gave an error (" + lib_dir + "): " + (why.empty() ? "its files have their sizes" : why));
        }
        return rc;
    };
    // the error of a step: what the log says, after a word on the toolchain when its own files are at fault
    auto failed = [&](const std::string& what) {
        if (!still_broken) return what;
        return std::string(kToolchainFault) + " (" + lib_dir + ") are damaged or blocked: an antivirus or a cleaner " +
               "is probably removing or changing them. Check that the package's SHA-256 is the one on its GitHub " +
               "release page, restore only those files in the antivirus, or put the toolchain back " +
               "(tools/fetch_zig.py, or Project Horizons's package again), then prepare the game again with the same " +
               "files and folder.\n" + what;
    };

    std::vector<std::string> base = {o.zig, "c++", "-target", t->triple, "-std=c++20", "-fno-finite-loops", "-g0", "-w",
                                     "-I" + u8s(work / "runtime")};
    base.insert(base.end(), t->cflags.begin(), t->cflags.end());
    const bool x86 = x86_target(*t);
    const int level = x86 ? (o.x86_level ? o.x86_level : default_x86_level()) : 0;
    if (x86 && level != nx::x86::kV2 && level != nx::x86::kV3)
        return error = "no such x86-64 level: " + std::to_string(level), 1;
    if (level == nx::x86::kV2) {  // no FMA instructions: std::fma is soft_fma.c's (soft_fma.h)
        std::replace(base.begin(), base.end(), std::string("-mcpu=x86_64_v3"), std::string("-mcpu=x86_64_v2"));
        base.insert(base.end(), {"-include", u8s(work / "runtime" / "soft_fma.h")});
    }
    if (opt_flags(o.opt, x86).empty()) return error = "no such optimisation level: " + o.opt, 1;

    // Code recompiled with a hot list (hot_functions()) has those functions in hot_NNN.cpp files: these at -O2, the rest
    // at "cold". Without one, or at another level than -O2: all at o.opt.
    struct Src {
        fs::path file;
        std::string module, opt;
        uintmax_t size;
    };
    std::vector<Src> srcs;
    std::vector<std::string> modules;
    auto named = [](const Src& s, const char* start) { return u8s(s.file.filename()).rfind(start, 0) == 0; };
    for (const char* m : {"main", "sdk", "subsdk0"}) {
        if (!fs::exists(gen / m / "funcs.h", ec)) continue;
        modules.push_back(m);
        for (const auto& e : fs::directory_iterator(gen / m, ec))
            if (e.path().extension() == ".cpp") srcs.push_back({e.path(), m, o.opt, e.file_size(ec)});
    }
    const size_t hot = o.opt != "-O2" ? 0 : size_t(std::count_if(srcs.begin(), srcs.end(), [&](const Src& s) { return named(s, "hot_"); }));
    if (srcs.empty()) return error = "no recompiled code in " + o.gen, 1;
    std::string cold = "cold";
    auto compiler_takes = [&](const std::vector<std::string>& flags) {
        const std::string probe = u8s(work / "runtime" / "probe.cpp");
        std::ofstream(u8p(probe)) << "int nx_probe;\n";
        std::vector<std::string> a = base;
        a.insert(a.end(), flags.begin(), flags.end());
        a.insert(a.end(), {"-c", probe, "-o", probe + ".o"});
        return step(a, probe + ".log") == 0;
    };
    if (hot) {  // its options are LLVM's internal ones: a compiler without them builds that code at "fast"
        if (!compiler_takes(opt_flags(cold, x86))) cold = "fast";
        for (Src& s : srcs)
            if (named(s, "code_")) s.opt = cold;
    }
    // The hot files' branch counts. The file is named by what is in it: zig's cache and the kept objects go by the command.
    // NX_GL_COUNT=1: a windows-x64 library that counts them instead (hot_counts.c, tools/profile/hot_profile.py).
    const char* count = std::getenv("NX_GL_COUNT");
    const bool counting = hot && count && *count == '1' && std::string(t->name) == "windows-x64";
    std::vector<std::string> counted;
    if (counting) {
        counted = {"-Xclang", "-fprofile-instrument=clang", "-mllvm", "-enable-name-compression=false"};
    } else if (const std::string profile = hot ? branch_profile(o.build_id) : ""; !profile.empty()) {
        nx::Sha256 sha;
        sha.update(profile.data(), profile.size());
        const std::string file = u8s(work / "runtime" / (sha.hex().substr(0, 16) + ".profdata"));
        std::ofstream(u8p(file), std::ios::binary) << profile;
        counted = {"-Xclang", "-fprofile-instrument-use=clang", "-Xclang", "-fprofile-instrument-use-path=" + file};
        if (!compiler_takes(counted)) counted.clear();
    }
    // the longest first (-O2 takes about 1.5 times "cold"'s time for the same size)
    auto cost = [&](const Src& s) { return double(s.size) * (s.opt == cold ? 1.0 : 1.5); };
    std::sort(srcs.begin(), srcs.end(), [&](const Src& a, const Src& b) { return cost(a) > cost(b); });

    // the compiler and its flags for a module's sources at a level
    auto compiler = [&](const std::string& m, const std::string& opt) {
        std::vector<std::string> a = base, lv = opt_flags(opt, x86);
        a.insert(a.end(), lv.begin(), lv.end());
        if (opt == "-O2") a.insert(a.end(), counted.begin(), counted.end());
        a.push_back("-I" + u8s(gen / m));
        return a;
    };
    // funcs.h precompiled per module and level (a PCH holds its optimisation level), by the first source that has to be
    // compiled, and the compiler's own command for that source (cc1_command), which the others then take
    struct Pch {
        std::once_flag once;
        std::string file, error;
        fs::path src;
        std::vector<std::string> cc1;
    };
    std::map<std::pair<std::string, std::string>, Pch> pchs;
    for (const Src& s : srcs) pchs[{s.module, s.opt}].file = u8s(work / s.module / ("funcs" + s.opt + ".pch"));
    for (const std::string& m : modules) fs::create_directories(work / m, ec);
    auto precompile = [&](const Src& s, Pch& pch) {
        std::vector<std::string> a = compiler(s.module, s.opt), c = a;
        // -fno-pch-timestamp: zig's cache hands back a PCH made by an earlier run when the headers' contents match,
        // which clang would refuse for the headers' newer times
        a.insert(a.end(), {"-Xclang", "-fno-pch-timestamp", "-x", "c++-header", u8s(gen / s.module / "funcs.h"), "-o", pch.file});
        const std::string lg = pch.file + ".log";
        if (step(a, lg) != 0) {
            pch.error = "precompiling " + s.module + "/funcs.h failed:\n" + slurp_tail(lg, 2000);
            return;
        }
        // the exit code says nothing: zig looks for the object, which -### does not make
        c.insert(c.end(), {"-include-pch", pch.file, "-c", u8s(s.file), "-o", pch.file + ".o", "-###"});
        run_once(c, lg, env, o.cancel);
        c = cc1_command(lg);
        const auto out = std::find(c.begin(), c.end(), "-o");
        if (out != c.end() && c.back() == u8s(s.file)) pch.src = s.file, pch.cc1 = c;
        else if (!cancelled()) log("zig gave no compiler command for " + s.module + " (each file starts zig itself, which takes longer): " +
                                   slurp_tail(lg, 300));
    };

    // The C and C++ runtime, which zig builds from its sources the first time it links for a target (400 CPU seconds for
    // windows-x64 when the toolchain does not bring it built, 25 for linux-x64 and macos-arm64, none for Android): made
    // now, beside the game's code, by linking a library as the game's is with nothing in it. Nothing reads the result,
    // and what is wrong is told when the game's is linked.
    std::string why_not;
    const std::vector<std::string> built = built_runtime(o.zig, *t, why_not);
    if (!why_not.empty()) log("the toolchain's built runtime is not used (" + why_not + "): zig builds it, which takes longer");
    std::atomic<bool> no_runtime{false};  // stops it: the future waits for its end, also when the build fails
    const std::future<int> runtime = std::async(std::launch::async, [&] {
        if (!built.empty()) return 0;
        std::ofstream(work / "empty.cpp") << "\n";
        std::vector<std::string> a = {o.zig, "c++", "-target", t->triple};
        a.insert(a.end(), t->ldflags.begin(), t->ldflags.end());
        a.insert(a.end(), {u8s(work / "empty.cpp"), "-o", u8s(work / t->lib_name)});
        return run_once(a, u8s(work / "runtime.log"), env, &no_runtime);
    });
    // The objects an earlier build left, by what they were compiled from
    ObjectCache cache(o.objects);
    std::optional<ObjectKeys> keys;
    if (cache.on()) keys.emplace(o.zig, u8s(work / "keys"), std::vector{u8s(work), u8s(gen)}, step);

    unsigned jobs = o.jobs ? o.jobs : default_jobs();
    log("compiling " + std::to_string(srcs.size()) + " files for " + t->name + " (" +
        (x86 ? nx::x86::name(level) + std::string(", ") : std::string()) +
        o.opt + (hot ? " for the " + std::to_string(hot) + " files of hot functions, " + cold + " for the rest" : "") +
        ", " + std::to_string(jobs) + " jobs)");
    std::atomic<size_t> next{0}, done{0};
    std::atomic<bool> cc1_failed{false};
    std::mutex mx;
    std::string first_error;
    std::vector<std::string> objects(srcs.size());
    auto worker = [&] {
        for (;;) {
            if (cancelled()) return;
            size_t k = next++;
            if (k >= srcs.size()) return;
            {
                std::lock_guard<std::mutex> l(mx);
                if (!first_error.empty()) return;
            }
            const Src& s = srcs[k];
            const std::string obj = u8s(work / s.module / (u8s(s.file.stem()) + ".o")), lg = obj + ".log";
            objects[k] = obj;
            const bool table = s.file.filename() == "table.cpp";
            std::vector<std::string> a = compiler(s.module, s.opt);
            if (table) a.push_back("-fvisibility=default");  // nx_module_<name>, looked up by the player
            const std::string key = keys ? keys->key(u8s(s.file), a) : "";
            if (!cache.get(key, obj)) {
                std::string why;
                std::vector<std::string> c;
                if (!table) {
                    Pch& pch = pchs.at({s.module, s.opt});
                    std::call_once(pch.once, precompile, s, std::ref(pch));
                    why = pch.error;
                    a.insert(a.end(), {"-include-pch", pch.file});
                    c = pch.cc1;
                    std::replace(c.begin(), c.end(), u8s(pch.src), u8s(s.file));
                    std::replace(c.begin(), c.end(), u8s(pch.src.filename()), u8s(s.file.filename()));  // -main-file-name
                    if (!c.empty()) std::find(c.begin(), c.end(), "-o")[1] = obj;
                }
                a.insert(a.end(), {"-c", u8s(s.file), "-o", obj});
                bool made = why.empty() && !c.empty() && run_once(c, lg, env, o.cancel) == 0;
                if (why.empty() && !c.empty() && !made && !cancelled() && !cc1_failed.exchange(true))
                    log("the compiler's own command failed for " + s.module + "/" + u8s(s.file.filename()) +
                        " (zig c++ instead, which takes longer; told once): " + slurp_tail(lg, 300));
                if (why.empty() && !made && !cancelled() && step(a, lg) != 0)  // zig's error is the one told
                    why = "compiling " + s.module + "/" + u8s(s.file.filename()) + ":\n" + slurp_tail(lg, 2000);
                if (cancelled()) return;
                if (!why.empty()) {
                    std::lock_guard<std::mutex> l(mx);
                    if (first_error.empty()) first_error = why;
                    return;
                }
                std::error_code gone;
                fs::remove(u8p(lg), gone);
                cache.put(key, obj);
            }
            size_t d = ++done;
            if (o.progress) o.progress(d, srcs.size() + 1, s.module + "/" + u8s(s.file.filename()));
        }
    };
    std::vector<std::thread> pool;
    for (unsigned k = 0; k < jobs; k++) pool.emplace_back(worker);
    for (auto& th : pool) th.join();
    no_runtime = cancelled() || !first_error.empty();
    if (cancelled()) return error = "cancelled", 4;
    if (!first_error.empty()) return error = failed(first_error), 1;
    while (runtime.wait_for(std::chrono::milliseconds(100)) != std::future_status::ready) no_runtime = cancelled();
    if (cache.on())
        log(std::to_string(cache.hits()) + " of them kept from an earlier build" +
            (cache.damaged() ? ", " + std::to_string(cache.damaged()) + " kept ones were damaged" : ""));

    // game_abi.cpp: the ABI string and the longjmp the player throws through
    std::vector<std::string> a = base;
    a.insert(a.end(), {"-O2", std::string("-DNX_GAME_ABI=\"") + target_abi(*t) + "\"", "-c", u8s(work / "runtime" / "game_abi.cpp"), "-o",
                       u8s(work / "game_abi.o")});
    if (step(a, u8s(work / "abi.log")) != 0) return error = failed("game_abi.cpp: " + slurp_tail(u8s(work / "abi.log"), 2000)), 1;

    // __cpu_model for __builtin_cpu_supports (x86: no libgcc / compiler-rt is linked in)
    if (x86) {
        std::vector<std::string> c = {o.zig, "cc", "-target", t->triple, "-O2", "-c", u8s(work / "runtime" / "cpu_model.c"),
                                      "-o", u8s(work / "cpu_model.o")};
        if (std::string(t->name) != "windows-x64") c.insert(c.begin() + 4, "-fPIC");
        if (step(c, u8s(work / "cpu.log")) != 0) return error = failed("cpu_model.c: " + slurp_tail(u8s(work / "cpu.log"), 2000)), 1;
    }
    if (counting) {
        const std::vector<std::string> c = {o.zig, "cc", "-target", t->triple, "-O2", "-c",
                                            u8s(work / "runtime" / "hot_counts.c"), "-o", u8s(work / "hot_counts.o")};
        if (step(c, u8s(work / "counts.log")) != 0) return error = failed("hot_counts.c: " + slurp_tail(u8s(work / "counts.log"), 2000)), 1;
    }
    // x86-64-v2: the exact nx_fma and nx_fmaf soft_fma.h has the code call
    if (level == nx::x86::kV2) {
        std::vector<std::string> c = {o.zig, "cc", "-target", t->triple, "-mcpu=x86_64_v2", "-O2", "-ffp-contract=off",
                                      "-c", u8s(work / "runtime" / "soft_fma.c"), "-o", u8s(work / "soft_fma.o")};
        if (std::string(t->name) != "windows-x64") c.insert(c.begin() + 4, "-fPIC");
        if (step(c, u8s(work / "fma.log")) != 0) return error = failed("soft_fma.c: " + slurp_tail(u8s(work / "fma.log"), 2000)), 1;
    }

    // stubs of the libraries the player's process provides, for their DT_NEEDED entries (Android's linker resolves a
    // library's symbols through its own needed libraries)
    std::vector<std::string> link = {o.zig, "c++", "-target", t->triple};
    link.insert(link.end(), t->ldflags.begin(), t->ldflags.end());
    for (const auto& n : t->needed) {
        fs::path stub = work / "stubs" / n;
        fs::create_directories(stub.parent_path(), ec);
        std::ofstream(work / "stubs" / "empty.c") << "\n";
        std::vector<std::string> sa = {o.zig, "cc", "-target", t->triple, "-shared", "-nostdlib", "-Wl,-soname," + n,
                                       u8s(work / "stubs" / "empty.c"), "-o", u8s(stub)};
        if (step(sa, u8s(work / "stubs" / "stub.log")) != 0)
            return error = failed("stub " + n + ": " + slurp_tail(u8s(work / "stubs" / "stub.log"), 2000)), 1;
        link.push_back(u8s(stub));
    }
    if (std::string(t->name) == "windows-x64") {  // what the player looks up (GetProcAddress)
        std::ofstream def(work / "exports.def");
        def << "EXPORTS\n    nx_game_abi\n    nx_game_longjmp\n    nx_game_bind\n";
        for (const auto& m : modules) def << "    nx_module_" << m << "\n";
        link.push_back(u8s(work / "exports.def"));
    }
    fs::path dir = u8p(o.out) / "game" / t->name;
    fs::create_directories(dir, ec);
    fs::path tmp = dir / (std::string(t->lib_name) + ".part");
    std::vector<std::string> all = {u8s(work / "game_abi.o")};
    if (x86) all.push_back(u8s(work / "cpu_model.o"));
    if (level == nx::x86::kV2) all.push_back(u8s(work / "soft_fma.o"));
    if (counting) all.push_back(u8s(work / "hot_counts.o"));
    all.insert(all.end(), objects.begin(), objects.end());
    link.insert(link.end(), {"-o", u8s(tmp)});
    link.insert(link.end(), all.begin(), all.end());
    // iPhone, other linker (tools/ios/README.md): NX_IOS_LD64 names an ld64.lld (LLVM's Mach-O linker, e.g.
    // llvm-mingw's ld.lld.exe copied as ld64.lld.exe), which links the same objects in place of zig's linker. The
    // objects are macOS ones (the triple), so the library is linked as macOS and marked iOS after (mark_ios), as zig's.
    size_t first_arg = 2;  // what goes in the response file: everything after "zig c++"
    const char* ld64 = std::getenv("NX_IOS_LD64");
    if (std::string(t->name) == "ios-arm64" && ld64 && *ld64) {
        std::vector<std::string> l = {ld64, "-arch", "arm64", "-platform_version", "macos", "11.0", "26.0", "-dylib",
                                      "-undefined", "dynamic_lookup", "-install_name", "@rpath/" + std::string(t->lib_name),
                                      "-L", lib_dir + "/libc/darwin", "-lSystem", "-o", u8s(tmp), u8s(work / "game_abi.o")};
        l.insert(l.end(), objects.begin(), objects.end());
        link = std::move(l);
        first_arg = 1;
        log("linking with " + std::string(ld64) + " (NX_IOS_LD64)");
    }
    // Everything after the linker's name in a response file: 1600 objects are far more than Windows' 32767-character
    // command line (it then refuses to start the linker).
    fs::path rsp = work / "link.rsp", own_rsp = work / "link_runtime.rsp";
    auto write_rsp = [](const fs::path& file, const std::vector<std::string>& args, size_t first) {
        std::ofstream r(file, std::ios::binary);
        for (size_t k = first; k < args.size(); k++) r << rsp_quote(args[k]) << "\n";
        return bool(r.flush());
    };
    if (!write_rsp(rsp, link, first_arg)) return error = "cannot write " + u8s(rsp), 1;
    // the same link by zig's linker alone, with the built runtime
    if (std::string(t->name) == "windows-x64") all.push_back("-DEF:" + u8s(work / "exports.def"));
    std::vector<std::string> own;
    for (std::string a : built) {
        if (a == "{objects}") {
            own.insert(own.end(), all.begin(), all.end());
            continue;
        }
        if (size_t at = a.find("{out}"); at != std::string::npos) a.replace(at, 5, u8s(tmp));
        own.push_back(a);
    }
    log("linking " + u8s(dir / t->lib_name));
    if (o.progress) o.progress(srcs.size(), srcs.size() + 1, std::string("linking ") + t->lib_name);  // not the last file
    std::vector<std::string> run_link(link.begin(), link.begin() + first_arg);
    run_link.push_back("@" + u8s(rsp));
    const std::string lg = u8s(work / "link.log");
    bool linked = !own.empty() && write_rsp(own_rsp, own, 0) &&
                  run_once({o.zig, "lld-link", "@" + u8s(own_rsp)}, lg, env, o.cancel) == 0;
    if (!linked && !own.empty() && !cancelled())
        log("the link with the toolchain's built runtime failed, zig builds it, which takes longer: " + slurp_tail(lg, 300));
    if (!linked && step(run_link, lg) != 0) {
        // One of the kept objects may be why, unless the library cannot be written. A first build keeps its own: compiling
        // them again costs far more than a second try, after which they go too.
        const fs::space_info sp = fs::space(dir, ec);
        const bool writable = !ec && sp.available > (600ull << 20) && std::ofstream(tmp).good();
        if (cache.hits() && !cancelled() && !still_broken && writable) cache.clear();
        fs::remove(tmp, ec);
        return error = failed("link: " + slurp_tail(lg, 3000)), 1;
    }
    if (std::string(t->name) == "ios-arm64" && !mark_ios(tmp, error)) return 1;
    if (!install_library(o.out, o.target, u8s(tmp), o.build_id, level, error)) return 1;
    // lld-link's by-products beside the DLL (its .pdb, an import library): the player needs neither
    for (const auto& e : fs::directory_iterator(dir, ec))
        if (e.path().extension() == ".pdb" || e.path().extension() == ".lib") fs::remove(e.path(), ec);
    if (o.progress) o.progress(srcs.size() + 1, srcs.size() + 1, t->lib_name);
    cache.trim();
    fs::remove_all(work, ec);
    return 0;
}

}  // namespace gl
