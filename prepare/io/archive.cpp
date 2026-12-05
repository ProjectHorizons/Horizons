// NX and NUP readers (archive.h). Every offset and size is checked against the file before it is used: an archive
// is a file the player picked, so a damaged or hostile one is refused, never read past.
#include "archive.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>

#include <zstd.h>

#include "inputs.h"
#include "io_util.h"
#include "sha256.h"

namespace nx::prepare {

using namespace detail;

namespace {

constexpr uint64_t kAocBase = kAcnhProgramId + 0x1000;  // add-ons: 01006F8002327xxx
constexpr int kMaxDepth = 64;

// A name that stays inside the folder it is unpacked into on every system: no separator ('\\' too, for Windows), no
// drive or stream (':'), no NUL, not '.' or '..'.
bool plain_name(const std::string& n) {
    return !n.empty() && n != "." && n != ".." && n.find_first_of(std::string("/\\:\0", 4)) == std::string::npos;
}

// The picked file, read at offsets.
struct In {
    FILE* f = nullptr;
    uint64_t size = 0;
    ~In() {
        if (f) std::fclose(f);
    }
    bool open(const std::string& path) {
        f = open_file(u8(path), "rb");
        if (!f) return false;
        std::error_code ec;
        size = fs::file_size(u8(path), ec);
        return !ec;
    }
    bool read(uint64_t off, void* p, size_t n) {
        if (off > size || n > size - off) return false;
#ifdef _WIN32
        if (_fseeki64(f, int64_t(off), SEEK_SET) != 0) return false;
#else
        if (fseeko(f, off_t(off), SEEK_SET) != 0) return false;
#endif
        return std::fread(p, 1, n, f) == n;
    }
    bool read(uint64_t off, std::vector<uint8_t>& out, uint64_t n) {
        if (n > size) return false;
        out.resize(size_t(n));
        return read(off, out.data(), size_t(n));
    }
};

bool sha_is(const uint8_t* data, size_t n, const uint8_t* want) {
    Sha256 h;
    h.update(data, n);
    uint8_t d[32];
    h.final(d);
    return std::memcmp(d, want, 32) == 0;
}

// CRC-32C (Castagnoli, reflected 0x82f63b78): the NX header's check (SPEC §2).
uint32_t crc32c(const uint8_t* p, size_t n) {
    static uint32_t table[256];
    static const bool init = [] {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? (c >> 1) ^ 0x82f63b78u : c >> 1;
            table[i] = c;
        }
        return true;
    }();
    (void)init;
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; i++) c = table[(c ^ p[i]) & 0xff] ^ (c >> 8);
    return c ^ 0xffffffffu;
}

bool in_range(uint64_t off, uint64_t n, uint64_t size) { return off <= size && n <= size - off; }


// ---- NUP (a55uka/nup SPEC.md 1.0-draft) -------------------------------------------------------------------------

// Superblock, 0x80 bytes at 0.
constexpr size_t kNupHeader = 0x80, kNupTocOffset = 0x08, kNupTocSize = 0x10, kNupTocSha = 0x18, kNupFileSize = 0x40,
                 kNupPackageCount = 0x48, kNupFlags = 0x4C;
// TOC, at toc_offset: header 0x30 bytes, then packages (0x40), dirs (0x18), files (0x50), children (u32).
constexpr size_t kTocHeader = 0x30, kPkgSize = 0x40, kDirSize = 0x18, kFileSize = 0x50;
constexpr uint32_t kAbsent = 0xFFFFFFFFu;
enum NupKind : uint8_t { kNupBase = 0, kNupUpdate = 1, kNupAddon = 2 };

