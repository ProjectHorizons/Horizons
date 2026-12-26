// The pack writers' output file and progress (pak.h).
#include "pak.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <deque>
#include <filesystem>
#include <future>
#include <memory>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <io.h>  // _commit, _fileno
#else
#include <unistd.h>  // fsync
#endif

#include "io_util.h"

namespace nx::prepare::detail {

namespace {

std::string os_error(const char* what, const std::string& path) {
    return std::string(what) + " " + path + ": " + std::strerror(errno);
}

}  // namespace

PakOut::PakOut(std::string out) : out_(std::move(out)), part_(out_ + ".part") {}

PakOut::~PakOut() {
    if (f_) std::fclose(f_);
    if (!done_) {
        std::error_code ec;
        fs::remove(u8(part_), ec);
    }
}

bool PakOut::open(std::string& error) {
    f_ = open_file(u8(part_), "wb");
    if (!f_) return error = os_error("cannot create", part_), false;
    std::setvbuf(f_, nullptr, _IOFBF, 1 << 20);
    return true;
}

bool PakOut::write(const void* data, size_t n, std::string& error) {
    if (n && std::fwrite(data, 1, n, f_) != n) return error = os_error("cannot write", part_), false;
    written_ += n;
    return true;
}

bool PakOut::finish(std::string& error) {
    bool ok = std::fflush(f_) == 0;
#ifdef _WIN32
    ok = ok && _commit(_fileno(f_)) == 0;
#else
    ok = ok && fsync(fileno(f_)) == 0;
#endif
    if (!ok) return error = os_error("cannot write", part_), false;
    const bool closed = std::fclose(f_) == 0;
    f_ = nullptr;
    if (!closed) return error = os_error("cannot write", part_), false;
    std::error_code ec;
    fs::rename(u8(part_), u8(out_), ec);  // replaces an older pack (MoveFileEx with REPLACE_EXISTING on Windows)
    if (ec) return error = "cannot rename " + part_ + " to " + out_ + ": " + ec.message(), false;
    done_ = true;
    return true;
}

namespace {

constexpr uint64_t kPiece = 8u << 20;
constexpr size_t kReaders = 8;

struct Piece {
    std::vector<uint8_t> data;
    std::string error;
};

// The pack's bytes from `at`, up to `end`: `k` is the first file that goes on past `at`.
Piece read_piece(const std::function<PakSource(size_t)>& file, size_t files, size_t k, uint64_t at, uint64_t end) {
    Piece p;
    p.data.resize(size_t(end - at));
    for (; k < files; k++) {
        const PakSource s = file(k);
        if (s.offset >= end) break;
        std::unique_ptr<FILE, int (*)(FILE*)> f(open_file(u8(s.path), "rb"), std::fclose);
        if (!f) return p.error = os_error("cannot open", s.path), p;
        const uint64_t from = std::max(at, s.offset), to = std::min(end, s.offset + s.size);
#ifdef _WIN32
        const bool sought = from == s.offset || _fseeki64(f.get(), int64_t(from - s.offset), SEEK_SET) == 0;
#else
        const bool sought = from == s.offset || fseeko(f.get(), off_t(from - s.offset), SEEK_SET) == 0;
#endif
        const size_t n = size_t(to - from);
        if (!sought || std::fread(p.data.data() + (from - at), 1, n, f.get()) != n) {
            if (std::ferror(f.get()) || !sought) return p.error = os_error("cannot read", s.path), p;
            return p.error = s.path + ": shorter than when the folder was listed (it changed while being packed)", p;
        }
        if (to == s.offset + s.size && std::fgetc(f.get()) != EOF)
            return p.error = s.path + ": longer than when the folder was listed (it changed while being packed)", p;
    }
    return p;
}

}  // namespace

bool write_files(const std::function<PakSource(size_t)>& file, size_t files, uint64_t end, PakOut& out,
                 const PakOptions& opt, bool& cancelled, std::string& error) {
    ProgressPacer pace(opt, files, end);
    std::deque<std::future<Piece>> ahead;
    size_t k = 0;     // the first file with bytes after `at` (an empty one: at it)
    size_t done = 0;  // the files wholly written
    for (uint64_t at = out.written(); at < end || !ahead.empty();) {
        for (; at < end && ahead.size() < kReaders; at = std::min(at + kPiece, end)) {
            while (k < files && (file(k).size ? file(k).offset + file(k).size <= at : file(k).offset < at)) k++;
            ahead.push_back(std::async(std::launch::async, read_piece, std::cref(file), files, k, at, std::min(at + kPiece, end)));
        }
        if (opt.cancel && opt.cancel->load()) return cancelled = true, false;
        const Piece p = ahead.front().get();
        ahead.pop_front();
        if (!p.error.empty()) return error = p.error, false;
        if (!out.write(p.data.data(), p.data.size(), error)) return false;
        while (done < files && file(done).offset + file(done).size <= out.written()) done++;
        pace.update(done, out.written());
    }
    pace.update(files, end, true);
    return true;
}

ProgressPacer::ProgressPacer(const PakOptions& opt, uint64_t files_total, uint64_t bytes_total) : opt_(opt) {
    p_.files_total = files_total;
    p_.bytes_total = bytes_total;
}

void ProgressPacer::update(uint64_t files_done, uint64_t bytes_done, bool last) {
    if (!opt_.progress) return;
    if (!last && files_done - last_files_ < 256 && bytes_done - last_bytes_ < (16u << 20)) return;
    p_.files_done = last_files_ = files_done;
    p_.bytes_done = last_bytes_ = bytes_done;
    opt_.progress(p_);
}

}  // namespace nx::prepare::detail
