// The objects kept for the next build (objcache.h): what a key covers and what it leaves out, with a stand-in for the
// compiler, and the entries that must not be taken (cut short, changed, another's).   objcache_test <work dir>
#include "objcache.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>

namespace fs = std::filesystem;

static int g_failed = 0, g_checks = 0;
#define CHECK(c)                                                     \
    do {                                                             \
        g_checks++;                                                  \
        if (!(c)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            g_failed++;                                              \
        }                                                            \
    } while (0)

static std::string s(const fs::path& p) {
    const std::u8string u = p.generic_u8string();
    return std::string(u.begin(), u.end());
}
static void put(const fs::path& p, const std::string& t) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << t;
}
static std::string get(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

static void sources() {
    std::string inc, code, inc2, code2;
    const std::string text = "#include \"funcs.h\"\n#include <nx/fps.h>\n\nvoid f(CPU& c) {\n    x = 1; // mov x, #1\n"
                             "    /* gone */ y(\"a // b\\\" /* c\"); // z\n}\n";
    CHECK(gl::split_source(text, inc, code));
    CHECK(inc == "#include \"funcs.h\"\n#include <nx/fps.h>\n");
    CHECK(code == "void f(CPU& c) {\n    x = 1;\n      y(\"a // b\\\" /* c\");\n}\n");
    // another comment, the same code; a string's text and a division are code
    CHECK(gl::split_source("#include \"funcs.h\"\nx = 1; // a\n", inc, code) &&
          gl::split_source("#include \"funcs.h\"\nx = 1; // another\n", inc2, code2) && inc == inc2 && code == code2);
    CHECK(gl::split_source("f(\"//1\");", inc, code) && gl::split_source("f(\"//2\");", inc2, code2) && code != code2);
    CHECK(gl::split_source("a / b", inc, code) && code == "a / b");
    // a character literal, a raw string: the text as it is
    for (const char* t : {"c = '\"'; // 1\n", "f(R\"(//)\"); // 1\n"}) CHECK(gl::split_source(t, inc, code) && code == t);
    CHECK(gl::split_source("#define A 1\n", inc, code) && inc.empty() && code == "#define A 1\n");
    CHECK(gl::split_source("", inc, code) && gl::split_source("#include <a>", inc, code) && inc == "#include <a>");
    // no key
    for (const char* t : {"x;\n#include <a>\n", "x;\n  # include <a>\n", "// a \\\nx;\n", "f(__LINE__);\n", "f(__TIME__);\n",
                          "x /* never ends"})
        CHECK(!gl::split_source(t, inc, code));
}

// A compiler whose -E output is the headers' text and the #include lines it was given
static void keys(const fs::path& work) {
    const fs::path src = work / "gen" / "code_1.cpp", other = work / "gen" / "code_2.cpp", exe = work / "cc";
    std::string header = "struct CPU {};";
    int runs = 0, rc = 0;
    auto step = [&](const std::vector<std::string>& argv, const std::string&) {
        runs++;
        put(argv.back(), header + get(argv[argv.size() - 3]));
        return rc;
    };
    auto key = [&](const fs::path& f, const std::vector<std::string>& flags) {
        gl::ObjectKeys k(s(exe), s(work / "keys"), {s(work)}, step);
        std::vector<std::string> argv = {s(exe)};
        argv.insert(argv.end(), flags.begin(), flags.end());
        return k.key(s(f), argv);
    };
    put(exe, "compiler 1");
    put(src, "#include \"funcs.h\"\nx = 1; // a\n");
    const std::vector<std::string> o2 = {"-O2", "-I" + s(work / "gen")};
    const std::string base = key(src, o2);
    CHECK(base.size() == 64 && key(src, o2) == base);
    put(other, "#include \"funcs.h\"\nx = 1; // b\n");
    CHECK(key(other, o2) == base);  // a comment
    put(other, "#include \"funcs.h\"\nx = 2; // a\n");
    CHECK(key(other, o2) != base);  // the code
    put(other, "#include \"funcs.h\"\n#include <nx/fps.h>\nx = 1; // a\n");
    CHECK(key(other, o2) != base);
    CHECK(key(src, {"-O1", o2[1]}) != base);  // the flags
    CHECK(key(src, {"-O2", o2[1], "-fPIC"}) != base);
    header += " ";
    CHECK(key(src, o2) != base);  // the headers
    header.pop_back();
    CHECK(key(src, o2) == base);
    put(exe, "compiler 2");
    CHECK(key(src, o2) != base);
    put(exe, "compiler 1");
    CHECK(gl::ObjectKeys(s(work / "none"), s(work / "keys"), {s(work)}, step).key(s(src), {s(exe), "-O2", o2[1]}).empty());
    // the build's folder moved
    const fs::path moved = work.parent_path() / "moved";
    fs::remove_all(moved);
    fs::copy(work, moved, fs::copy_options::recursive);
    gl::ObjectKeys k(s(exe), s(moved / "keys"), {s(moved)}, step);
    runs = 0;
    CHECK(k.key(s(moved / "gen" / "code_1.cpp"), {s(exe), "-O2", "-I" + s(moved / "gen")}) == base);
    k.key(s(moved / "gen" / "code_1.cpp"), {s(exe), "-O2", "-I" + s(moved / "gen")});
    CHECK(runs == 1);  // the headers once
    // no key when the headers cannot be read, there is no source or no compiler
    rc = 1;
    CHECK(key(src, o2).empty());
    rc = 0;
    CHECK(key(work / "gen" / "none.cpp", o2).empty());
    fs::remove(exe);
    CHECK(key(src, o2).empty());
}

static void entries(const fs::path& work) {
    const fs::path dir = work / "objects", obj = work / "a.o", back = work / "back.o";
    const std::string a(64, 'a'), b(64, 'b'), c(64, 'c');
    std::string object;
    for (int i = 0; i < 100000; i++) object += char(i * i >> 5);
    put(obj, object);
    gl::ObjectCache off("");
    off.put(a, s(obj));
    CHECK(!off.on() && !off.get(a, s(back)));
    {
        gl::ObjectCache cache(s(dir));
        CHECK(!cache.get(a, s(back)) && !fs::exists(back));
        cache.put(a, s(obj)), cache.put(b, s(obj)), cache.put("", s(obj)), cache.put(c, s(work / "none.o"));
        CHECK(cache.get(a, s(back)) && get(back) == object && cache.hits() == 1);
        CHECK(!cache.get(c, s(back)) && !cache.get("", s(back)) && cache.damaged() == 0);
        CHECK(fs::file_size(dir / a) < object.size());
    }
    // damaged anywhere, or cut short: deleted, unless the object still comes out whole (a bit zstd does not use)
    const std::string entry = get(dir / a);
    size_t taken = 0;
    auto damaged = [&](const std::string& with) {
        put(dir / a, with);
        gl::ObjectCache cache(s(dir));
        const bool got = cache.get(a, s(back));
        CHECK(got ? get(back) == object : cache.damaged() == 1 && !fs::exists(dir / a));
        taken += got;
    };
    for (size_t at = 0; at < entry.size(); at += at < 200 ? 1 : entry.size() / 40) {
        std::string t = entry;
        t[at] ^= 0x10;
        damaged(t);
        damaged(entry.substr(0, at));
    }
    damaged(entry.substr(0, entry.size() / 2) + std::string(entry.size() - entry.size() / 2, '\0'));  // a power cut
    damaged(get(dir / b));  // whole, but of another key
    CHECK(taken <= 1);
    // a write cut short leaves a .part, which is no entry; two at once end with one whole entry
    put(dir / (a + ".1-0.part"), entry.substr(0, 500));
    {
        gl::ObjectCache one(s(dir)), two(s(dir));
        CHECK(!one.get(a, s(back)));
        std::thread t([&] { for (int i = 0; i < 50; i++) two.put(a, s(obj)); });
        for (int i = 0; i < 50; i++) one.put(a, s(obj));
        t.join();
        gl::ObjectCache three(s(dir));
        CHECK(three.get(a, s(back)) && get(back) == object);
        three.trim();  // what this build did not use goes: b, the .part
        CHECK(std::distance(fs::directory_iterator(dir), fs::directory_iterator{}) == 1 && fs::exists(dir / a));
    }
    // a place that cannot be taken now (on Windows, a file another program has open): the next ones are kept
    fs::remove(dir / a);
    fs::create_directories(dir / a / "busy");
    {
        gl::ObjectCache cache(s(dir));
        cache.put(a, s(obj)), cache.put(c, s(obj));
        CHECK(!cache.get(a, s(back)) && cache.get(c, s(back)) && get(back) == object);
        CHECK(std::distance(fs::directory_iterator(dir), fs::directory_iterator{}) == 2);  // no .part left
    }
    {  // a library that did not link: none is kept, not even those of this build
        gl::ObjectCache cache(s(dir));
        cache.put(c, s(obj));
        CHECK(cache.get(c, s(back)));
        cache.clear();
        CHECK(!cache.get(c, s(back)));
    }
    // a folder that cannot be written: the build goes on
    put(work / "file", "");
    gl::ObjectCache none(s(work / "file" / "objects"));
    none.put(a, s(obj));
    CHECK(!none.get(a, s(back)));
    none.trim();
}

int main(int argc, char** argv) {
    if (argc != 2) return std::fputs("usage: objcache_test <work dir>\n", stderr), 2;
    const fs::path work = fs::absolute(argv[1]);
    fs::remove_all(work);
    sources();
    keys(work / "here");
    entries(work);
    fs::remove_all(work);
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