class Nup : public Archive {
public:
    bool load(const std::string& path, std::string& error) {
        format = "NUP";
        if (!in_.open(path)) return error = "cannot be read", false;
        uint8_t h[kNupHeader];
        if (!in_.read(0, h, sizeof h) || std::memcmp(h, "NUP\x01", 4) != 0) return error = "no NUP header", false;
        if (rd32(h + 4) != (1u << 16 | kNupHeader)) return error = "an NUP header of another version", false;
        if (rd32(h + kNupFlags) != 0) return error = "NUP flags this reader does not know", false;
        if (rd64(h + kNupFileSize) != in_.size)
            return error = "its size is not the one its header gives (a copy cut short?)", false;
        const uint64_t toc_off = rd64(h + kNupTocOffset), toc_size = rd64(h + kNupTocSize);
        if (toc_off != kNupHeader || toc_size < kTocHeader || toc_size > (1ull << 31) ||
            !in_.read(toc_off, toc_, toc_size))
            return error = "its table of contents cannot be read", false;
        if (!sha_is(toc_.data(), toc_.size(), h + kNupTocSha)) return error = "its table of contents is damaged", false;
        const uint8_t* t = toc_.data();
        if (std::memcmp(t, "TOC\x01", 4) != 0 || rd32(t + 4) != rd32(h + kNupPackageCount))
            return error = "its table of contents is not one", false;
        const uint64_t pkgs = rd32(t + 4), dirs = rd64(t + 0x08), files = rd64(t + 0x10);
        pool_ = rd64(t + 0x18), pool_size_ = rd64(t + 0x20);
        if (pkgs == 0 || pkgs > 65536 || dirs > (1u << 28) || files > (1u << 28) ||
            !in_range(pool_, pool_size_, toc_.size()))
            return error = "its table of contents is damaged", false;
        dir_off_ = kTocHeader + pkgs * kPkgSize;
        file_off_ = dir_off_ + dirs * kDirSize;
        child_off_ = file_off_ + files * kFileSize;
        if (child_off_ > toc_.size()) return error = "its table of contents is damaged", false;
        dirs_ = dirs, files_ = files, children_ = (toc_.size() - child_off_) / 4;

        struct Pkg {
            uint64_t title;
            uint32_t exefs, romfs, version;
            uint8_t kind;
        };
        std::vector<Pkg> game;
        for (uint64_t i = 0; i < pkgs; i++) {
            const uint8_t* p = t + kTocHeader + i * kPkgSize;
            const Pkg k{rd64(p), rd32(p + 0x0C), rd32(p + 0x10), rd32(p + 0x14), p[0x18]};
            if (k.title == kAcnhProgramId && (k.kind == kNupBase || k.kind == kNupUpdate)) {
                game.push_back(k);
            } else if (k.kind == kNupAddon && (k.title & ~0xFFFull) == kAocBase) {
                ArchiveAddon a;
                a.title_id = k.title;
                if (k.romfs != kAbsent && !walk(k.romfs, "", a.romfs, 0, error)) return false;
                addons.push_back(std::move(a));
            } else if (std::find(other_titles.begin(), other_titles.end(), k.title) == other_titles.end()) {
                other_titles.push_back(k.title);
            }
        }
        // The base first, then the updates oldest first: each shadows the paths before it.
        std::stable_sort(game.begin(), game.end(), [](const Pkg& a, const Pkg& b) {
            return a.kind != b.kind ? a.kind < b.kind : a.version < b.version;
        });
        std::map<std::string, ArchiveFile> rom;
        const Pkg* exe = nullptr;
        for (const Pkg& k : game) {
            has_game = true;
            if (k.kind == kNupBase) has_base = true, base_version = k.version;
            if (k.kind == kNupUpdate) updates++, update_version = k.version;
            if (k.exefs != kAbsent) exe = &k;
            if (k.romfs == kAbsent) continue;
            std::vector<ArchiveFile> v;
            if (!walk(k.romfs, "", v, 0, error)) return false;
            for (ArchiveFile& f : v) rom[f.path] = std::move(f);
        }
        for (auto& [p, f] : rom) romfs.push_back(std::move(f));
        if (exe && !walk(exe->exefs, "", exefs, 0, error)) return false;
        return true;
    }

protected:
    bool stream(const ArchiveFile& f, const Sink& sink, std::string& error) override {
        const uint8_t* r = toc_.data() + file_off_ + f.ref * kFileSize;
        const uint64_t size = rd64(r + 0x08), off = rd64(r + 0x10), stored = rd64(r + 0x18);
        const uint8_t codec = r[0x40];
        if (!in_range(off, stored, in_.size)) return error = f.path + ": its data lies past the end of the file", false;
        std::vector<uint8_t> buf(1 << 20);
        if (codec == 0) {
            if (stored != size) return error = f.path + ": damaged (stored size)", false;
            for (uint64_t at = 0; at < size;) {
                const size_t n = size_t(std::min<uint64_t>(buf.size(), size - at));
                if (!in_.read(off + at, buf.data(), n)) return error = f.path + ": cannot be read", false;
                if (!sink(buf.data(), n)) return true;
                at += n;
            }
            return true;
        }
        if (codec != 1) return error = f.path + ": compressed in a way this reader does not know (" +
                                       std::to_string(codec) + ")", false;
        // One zstd frame (SPEC §4.2), unpacked as it is read.
        std::unique_ptr<ZSTD_DStream, size_t (*)(ZSTD_DStream*)> z(ZSTD_createDStream(), ZSTD_freeDStream);
        ZSTD_initDStream(z.get());
        std::vector<uint8_t> out(ZSTD_DStreamOutSize());
        uint64_t got = 0;
        size_t last = 1;
        for (uint64_t at = 0; at < stored;) {
            const size_t n = size_t(std::min<uint64_t>(buf.size(), stored - at));
            if (!in_.read(off + at, buf.data(), n)) return error = f.path + ": cannot be read", false;
            at += n;
            ZSTD_inBuffer src{buf.data(), n, 0};
            bool more;
            do {  // a full output buffer may leave more to flush (last: 0 once the frame is whole)
                ZSTD_outBuffer dst{out.data(), out.size(), 0};
                last = ZSTD_decompressStream(z.get(), &dst, &src);
                if (ZSTD_isError(last)) return error = f.path + ": damaged (" + ZSTD_getErrorName(last) + ")", false;
                got += dst.pos;
                if (got > size) return error = f.path + ": damaged (unpacks to more than its size)", false;
                if (last == 0 && src.pos < src.size) return error = f.path + ": damaged (data after its frame)", false;
                if (dst.pos && !sink(out.data(), dst.pos)) return true;
                more = src.pos < src.size || (dst.pos == dst.size && last != 0);
            } while (more);
        }
        if (last != 0 || got != size) return error = f.path + ": damaged (cut short)", false;
        return true;
    }

private:
    bool name(uint32_t off, uint32_t len, std::string& out) const {
        if (len == 0 || !in_range(off, len, pool_size_)) return false;
        out.assign(reinterpret_cast<const char*>(toc_.data() + pool_ + off), len);
        return plain_name(out);
    }
    bool walk(uint64_t dir, const std::string& prefix, std::vector<ArchiveFile>& out, int depth, std::string& error) {
        if (dir >= dirs_ || depth > kMaxDepth) return error = "its table of contents is damaged (a folder)", false;
        const uint8_t* d = toc_.data() + dir_off_ + dir * kDirSize;
        const uint64_t first = rd32(d + 0x08), count = rd32(d + 0x0C);
        if (!in_range(first, count, children_)) return error = "its table of contents is damaged (a folder)", false;
        for (uint64_t i = 0; i < count; i++) {
            const uint64_t c = rd32(toc_.data() + child_off_ + (first + i) * 4);
            std::string n;
            if (c < dirs_) {
                const uint8_t* cd = toc_.data() + dir_off_ + c * kDirSize;
                if (!name(rd32(cd), rd32(cd + 4), n)) return error = "its table of contents is damaged (a name)", false;
                if (!walk(c, prefix + n + "/", out, depth + 1, error)) return false;
            } else if (c - dirs_ < files_) {
                const uint8_t* r = toc_.data() + file_off_ + (c - dirs_) * kFileSize;
                if (!name(rd32(r), rd32(r + 4), n)) return error = "its table of contents is damaged (a name)", false;
                ArchiveFile f;
                f.path = prefix + n, f.size = rd64(r + 0x08), f.ref = c - dirs_;
                std::memcpy(f.sha256, r + 0x20, 32);
                out.push_back(std::move(f));
            } else {
                return error = "its table of contents is damaged (a folder's child)", false;
            }
        }
        return true;
    }

