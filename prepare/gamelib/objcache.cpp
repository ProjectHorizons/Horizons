#include "objcache.h"

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <random>
#include <thread>

#include <zstd.h>

#include "sha256.h"

namespace fs = std::filesystem;

namespace gl {

namespace {

constexpr char kFormat[] = "nx object 1";  // in every key: raise it when what a key covers, or an entry's layout, changes
constexpr uint64_t kKeepFree = 1ull << 30;

fs::path u8p(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

bool read_file(const std::string& p, std::string& out) {
    std::error_code ec;
    const uint64_t size = fs::file_size(u8p(p), ec);  // fails for a folder, which Linux opens as a file
    std::ifstream f(u8p(p), std::ios::binary);
    if (ec || !f) return false;
    out.resize(size_t(size));
    f.read(out.data(), std::streamsize(out.size()));
    return size_t(f.gcount()) == out.size();
}

bool write_file(const std::string& p, const std::string& a, const std::string& b = {}) {
    std::ofstream f(u8p(p), std::ios::binary | std::ios::trunc);
    f.write(a.data(), std::streamsize(a.size()));
    f.write(b.data(), std::streamsize(b.size()));
    f.close();
    return bool(f);
}

std::string sha(const std::string& s) {
    nx::Sha256 h;
    h.update(s.data(), s.size());
    return h.hex();
}

// A part of a key: its length first, so that no two lists of parts read the same
void add(nx::Sha256& h, const std::string& s) {
    const uint64_t n = s.size();
    h.update(&n, sizeof n);
    h.update(s.data(), s.size());
}

// The digest of a file's 16 MB pieces' digests, side by side: a compiler of 190 MB in 0.2 s instead of 1.5
std::string file_digest(const std::string& p) {
    constexpr uint64_t kPiece = 16u << 20;
    std::error_code ec;
    const uint64_t size = fs::file_size(u8p(p), ec);
    if (ec || !size) return "";
    std::vector<std::future<std::string>> pieces;
    for (uint64_t at = 0; at < size; at += kPiece)
        pieces.push_back(std::async(std::launch::async, [&p, at, n = std::min(kPiece, size - at)] {
            std::ifstream f(u8p(p), std::ios::binary);
            std::string s(size_t(n), '\0');
            f.seekg(std::streamoff(at));
            f.read(s.data(), std::streamsize(n));
            return uint64_t(f.gcount()) == n ? sha(s) : std::string();
        }));
    std::string all;
    bool ok = true;
    for (auto& d : pieces) {
        const std::string s = d.get();
        ok &= !s.empty();
        all += s;
    }
    return ok ? sha(all) : "";
}

// An entry: this, then the object as one zstd frame
struct Head {
    char magic[8];
    uint64_t size;   // the object's
    char key[64];    // the entry's own: a file under another's name is not taken for it
    char digest[64]; // the object's SHA-256
};
static_assert(sizeof(Head) == 144);
constexpr char kMagic[8] = {'N', 'X', 'O', 'B', 'J', '1', '\r', '\n'};

}  // namespace

bool split_source(const std::string& text, std::string& includes, std::string& code) {
    includes.clear(), code.clear();
    for (const char* t : {"\\\n", "\\\r", "__FILE", "__LINE__", "__COUNTER__", "__DATE__", "__TIME", "__has_include"})
        if (text.find(t) != std::string::npos) return false;
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t end = std::min(text.find('\n', pos), text.size() - 1) + 1;
        if (text.compare(pos, 8, "#include") == 0) includes.append(text, pos, end - pos);
        else if (text[pos] != '\n') break;
        pos = end;
    }
    const size_t start = pos;
    code.reserve(text.size() - start);
    bool plain = true;
    for (pos = start; pos < text.size();) {
        size_t at = text.find_first_of("/\"'", pos);
        if (at == std::string::npos) at = text.size();
        code.append(text, pos, at - pos);
        pos = at;
        if (at == text.size()) break;
        if (text[at] == '\'' || (text[at] == '"' && at && text[at - 1] == 'R')) {  // a character, a raw string
            plain = false;
            break;
        }
        if (text[at] == '"') {
            for (pos++; pos < text.size() && text[pos] != '"' && text[pos] != '\n'; pos++) pos += text[pos] == '\\';
            pos = std::min(pos + 1, text.size());
            code.append(text, at, pos - at);
        } else if (text.compare(at, 2, "//") == 0) {
            while (!code.empty() && code.back() == ' ') code.pop_back();
            pos = std::min(text.find('\n', at), text.size());
        } else if (text.compare(at, 2, "/*") == 0) {
            const size_t end = text.find("*/", at + 2);
            if (end == std::string::npos) return false;
            code += ' ';
            pos = end + 2;
        } else {
            code += '/', pos++;
        }
    }
    if (!plain) code.assign(text, start);
    for (size_t at = code.find('#'); at != std::string::npos; at = code.find('#', at + 1)) {
        size_t before = at;
        while (before && (code[before - 1] == ' ' || code[before - 1] == '\t')) before--;
        if (before && code[before - 1] != '\n') continue;  // not a directive
        const size_t word = std::min(code.find_first_not_of(" \t", at + 1), code.size());
        for (const char* d : {"include", "import", "embed"})
            if (code.compare(word, std::strlen(d), d) == 0) return false;
    }
    return true;
}

ObjectKeys::ObjectKeys(const std::string& compiler, const std::string& work, const std::vector<std::string>& here,
                       Step step)
    : work_(work), compiler_(file_digest(compiler)), here_(here), step_(std::move(step)) {
    std::error_code ec;
    fs::create_directories(u8p(work_), ec);
}

std::string ObjectKeys::key(const std::string& source, const std::vector<std::string>& argv) {
    std::string text, includes, code;
    if (compiler_.empty() || !read_file(source, text) || !split_source(text, includes, code)) return "";
    std::string flags;
    for (size_t i = 1; i < argv.size(); i++) {
        std::string a = argv[i];
        for (size_t k = 0; k < here_.size(); k++)
            for (size_t at; !here_[k].empty() && (at = a.find(here_[k])) != std::string::npos;)
                a.replace(at, here_[k].size(), "<" + std::to_string(k) + ">");
        flags += a + '\n';
    }
    Headers* h;
    size_t n;
    {
        std::lock_guard<std::mutex> l(m_);
        n = headers_.size();
        auto& e = headers_[flags + includes];
        if (!e) e = std::make_unique<Headers>();
        h = e.get();
    }
    std::call_once(h->once, [&] {
        const std::string stub = work_ + "/headers" + std::to_string(n), out = stub + ".txt";
        std::string pre;
        std::vector<std::string> a = argv;
        a.insert(a.end(), {"-E", "-dD", "-P", stub + ".cpp", "-o", out});
        if (write_file(stub + ".cpp", includes) && step_(a, stub + ".log") == 0 && read_file(out, pre) && !pre.empty())
            h->digest = sha(pre);
    });
    if (h->digest.empty()) return "";
    nx::Sha256 k;
    for (const std::string& s : {std::string(kFormat), compiler_, flags, h->digest, code}) add(k, s);
    return k.hex();
}

ObjectCache::ObjectCache(const std::string& dir) : dir_(dir), tag_(std::to_string(std::random_device{}())) {
    std::error_code ec;
    if (on()) fs::create_directories(u8p(dir_), ec);
}

bool ObjectCache::get(const std::string& key, const std::string& obj) {
    std::string file;
    if (!on() || key.empty() || !read_file(path(key), file)) return false;
    Head h;
    std::string raw;
    bool ok = file.size() > sizeof h;
    if (ok) {
        std::memcpy(&h, file.data(), sizeof h);
        const char* frame = file.data() + sizeof h;
        const size_t n = file.size() - sizeof h;
        ok = std::memcmp(h.magic, kMagic, sizeof kMagic) == 0 && key.compare(0, std::string::npos, h.key, sizeof h.key) == 0 &&
             ZSTD_getFrameContentSize(frame, n) == h.size && h.size < (1ull << 31);
        if (ok) {
            raw.resize(size_t(h.size));
            ok = ZSTD_decompress(raw.data(), raw.size(), frame, n) == raw.size() &&
                 sha(raw).compare(0, std::string::npos, h.digest, sizeof h.digest) == 0;
        }
    }
    if (!ok) {
        std::error_code ec;
        fs::remove(u8p(path(key)), ec);
        damaged_++;
        return false;
    }
    if (!write_file(obj, raw)) return false;
    hits_++;
    std::lock_guard<std::mutex> l(m_);
    used_.insert(key);
    return true;
}

void ObjectCache::put(const std::string& key, const std::string& obj) {
    if (!on() || key.empty() || full_) return;
    std::error_code ec;
    const fs::space_info sp = fs::space(u8p(dir_), ec);
    std::string raw;
    if (ec || sp.available < kKeepFree || !read_file(obj, raw) || raw.empty()) return;
    Head h;
    std::memcpy(h.magic, kMagic, sizeof kMagic);
    h.size = raw.size();
    std::memcpy(h.key, key.data(), sizeof h.key);
    std::memcpy(h.digest, sha(raw).data(), sizeof h.digest);
    std::string frame(ZSTD_compressBound(raw.size()), '\0');
    const size_t n = ZSTD_compress(frame.data(), frame.size(), raw.data(), raw.size(), 1);  // a third of the size
    if (ZSTD_isError(n)) return;
    frame.resize(n);
    const std::string part = path(key) + "." + tag_ + "-" + std::to_string(parts_++) + ".part";
    if (!write_file(part, std::string(reinterpret_cast<const char*>(&h), sizeof h), frame)) {
        full_ = true;
        fs::remove(u8p(part), ec);
        return;
    }
    for (int k = 0; k < 20; k++) {  // Windows: not while an antivirus or the indexer reads the new file
        fs::rename(u8p(part), u8p(path(key)), ec);
        if (!ec) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    if (ec) {  // this one is not kept; trim() deletes it when it cannot be now
        fs::remove(u8p(part), ec);
        return;
    }
    std::lock_guard<std::mutex> l(m_);
    used_.insert(key);
}

void ObjectCache::trim() {
    std::error_code ec;
    if (!on()) return;
    for (fs::directory_iterator it(u8p(dir_), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        const std::u8string n = it->path().filename().u8string();
        if (!used_.count(std::string(n.begin(), n.end()))) fs::remove(it->path(), e2);
    }
}

void ObjectCache::clear() {
    {
        std::lock_guard<std::mutex> l(m_);
        used_.clear();
    }
    trim();
}

}  // namespace gl
