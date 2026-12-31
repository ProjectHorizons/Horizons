// Files by UTF-8 names on every system (Windows' paths are UTF-16), and a whole file read at once.
#pragma once

#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>

namespace nx {

inline std::filesystem::path u8_path(const std::string& s) {
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

// "" for a Windows name that isn't text. Never path::string(): it gives the ANSI code page there, and throws for a
// letter that has none in it (a Korean island name on an English system).
inline std::string path_utf8(const std::filesystem::path& p) {
    try {
        const std::u8string s = p.u8string();
        return std::string(s.begin(), s.end());
    } catch (...) {
        return std::string();
    }
}

inline bool is_dir(const std::filesystem::path& p) {
    std::error_code ec;
    return std::filesystem::is_directory(p, ec);
}

inline bool is_file(const std::filesystem::path& p) {
    std::error_code ec;
    return std::filesystem::is_regular_file(p, ec);
}

struct FileCloser {
    void operator()(std::FILE* f) const { std::fclose(f); }
};
using File = std::unique_ptr<std::FILE, FileCloser>;

inline File open_file(const std::filesystem::path& p, const char* mode) {
#if defined(_WIN32)
    return File(_wfopen(p.c_str(), std::wstring(mode, mode + std::char_traits<char>::length(mode)).c_str()));
#else
    return File(std::fopen(p.c_str(), mode));
#endif
}

// The whole file into a std::string or a vector of bytes; false, and `out` empty, when it isn't there or can't be read
// to its end. The size is only where it starts: another program may replace the file meanwhile.
template <class Bytes>
bool read_file(const std::filesystem::path& p, Bytes& out) {
    out.clear();
    const File f = open_file(p, "rb");
    if (!f) return false;
    std::error_code ec;
    const auto size = std::filesystem::file_size(p, ec);
    out.resize(ec ? size_t(4096) : size_t(size) + 1);  // one more: the end is seen without growing
    size_t have = 0;
    for (size_t n; (n = std::fread(out.data() + have, 1, out.size() - have, f.get())) > 0;)
        if ((have += n) == out.size()) out.resize(have * 2);
    const bool ok = !std::ferror(f.get());
    out.resize(ok ? have : 0);
    return ok;
}

// The file's first `n` bytes into `to`; how many it had, 0 when it can't be opened.
inline size_t read_start(const std::filesystem::path& p, void* to, size_t n) {
    const File f = open_file(p, "rb");
    return f ? std::fread(to, 1, n, f.get()) : 0;
}

// "" also when it can't be read.
inline std::string read_text(const std::filesystem::path& p) {
    std::string s;
    read_file(p, s);
    return s;
}

}  // namespace nx