    In in_;
    std::vector<uint8_t> toc_;
    uint64_t pool_ = 0, pool_size_ = 0, dir_off_ = 0, file_off_ = 0, child_off_ = 0, dirs_ = 0, files_ = 0,
             children_ = 0;
};

// ---- NX (fab918/nxformat docs/SPEC.md) --------------------------------------------------------------------------

// NxHeader: two 256-byte slots, at 0 and 4096; the valid one of the higher generation. Offsets absolute.
constexpr size_t kNxSlot = 256, kNxSlotB = 4096;
constexpr size_t kHMajor = 4, kHHeaderSize = 8, kHCatalogOff = 24, kHCatalogSize = 32, kHManifestOff = 72,
                 kHManifestSize = 80, kHIndexOff = 88, kHBlockCount = 96, kHIntegrityOff = 104, kHIntegritySize = 112,
                 kHCatalogSha = 120, kHManifestSha = 152, kHIndexSha = 184, kHGeneration = 216, kHCrc = 252;
// NxCatalogHeader (128 bytes, "NXCT"); table offsets relative to the Catalog.
constexpr size_t kCAppCount = 20, kCSnapCount = 28, kCAppTable = 48, kCSnapTable = 64;
constexpr size_t kAppSize = 80, kSnapSize = 120;
// NxManifestHeader (96 bytes, "NXMF"); offsets relative to the Manifest.
constexpr size_t kMDirCount = 16, kMFileCount = 20, kMEntryCount = 24, kMRefCount = 28, kMDirTable = 32,
                 kMFileTable = 40, kMEntryTable = 48, kMRefTable = 56;
constexpr size_t kNxDirSize = 16, kNxEntrySize = 24, kNxFileSize = 64, kNxBlockSize = 24;
enum NxType : uint8_t { kNxBase = 0, kNxUpdate = 1, kNxDlc = 2, kNxStandaloneUpdate = 3 };

class Nx : public Archive {
public:
    bool load(const std::string& path, std::string& error) {
        format = "NX";
        if (!in_.open(path)) return error = "cannot be read", false;
        uint8_t slot[2][kNxSlot];
        int best = -1;
        for (int i = 0; i < 2; i++) {
            const uint8_t* s = slot[i];
            if (!in_.read(i ? kNxSlotB : 0, slot[i], kNxSlot) || std::memcmp(s, "NXAR", 4) != 0 ||
                rd32(s + kHCrc) != crc32c(s, kHCrc) || (s[kHMajor] | s[kHMajor + 1]) != 0 ||
                rd32(s + kHHeaderSize) != kNxSlot)
                continue;
            if (best < 0 || rd64(s + kHGeneration) > rd64(slot[best] + kHGeneration)) best = i;
        }
        if (best < 0) return error = "no NX header (or both copies of it are damaged)", false;
        const uint8_t* h = slot[best];

        if (rd64(h + kHCatalogSize) > (16u << 20) || !in_.read(rd64(h + kHCatalogOff), cat_, rd64(h + kHCatalogSize)) ||
            cat_.size() < 128 || !sha_is(cat_.data(), cat_.size(), h + kHCatalogSha) || std::memcmp(cat_.data(), "NXCT", 4))
            return error = "its catalog is damaged", false;
        if (rd64(h + kHManifestSize) > (1ull << 31) ||
            !in_.read(rd64(h + kHManifestOff), man_, rd64(h + kHManifestSize)) || man_.size() < 96 ||
            !sha_is(man_.data(), man_.size(), h + kHManifestSha) || std::memcmp(man_.data(), "NXMF", 4))
            return error = "its manifest is damaged", false;
        const uint64_t blocks = rd64(h + kHBlockCount), isize = rd64(h + kHIntegritySize);
        std::vector<uint8_t> integrity;
        if (blocks > (1u << 26) || isize > (1ull << 31) || !in_.read(rd64(h + kHIndexOff), index_, blocks * kNxBlockSize) ||
            !in_.read(rd64(h + kHIntegrityOff), integrity, isize))
            return error = "its block index is damaged", false;
        {  // index_sha256: the block index then the integrity table (SPEC §3)
            Sha256 sh;
            sh.update(index_.data(), index_.size());
            sh.update(integrity.data(), integrity.size());
            uint8_t d[32];
            sh.final(d);
            if (std::memcmp(d, h + kHIndexSha, 32) != 0) return error = "its block index is damaged", false;
        }

        const uint8_t* m = man_.data();
        dirs_ = rd32(m + kMDirCount), files_ = rd32(m + kMFileCount), entries_ = rd32(m + kMEntryCount),
        refs_ = rd32(m + kMRefCount);
        dir_off_ = rd64(m + kMDirTable), file_off_ = rd64(m + kMFileTable), entry_off_ = rd64(m + kMEntryTable),
        ref_off_ = rd64(m + kMRefTable);
        if (!in_range(dir_off_, dirs_ * kNxDirSize, man_.size()) || !in_range(file_off_, files_ * kNxFileSize, man_.size()) ||
            !in_range(entry_off_, entries_ * kNxEntrySize, man_.size()) || !in_range(ref_off_, refs_ * 4, man_.size()))
            return error = "its manifest is damaged", false;

        const uint8_t* c = cat_.data();
        const uint64_t apps = rd32(c + kCAppCount), snaps = rd32(c + kCSnapCount);
        const uint64_t app_off = rd64(c + kCAppTable), snap_off = rd64(c + kCSnapTable);
        if (!in_range(app_off, apps * kAppSize, cat_.size()) || !in_range(snap_off, snaps * kSnapSize, cat_.size()))
            return error = "its catalog is damaged", false;
        const uint8_t* game = nullptr;  // the snapshot ACNH is taken from
        for (uint64_t a = 0; a < apps; a++) {
            const uint8_t* ap = c + app_off + a * kAppSize;
            const uint64_t id = rd64(ap);
            if (id != kAcnhProgramId) {
                other_titles.push_back(id);
                continue;
            }
            const uint64_t first = rd32(ap + 20), count = rd32(ap + 24);
            if (!in_range(first, count, snaps)) return error = "its catalog is damaged", false;
            for (uint64_t i = first; i < first + count; i++) {
                const uint8_t* s = c + snap_off + i * kSnapSize;
                const uint8_t type = s[4];
                const uint32_t version = rd32(s + 8);
                if (type == kNxBase) {
                    has_game = has_base = true, base_version = version;
                    if (!game || game[4] == kNxBase) game = s;
                } else if (type == kNxUpdate || type == kNxStandaloneUpdate) {
                    has_game = true, updates++;
                    if (version >= update_version) update_version = version, game = s;
                } else if (type == kNxDlc) {
                    ArchiveAddon ad;
                    if (s[5] & 2) ad.title_id = rd64(s + 32);  // ADDON_TITLE_ID
                    std::vector<ArchiveFile> ex;
                    if (!tree(rd32(s + 12), ex, ad.romfs, error)) return false;
                    if (ad.romfs.empty() && unreadable.empty())
                        unreadable = "its add-on content is not kept as plain files (romfs/): it holds the packages "
                                     "themselves (NCA), which Project Horizons does not read";
                    addons.push_back(std::move(ad));
                }
            }
        }
        if (game) {
            if (!tree(rd32(game + 12), exefs, romfs, error)) return false;
            if (exefs.empty() && romfs.empty())
                unreadable = "its game is not kept as plain files (exefs/ and romfs/): it holds the packages "
                             "themselves (NCA), which Project Horizons does not read. Pack it again from the extracted "
                             "ExeFS and RomFS";
        }
        return true;
    }

protected:
    bool stream(const ArchiveFile& f, const Sink& sink, std::string& error) override {
        const uint8_t* r = man_.data() + file_off_ + f.ref * kNxFileSize;
        const uint64_t size = rd64(r), first = rd32(r + 8), count = rd32(r + 12);
        const unsigned log2 = r[16];
        if (log2 < 16 || log2 > 20 || !in_range(first, count, refs_) || count != (size + (1ull << log2) - 1) >> log2)
            return error = f.path + ": damaged (its blocks)", false;
        const uint64_t chunk = 1ull << log2;
        std::vector<uint8_t> raw, out;
        for (uint64_t n = 0; n < count; n++) {
            const uint64_t id = rd32(man_.data() + ref_off_ + (first + n) * 4);
            if (id * kNxBlockSize >= index_.size()) return error = f.path + ": damaged (a block)", false;
            const uint8_t* b = index_.data() + id * kNxBlockSize;
            const uint64_t off = rd64(b), stored = rd32(b + 8), logical = rd32(b + 12);
            const uint8_t codec = b[16];
            if (logical != std::min(chunk, size - n * chunk) || stored == 0 || stored > (1u << 20) + (64u << 10) ||
                !in_.read(off, raw, stored))
                return error = f.path + ": damaged (a block)", false;
            if (codec == 0) {
                if (stored != logical) return error = f.path + ": damaged (a block)", false;
                if (!sink(raw.data(), raw.size())) return true;
                continue;
            }
            if (codec != 1) return error = f.path + ": compressed in a way this reader does not know", false;
            out.resize(size_t(logical));
            const size_t got = ZSTD_decompress(out.data(), out.size(), raw.data(), raw.size());
            if (ZSTD_isError(got) || got != logical) return error = f.path + ": damaged (a block)", false;
            if (!sink(out.data(), out.size())) return true;
        }
        return true;
    }

private:
    // The exefs/ and romfs/ below a snapshot's root.
    bool tree(uint64_t root, std::vector<ArchiveFile>& ex, std::vector<ArchiveFile>& rom, std::string& error) {
        std::vector<std::pair<std::string, uint64_t>> top;
        if (!children(root, top, error)) return false;
        for (const auto& [n, e] : top) {
            const uint8_t* en = man_.data() + entry_off_ + e * kNxEntrySize;
            if (en[16] != 1 || (n != "exefs" && n != "romfs")) continue;
            if (!walk(rd32(en + 12), "", n == "exefs" ? ex : rom, 0, error)) return false;
        }
        return true;
    }
    bool children(uint64_t dir, std::vector<std::pair<std::string, uint64_t>>& out, std::string& error) {
        if (dir >= dirs_) return error = "its manifest is damaged (a folder)", false;
        const uint8_t* d = man_.data() + dir_off_ + dir * kNxDirSize;
        const uint64_t first = rd32(d), count = rd32(d + 4);
        if (!in_range(first, count, entries_)) return error = "its manifest is damaged (a folder)", false;
        for (uint64_t i = first; i < first + count; i++) {
            const uint8_t* e = man_.data() + entry_off_ + i * kNxEntrySize;
            const uint64_t off = rd64(e), len = rd32(e + 8);
            if (len == 0 || !in_range(off, len, man_.size())) return error = "its manifest is damaged (a name)", false;
            std::string n(reinterpret_cast<const char*>(man_.data() + off), size_t(len));
            if (!plain_name(n))
                return error = "its manifest is damaged (a name)", false;
            out.push_back({std::move(n), i});
        }
        return true;
    }
    bool walk(uint64_t dir, const std::string& prefix, std::vector<ArchiveFile>& out, int depth, std::string& error) {
        if (depth > kMaxDepth) return error = "its manifest is damaged (folders too deep)", false;
        std::vector<std::pair<std::string, uint64_t>> kids;
        if (!children(dir, kids, error)) return false;
        for (const auto& [n, i] : kids) {
            const uint8_t* e = man_.data() + entry_off_ + i * kNxEntrySize;
            const uint64_t target = rd32(e + 12);
            if (e[16] == 1) {
                if (!walk(target, prefix + n + "/", out, depth + 1, error)) return false;
            } else if (e[16] == 2 && target < files_) {
                const uint8_t* r = man_.data() + file_off_ + target * kNxFileSize;
                ArchiveFile f;
                f.path = prefix + n, f.size = rd64(r), f.ref = target;
                std::memcpy(f.sha256, r + 20, 32);
                out.push_back(std::move(f));
            } else {
                return error = "its manifest is damaged (an entry)", false;
            }
        }
        return true;
    }

    In in_;
    std::vector<uint8_t> cat_, man_, index_;
    uint64_t dirs_ = 0, files_ = 0, entries_ = 0, refs_ = 0, dir_off_ = 0, file_off_ = 0, entry_off_ = 0, ref_off_ = 0;
};

}  // namespace

bool is_archive(const std::string& name) {
    const std::string l = lower(name);
    auto ends = [&](const char* e) {
        const size_t n = std::strlen(e);
        return l.size() > n && l.compare(l.size() - n, n, e) == 0;
    };
    return ends(".nx") || ends(".nup");
}

std::unique_ptr<Archive> Archive::open(const std::string& path, std::string& error) {
    char magic[4] = {};
    if (FILE* f = open_file(u8(path), "rb")) {
        const size_t n = std::fread(magic, 1, 4, f);
        std::fclose(f);
        if (n != 4) return error = "too short to be an NX or NUP file", nullptr;
    } else {
        return error = "cannot be read", nullptr;
    }
    if (std::memcmp(magic, "NUP\x01", 4) == 0) {
        auto a = std::make_unique<Nup>();
        if (!a->load(path, error)) return nullptr;
        return a;
    }
    if (std::memcmp(magic, "NXAR", 4) == 0) {
        auto a = std::make_unique<Nx>();
        if (!a->load(path, error)) return nullptr;
        return a;
    }
    return error = "neither an NX archive (NXAR) nor an NUP container (NUP)", nullptr;
}

std::unique_ptr<Archive> open_archive(const std::vector<std::string>& paths, const std::string& prod_keys,
                                      const std::string& title_keys, std::string& error) {
    if (paths.size() == 1 && is_archive(paths[0])) return Archive::open(paths[0], error);
    return open_packages(paths, prod_keys, title_keys, error);
}

bool Archive::read_head(const ArchiveFile& f, size_t n, std::vector<uint8_t>& out, std::string& error) {
    out.clear();
    return stream(f, [&](const uint8_t* p, size_t k) {
        out.insert(out.end(), p, p + std::min(k, n - out.size()));
        return out.size() < n;
    }, error);
}

bool Archive::extract(const ArchiveFile& f, const std::string& to, std::string& error, const std::atomic<bool>* cancel,
                      const std::function<void(uint64_t)>& progress) {
    const fs::path p = u8(to);
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    FILE* o = open_file(p, "wb");
    if (!o) return error = "cannot write " + to, false;
    Sha256 h;
    uint64_t done = 0;
    bool wrote = true, stopped = false;
    const bool ok = stream(f, [&](const uint8_t* d, size_t k) {
        if (cancel && *cancel) return stopped = true, false;
        if (std::fwrite(d, 1, k, o) != k) return wrote = false;
        h.update(d, k);
        done += k;
        if (progress) progress(done);
        return true;
    }, error);
    wrote = std::fclose(o) == 0 && wrote;
    uint8_t d[32];
    h.final(d);
    if (ok && stopped) error = "cancelled";
    else if (ok && !wrote) error = "cannot write " + to + " (is the disk full?)";
    else if (ok && done != f.size) error = f.path + ": damaged (cut short)";
    else if (ok && f.has_sha256 && std::memcmp(d, f.sha256, 32) != 0) error = f.path + ": damaged (its SHA-256 is not the one recorded)";
    else if (ok) return true;
    fs::remove(p, ec);
    return false;
}

}  // namespace nx::prepare
