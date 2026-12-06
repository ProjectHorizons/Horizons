// NSP and XCI readers (archive.h): the packages decrypted as they are read, with the player's own keys. Layouts and
// crypto as hactool and DevYukine/rom-converto read them (crates/rom-converto-lib/src/nintendo/nx): an NSP is a PFS0
// of NCAs and tickets; an XCI an HFS0 whose "secure" partition is one. An NCA's 0xC00-byte header is AES-128-XTS
// (0x200-byte sectors, the sector number big-endian), its sections AES-128-CTR under the title key (a ticket's or
// title.keys', decrypted with titlekek_XX) or the key area's third key (key_area_key_application_XX). An update's
// RomFS is the base's patched (BKTR): an indirect table maps it onto the base's section and the patch's, an AesCtrEx
// table gives the counter's generation of each run of the patch.
// Every offset and size is checked before it is used: the files are the player's, and a damaged one is refused.
#include "archive.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>

#include <mbedtls/aes.h>

#include "inputs.h"
#include "io_util.h"

namespace nx::prepare {

using namespace detail;

namespace {

using Key = std::array<uint8_t, 16>;
constexpr uint64_t kAocBase = kAcnhProgramId + 0x1000;  // add-ons: 01006F8002327xxx
constexpr uint64_t kUpdateId = kAcnhProgramId + 0x800;
constexpr int kMaxDepth = 64;
constexpr uint64_t kMaxTable = 256ull << 20;  // the most of a table (PFS0, RomFS, bucket tree) read whole

bool in_range(uint64_t off, uint64_t n, uint64_t size) { return off <= size && n <= size - off; }

std::string hex(const uint8_t* p, size_t n) {
    static const char d[] = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++) s += d[p[i] >> 4], s += d[p[i] & 15];
    return s;
}

bool unhex(const std::string& s, uint8_t* out, size_t n) {
    if (s.size() != 2 * n) return false;
    auto v = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    for (size_t i = 0; i < n; i++) {
        const int a = v(s[2 * i]), b = v(s[2 * i + 1]);
        if (a < 0 || b < 0) return false;
        out[i] = uint8_t(a << 4 | b);
    }
    return true;
}

// ---- keys -------------------------------------------------------------------------------------------------------

struct Keys {
    std::array<uint8_t, 32> header{};
    bool has_header = false;
    std::map<int, Key> kak, titlekek;  // key_area_key_application_XX, titlekek_XX
    std::map<Key, Key> title;          // rights id -> title key (encrypted with titlekek_XX), title.keys' and tickets'
};

// "name = value" lines (Lockpick's prod.keys and title.keys), names in any case, '#' and ';' comments.
bool key_lines(const std::string& path, const std::function<bool(const std::string&, const std::string&)>& line,
               std::string& error) {
    FILE* f = open_file(u8(path), "rb");
    if (!f) return error = path + " cannot be read", false;
    std::string text;
    char buf[65536];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0 && text.size() < (64u << 20);) text.append(buf, n);
    std::fclose(f);
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);
    size_t bad = 0;
    for (size_t a = 0; a < text.size();) {
        size_t b = text.find('\n', a);
        if (b == std::string::npos) b = text.size();
        std::string l = text.substr(a, b - a);
        a = b + 1;
        if (const size_t c = l.find_first_of("#;"); c != std::string::npos) l.resize(c);
        std::string k, v;
        bool eq = false;
        for (char ch : l) {
            if (ch == ' ' || ch == '\t' || ch == '\r') continue;
            if (ch == '=' && !eq) eq = true;
            else (eq ? v : k) += ch;
        }
        if (k.empty() && v.empty()) continue;
        if (!eq || !line(lower(k), lower(v))) bad++;
    }
    if (bad) return error = path + " is not a keys file (" + std::to_string(bad) + " line(s) not \"name = key\")", false;
    return true;
}

bool load_keys(const std::string& prod, const std::string& title, Keys& k, std::string& error) {
    if (prod.empty()) return error = "the NSP and XCI files are encrypted: choose your prod.keys", false;
    const bool ok = key_lines(prod, [&](const std::string& n, const std::string& v) {
        Key key;
        auto indexed = [&](const char* prefix, std::map<int, Key>& to) {
            const size_t p = std::strlen(prefix);
            if (n.compare(0, p, prefix) != 0 || n.size() != p + 2) return false;
            uint8_t i;
            if (!unhex(n.substr(p), &i, 1) || !unhex(v, key.data(), 16)) return false;
            return to[i] = key, true;
        };
        if (n == "header_key") return k.has_header = unhex(v, k.header.data(), 32);
        if (indexed("key_area_key_application_", k.kak) || indexed("titlekek_", k.titlekek)) return true;
        return v.size() % 2 == 0;  // the other keys: hex of any length, not used here
    }, error);
    if (!ok) return false;
    if (!k.has_header) return error = prod + " has no header_key: dump your keys again (Lockpick_RCM)", false;
    if (title.empty()) return true;
    return key_lines(title, [&](const std::string& n, const std::string& v) {
        Key r, t;
        if (!unhex(n, r.data(), 16) || !unhex(v, t.data(), 16)) return false;
        return k.title[r] = t, true;
    }, error);
}

// ---- storages: byte ranges read at offsets ------------------------------------------------------------------------

class Storage {
public:
    virtual ~Storage() = default;
    // false when [off, off+n) is not all inside, or the file cannot be read
    virtual bool read(uint64_t off, uint8_t* p, size_t n) = 0;
    uint64_t size = 0;
};
using StorageP = std::shared_ptr<Storage>;

class FileStorage : public Storage {
public:
    ~FileStorage() override {
        if (f_) std::fclose(f_);
    }
    bool open(const std::string& path) {
        f_ = open_file(u8(path), "rb");
        std::error_code ec;
        size = f_ ? uint64_t(fs::file_size(u8(path), ec)) : 0;
        return f_ && !ec;
    }
    bool read(uint64_t off, uint8_t* p, size_t n) override {
        if (!in_range(off, n, size)) return false;
#ifdef _WIN32
        if (_fseeki64(f_, int64_t(off), SEEK_SET) != 0) return false;
#else
        if (fseeko(f_, off_t(off), SEEK_SET) != 0) return false;
#endif
        return std::fread(p, 1, n, f_) == n;
    }

private:
    FILE* f_ = nullptr;
};

class SubStorage : public Storage {
public:
    SubStorage(StorageP base, uint64_t at, uint64_t n) : base_(std::move(base)), at_(at) { size = n; }
    bool read(uint64_t off, uint8_t* p, size_t n) override {
        return in_range(off, n, size) && base_->read(at_ + off, p, n);
    }

private:
    StorageP base_;
    uint64_t at_;
};

bool read_vec(Storage& s, uint64_t off, uint64_t n, std::vector<uint8_t>& out) {
    if (n > kMaxTable) return false;
    out.resize(size_t(n));
    return s.read(off, out.data(), size_t(n));
}

// One CTR-encrypted run of an NCA section, offsets in the NCA (the counter's low half is the NCA offset / 16), and the
// counter's high half.
struct CtrRun {
    uint64_t start, end;
    uint8_t iv[8];
};

void make_iv(uint32_t hi, uint32_t lo, uint8_t iv[8]) {
    for (int i = 0; i < 4; i++) iv[i] = uint8_t(hi >> (24 - 8 * i)), iv[4 + i] = uint8_t(lo >> (24 - 8 * i));
}

// An NCA section, decrypted as it is read: `size` bytes at `start` in the NCA.
class SectionStorage : public Storage {
public:
    SectionStorage(StorageP nca, uint64_t start, uint64_t n, const Key& key, std::vector<CtrRun> runs)
        : nca_(std::move(nca)), start_(start), runs_(std::move(runs)) {
        size = n;
        mbedtls_aes_init(&aes_);
        mbedtls_aes_setkey_enc(&aes_, key.data(), 128);
    }
    ~SectionStorage() override { mbedtls_aes_free(&aes_); }
    bool read(uint64_t off, uint8_t* p, size_t n) override {
        if (!in_range(off, n, size)) return false;
        if (runs_.empty()) return nca_->read(start_ + off, p, n);
        // whole AES blocks (the section's size is whole sectors)
        const uint64_t a = off & ~15ull, e = std::min<uint64_t>((off + n + 15) & ~15ull, size);
        buf_.resize(size_t(e - a));
        if (!nca_->read(start_ + a, buf_.data(), buf_.size())) return false;
        const uint64_t pos = start_ + a, end = start_ + e;
        auto it = std::partition_point(runs_.begin(), runs_.end(), [&](const CtrRun& r) { return r.end <= pos; });
        for (; it != runs_.end() && it->start < end; ++it) {
            const uint64_t s = std::max(it->start, pos), t = std::min(it->end, end);
            uint8_t ctr[16], stream[16];
            std::memcpy(ctr, it->iv, 8);
            for (int i = 0; i < 8; i++) ctr[8 + i] = uint8_t((s >> 4) >> (56 - 8 * i));
            size_t nc = 0;
            uint8_t* d = buf_.data() + (s - pos);
            mbedtls_aes_crypt_ctr(&aes_, size_t(t - s), &nc, ctr, stream, d, d);
        }
        std::memcpy(p, buf_.data() + (off - a), n);
        return true;
    }

private:
    StorageP nca_;
    uint64_t start_;
    std::vector<CtrRun> runs_;
    mbedtls_aes_context aes_;
    std::vector<uint8_t> buf_;
};

// ---- bucket trees (BKTR) ----------------------------------------------------------------------------------------

constexpr size_t kNode = 0x4000, kNodeHeader = 0x10;

// L2 nodes between the L1 node and the entry nodes (FS's BucketTree::GetNodeL2Count, as rom-converto has it).
uint64_t l2_nodes(uint64_t sets) {
    const uint64_t per = (kNode - kNodeHeader) / 8;
    if (sets <= per) return 0;
    const uint64_t l2 = (sets + per - 1) / per;
    return (sets - (per - (l2 - 1)) + per - 1) / per;
}

uint64_t bucket_size(uint32_t count, size_t esize) {
    const uint64_t per = (kNode - kNodeHeader) / esize, sets = (count + per - 1) / per;
    return (1 + l2_nodes(sets) + sets) * kNode;
}

// The entries of a bucket tree table (an L1 node, its L2 nodes, then one node per entry set: {index, count, end}
// and `count` entries of `esize` bytes), in order, each starting with its u64 offset; `end`: the L1 node's end offset.
bool bucket_entries(const std::vector<uint8_t>& t, uint32_t count, size_t esize, std::vector<const uint8_t*>& out,
                    uint64_t& end) {
    const uint64_t per = (kNode - kNodeHeader) / esize, sets = (uint64_t(count) + per - 1) / per;
    if (count == 0 || t.size() < bucket_size(count, esize)) return false;
    const uint64_t first = (1 + l2_nodes(sets)) * kNode;
    for (uint64_t s = 0; s < sets; s++) {
        const uint8_t* node = t.data() + first + s * kNode;
        const uint32_t n = rd32(node + 4);
        if (n == 0 || n > per || out.size() + n > count) return false;
        for (uint32_t i = 0; i < n; i++) out.push_back(node + kNodeHeader + i * esize);
    }
    if (out.size() != count || rd64(out[0]) != 0) return false;
    for (size_t i = 1; i < out.size(); i++)
        if (rd64(out[i]) <= rd64(out[i - 1])) return false;
    end = rd64(t.data() + 8);
    return end > rd64(out.back());
}

// An update's RomFS section: its indirect table's ranges, each read from the base's section (0) or the patch's (1).
class IndirectStorage : public Storage {
public:
    struct Entry {
        uint64_t virt, phys;
        uint32_t which;
    };
    IndirectStorage(StorageP base, StorageP patch, std::vector<Entry> e, uint64_t n)
        : s_{std::move(base), std::move(patch)}, e_(std::move(e)) {
        size = n;
    }
    bool read(uint64_t off, uint8_t* p, size_t n) override {
        if (!in_range(off, n, size)) return false;
        while (n) {
            auto it = std::partition_point(e_.begin(), e_.end(), [&](const Entry& x) { return x.virt <= off; }) - 1;
            const uint64_t end = it + 1 == e_.end() ? size : (it + 1)->virt;
            const size_t take = size_t(std::min<uint64_t>(end - off, n));
            if (!s_[it->which]->read(it->phys + (off - it->virt), p, take)) return false;
            off += take, p += take, n -= take;
        }
        return true;
    }

private:
    StorageP s_[2];
    std::vector<Entry> e_;
};

// ---- NCA --------------------------------------------------------------------------------------------------------

constexpr size_t kNcaHeader = 0xC00;
enum : uint8_t { kProgram = 0, kMeta = 1, kPublicData = 5 };
enum : uint8_t { kEncNone = 1, kEncCtr = 3, kEncCtrEx = 4 };
enum : uint8_t { kFsRomfs = 0, kFsPfs0 = 1 };

struct Nca {
    std::string name;  // "<file>: <entry>", for the errors
    StorageP raw;
    std::array<uint8_t, kNcaHeader> h{};
    uint8_t type = 0;
    uint64_t title = 0;
    Key key{};
    bool keyed = false;

    const uint8_t* fs(int i) const { return h.data() + 0x400 + i * 0x200; }
    bool present(int i) const { return rd32(h.data() + 0x244 + i * 0x10) > rd32(h.data() + 0x240 + i * 0x10); }
    uint64_t sec_off(int i) const { return uint64_t(rd32(h.data() + 0x240 + i * 0x10)) * 0x200; }
    uint64_t sec_size(int i) const { return uint64_t(rd32(h.data() + 0x244 + i * 0x10)) * 0x200 - sec_off(i); }
    // The first section of this filesystem type, -1 none.
    int find(uint8_t fs_type) const {
        for (int i = 0; i < 4; i++)
            if (present(i) && fs(i)[2] == fs_type) return i;
        return -1;
    }
    // A patch's RomFS: AesCtrEx over an indirect table.
    bool is_patch(int i) const { return fs(i)[4] == kEncCtrEx || rd64(fs(i) + 0x108) != 0; }
};

bool nca_header(const StorageP& raw, const std::string& name, const Keys& k, Nca& n, std::string& error) {
    n.name = name, n.raw = raw;
    std::array<uint8_t, kNcaHeader> enc;
    if (!raw->read(0, enc.data(), enc.size())) return error = name + ": too short to be an NCA", false;
    mbedtls_aes_xts_context x;
    mbedtls_aes_xts_init(&x);
    bool ok = mbedtls_aes_xts_setkey_dec(&x, k.header.data(), 256) == 0;
    for (size_t s = 0; ok && s < kNcaHeader / 0x200; s++) {
        uint8_t tweak[16] = {};
        tweak[15] = uint8_t(s);  // the sector number, big-endian (Nintendo's, not IEEE 1619's little-endian)
        ok = mbedtls_aes_crypt_xts(&x, MBEDTLS_AES_DECRYPT, 0x200, tweak, enc.data() + s * 0x200,
                                   n.h.data() + s * 0x200) == 0;
    }
    mbedtls_aes_xts_free(&x);
    if (!ok || std::memcmp(n.h.data() + 0x200, "NCA3", 4) != 0)
        return error = name + ": its header does not decrypt with this header_key (a wrong prod.keys, or no NCA3)",
               false;
    n.type = n.h[0x205];
    n.title = rd64(n.h.data() + 0x210);
    for (int i = 0; i < 4; i++)
        if (n.present(i) && !in_range(n.sec_off(i), n.sec_size(i), raw->size))
            return error = name + ": a section lies past its end (a copy cut short?)", false;
    return true;
}

// The key of the NCA's sections: the title key (a ticket's or title.keys') or the key area's.
bool nca_key(Nca& n, const Keys& k, std::string& error) {
    if (n.keyed) return true;
    const uint8_t kg = std::max(n.h[0x206], n.h[0x220]), mk = kg ? uint8_t(kg - 1) : 0;
    char idx[3];
    std::snprintf(idx, sizeof idx, "%02x", mk);
    Key rights;
    std::memcpy(rights.data(), n.h.data() + 0x230, 16);
    Key enc;
    mbedtls_aes_context a;
    if (std::any_of(rights.begin(), rights.end(), [](uint8_t b) { return b != 0; })) {
        auto t = k.title.find(rights);
        if (t == k.title.end())
            return error = n.name + ": no title key for rights id " + hex(rights.data(), 16) +
                           " in title.keys (nor in a ticket beside it)", false;
        auto kek = k.titlekek.find(mk);
        if (kek == k.titlekek.end()) return error = "prod.keys has no titlekek_" + std::string(idx) + " (dump it again)", false;
        enc = t->second;
        mbedtls_aes_init(&a);
        mbedtls_aes_setkey_dec(&a, kek->second.data(), 128);
    } else {
        if (n.h[0x207] != 0) return error = n.name + ": its key area is not an application's", false;
        auto kak = k.kak.find(mk);
        if (kak == k.kak.end())
            return error = "prod.keys has no key_area_key_application_" + std::string(idx) + " (dump it again)", false;
        std::memcpy(enc.data(), n.h.data() + 0x300 + 2 * 16, 16);  // the key area's third key: every section's
        mbedtls_aes_init(&a);
        mbedtls_aes_setkey_dec(&a, kak->second.data(), 128);
    }
    mbedtls_aes_crypt_ecb(&a, MBEDTLS_AES_DECRYPT, enc.data(), n.key.data());
    mbedtls_aes_free(&a);
    return n.keyed = true;
}

// Section `i`, decrypted. An AesCtrEx section's runs come from its table, read under the section's own counter.
StorageP section(Nca& n, int i, const Keys& k, std::string& error) {
    if (!nca_key(n, k, error)) return nullptr;
    const uint8_t* f = n.fs(i);
    const uint64_t start = n.sec_off(i), size = n.sec_size(i);
    const std::string where = n.name + " (section " + std::to_string(i) + ")";
    if (rd64(f + 0x178) != 0 && rd64(f + 0x180) != 0)
        return error = where + ": a compressed section, which this reader does not know", nullptr;
    uint8_t iv[8];
    make_iv(rd32(f + 0x144), rd32(f + 0x140), iv);
    CtrRun whole{start, start + size, {}};
    std::memcpy(whole.iv, iv, 8);
    switch (f[4]) {
        case kEncNone: return std::make_shared<SectionStorage>(n.raw, start, size, n.key, std::vector<CtrRun>{});
        case kEncCtr: return std::make_shared<SectionStorage>(n.raw, start, size, n.key, std::vector<CtrRun>{whole});
        case kEncCtrEx: break;
        default: return error = where + ": encrypted in a way this reader does not know (" + std::to_string(f[4]) + ")",
                        nullptr;
    }
    // AesCtrEx: [0, plain_from) by the table's runs, each its generation (or none); the rest (the tables) under the
    // header's counter. With a meta hash layer the plain part starts at the indirect table (rom-converto
    // section_runs).
    const uint64_t ind_off = rd64(f + 0x100), ind_size = rd64(f + 0x108), ex_off = rd64(f + 0x120),
                   ex_size = rd64(f + 0x128), meta_size = rd64(f + 0x1A8);
    const uint32_t ex_count = rd32(f + 0x138);
    const uint64_t plain_from = meta_size && ind_size ? ind_off : ex_off;
    const uint64_t tsize = bucket_size(ex_count, 0x10);
    if (ex_count == 0 || ex_count > (1u << 20) || tsize > ex_size || !in_range(ex_off, ex_size, size) ||
        plain_from > size || plain_from % 16 || ex_off % 16)
        return error = where + ": its AesCtrEx table is damaged", nullptr;
    SectionStorage head(n.raw, start, size, n.key, {whole});
    std::vector<uint8_t> t;
    std::vector<const uint8_t*> e;
    uint64_t end;
    if (!read_vec(head, ex_off, tsize, t) || !bucket_entries(t, ex_count, 0x10, e, end))
        return error = where + ": its AesCtrEx table is damaged (or the title key is wrong)", nullptr;
    std::vector<CtrRun> runs;
    for (size_t j = 0; j < e.size(); j++) {
        const uint64_t a = rd64(e[j]), b = std::min(j + 1 < e.size() ? rd64(e[j + 1]) : plain_from, plain_from);
        if (a % 16) return error = where + ": its AesCtrEx table is damaged", nullptr;
        if (e[j][8] != 0 || a >= b) continue;  // 0: encrypted, 1: plain
        CtrRun r{start + a, start + b, {}};
        make_iv(rd32(f + 0x144), rd32(e[j] + 12), r.iv);
        runs.push_back(r);
    }
    runs.push_back({start + plain_from, start + size, {}});
    std::memcpy(runs.back().iv, iv, 8);
    return std::make_shared<SectionStorage>(n.raw, start, size, n.key, std::move(runs));
}

// The data the section's hash layers cover (a PFS0, a RomFS): its last level (FsHeader.HashData).
bool data_layer(const Nca& n, int i, uint64_t storage_size, uint64_t& off, uint64_t& size, std::string& error) {
    const uint8_t* f = n.fs(i);
    size_t at = 0;
    if (f[3] == 2) {  // HierarchicalSha256
        const uint32_t layers = rd32(f + 0x2C);
        if (layers >= 1 && layers <= 5) at = 0x30 + (layers - 1) * 0x10;
    } else if (f[3] == 3) {  // HierarchicalIntegrity (IVFC)
        const uint32_t levels = rd32(f + 0x14);
        if (levels >= 2 && levels <= 7) at = 0x18 + (levels - 2) * 0x18;
    }
    if (!at) return error = n.name + ": section " + std::to_string(i) + " has hash layers this reader does not know", false;
    off = rd64(f + at), size = rd64(f + at + 8);
    if (!in_range(off, size, storage_size)) return error = n.name + ": section " + std::to_string(i) + " is damaged", false;
    return true;
}

// An update's RomFS section over the base's.
StorageP patched(Nca& base, int bi, Nca& upd, int ui, const Keys& k, std::string& error) {
    StorageP b = section(base, bi, k, error), p = b ? section(upd, ui, k, error) : nullptr;
    if (!p) return nullptr;
    const uint8_t* f = upd.fs(ui);
    const uint64_t ind_off = rd64(f + 0x100), ind_size = rd64(f + 0x108);
    const uint32_t count = rd32(f + 0x118);
    const uint64_t tsize = bucket_size(count, 0x14);
    std::vector<uint8_t> t;
    std::vector<const uint8_t*> raw;
    uint64_t end = 0;
    const std::string bad = upd.name + ": its indirect table is damaged (or the title key is wrong)";
    if (count == 0 || count > (1u << 22) || tsize > ind_size || !in_range(ind_off, ind_size, p->size) ||
        !read_vec(*p, ind_off, tsize, t) || !bucket_entries(t, count, 0x14, raw, end))
        return error = bad, nullptr;
    std::vector<IndirectStorage::Entry> e;
    const uint64_t sizes[2] = {b->size, ind_off};  // the patch's own data lies before its tables
    for (size_t j = 0; j < raw.size(); j++) {
        const IndirectStorage::Entry x{rd64(raw[j]), rd64(raw[j] + 8), rd32(raw[j] + 16)};
        const uint64_t len = (j + 1 < raw.size() ? rd64(raw[j + 1]) : end) - x.virt;
        if (x.which > 1 || !in_range(x.phys, len, sizes[x.which])) return error = bad, nullptr;
        e.push_back(x);
    }
    return std::make_shared<IndirectStorage>(b, p, std::move(e), end);
}

// ---- PFS0, HFS0, RomFS ------------------------------------------------------------------------------------------

struct Entry {
    std::string name;
    uint64_t off, size;  // in the storage
};

// A PFS0 (entries of 0x18 bytes) or HFS0 (0x40) at `at`.
bool partition(Storage& s, uint64_t at, bool hfs, std::vector<Entry>& out, std::string& error) {
    uint8_t h[16];
    if (!s.read(at, h, 16) || std::memcmp(h, hfs ? "HFS0" : "PFS0", 4) != 0)
        return error = hfs ? "no HFS0 partition" : "no PFS0 partition (or the key is wrong)", false;
    const uint64_t count = rd32(h + 4), strs = rd32(h + 8), es = hfs ? 0x40 : 0x18;
    std::vector<uint8_t> t;
    if (count > 65536 || !read_vec(s, at + 16, count * es + strs, t)) return error = "a damaged partition", false;
    const uint64_t data = at + 16 + count * es + strs;
    for (uint64_t i = 0; i < count; i++) {
        const uint8_t* e = t.data() + i * es;
        const uint64_t off = rd64(e), size = rd64(e + 8), name = rd32(e + 16);
        if (name >= strs || !in_range(data, off, s.size) || !in_range(data + off, size, s.size))
            return error = "a damaged partition", false;
        const char* n = reinterpret_cast<const char*>(t.data() + count * es + name);
        const void* z = std::memchr(n, 0, size_t(strs - name));
        std::string s(n, z ? static_cast<const char*>(z) - n : size_t(strs - name));
        if (!plain_name(s)) return error = "a damaged partition", false;
        out.push_back({std::move(s), data + off, size});
    }
    return true;
}

// A RomFS (its 0x50-byte header, directory and file tables) at `at`: its files, '/' between the parts.
bool romfs_files(Storage& s, uint64_t at, uint64_t size, std::vector<Entry>& out, std::string& error) {
    uint8_t h[0x50];
    const std::string bad = "its RomFS is damaged (or the title key is wrong)";
    if (!s.read(at, h, sizeof h) || rd64(h) != 0x50) return error = bad, false;
    const uint64_t dir_off = rd64(h + 0x18), dir_size = rd64(h + 0x20), file_off = rd64(h + 0x38),
                   file_size = rd64(h + 0x40), data = rd64(h + 0x48);
    std::vector<uint8_t> dirs, files;
    if (!in_range(dir_off, dir_size, size) || !in_range(file_off, file_size, size) || data > size ||
        !read_vec(s, at + dir_off, dir_size, dirs) || !read_vec(s, at + file_off, file_size, files))
        return error = bad, false;
    constexpr uint32_t kNone = 0xFFFFFFFFu;
    auto name = [&](const std::vector<uint8_t>& t, uint64_t e, size_t fixed, std::string& n) {
        if (!in_range(e, fixed, t.size())) return false;
        const uint64_t len = rd32(t.data() + e + fixed - 4);
        if (!in_range(e + fixed, len, t.size())) return false;
        n.assign(reinterpret_cast<const char*>(t.data() + e + fixed), size_t(len));
        return plain_name(n);
    };
    size_t steps = 0;  // a loop in the tables ends here
    std::function<bool(uint32_t, const std::string&, int)> walk = [&](uint32_t d, const std::string& prefix, int depth) {
        if (depth > kMaxDepth || !in_range(d, 0x18, dirs.size())) return false;
        for (uint32_t f = rd32(dirs.data() + d + 0xC); f != kNone; f = rd32(files.data() + f + 4)) {
            std::string n;
            if (++steps > (16u << 20) || !name(files, f, 0x20, n)) return false;
            const uint64_t off = rd64(files.data() + f + 8), len = rd64(files.data() + f + 0x10);
            if (!in_range(data + off, len, size)) return false;
            out.push_back({prefix + n, at + data + off, len});
        }
        for (uint32_t c = rd32(dirs.data() + d + 8); c != kNone; c = rd32(dirs.data() + c + 4)) {
            std::string n;
            if (++steps > (16u << 20) || !name(dirs, c, 0x18, n) || !walk(c, prefix + n + "/", depth + 1)) return false;
        }
        return true;
    };
    if (!walk(0, "", 0)) return error = bad, false;
    return true;
}

// ---- the packages -----------------------------------------------------------------------------------------------

struct Meta {  // a .cnmt: whose content, which version, what kind
    uint64_t title;
    uint32_t version;
    uint8_t type;  // 0x80 application, 0x81 patch, 0x82 add-on
};

class Packages : public Archive {
public:
    // The files whose NCAs have a rights id with no title key (in title.keys or a ticket of any file picked).
    std::vector<std::string> keyless;

    // `k` gains the title keys of the tickets in the files.
    bool load(const std::vector<std::string>& paths, Keys& k, std::string& error) {
        struct Program {
            Nca nca;
            uint32_t version;
            std::string file;
        };
        struct Top {
            std::string path, file;
            std::shared_ptr<FileStorage> in;
            std::vector<Entry> entries;
        };
        std::vector<Program> bases, upds;
        std::vector<std::pair<Nca, std::string>> aoc;
        std::vector<Top> tops;
        bool nsp = false, xci = false;
        // every file's tickets first: a title key may be in any of them
        for (const std::string& path : paths) {
            const std::string file = str(u8(path).filename());
            auto in = std::make_shared<FileStorage>();
            if (!in->open(path)) return error = file + " cannot be read", false;
            uint8_t m[4] = {};
            std::vector<Entry> top;
            std::string err;
            if (in->read(0, m, 4) && std::memcmp(m, "PFS0", 4) == 0) {
                nsp = true;
                if (!partition(*in, 0, false, top, err)) return error = file + ": " + err, false;
            } else if (in->read(0x100, m, 4) && std::memcmp(m, "HEAD", 4) == 0) {
                xci = true;
                uint8_t r[8];
                std::vector<Entry> parts;
                if (!in->read(0x130, r, 8) || !partition(*in, rd64(r), true, parts, err))
                    return error = file + ": " + err, false;
                auto s = std::find_if(parts.begin(), parts.end(), [](const Entry& e) { return e.name == "secure"; });
                if (s == parts.end()) return error = file + ": no secure partition", false;
                if (!partition(*in, s->off, true, top, err)) return error = file + ": " + err, false;
            } else {
                return error = file + " is neither an NSP (PFS0) nor an XCI (HEAD)", false;
            }
            for (const Entry& e : top) {
                if (lower(e.name).size() < 4 || lower(e.name).compare(e.name.size() - 4, 4, ".tik") != 0) continue;
                uint8_t t[0x2C0];
                // RSA-2048 with SHA-256 signed, a common ticket (its title key not personalized): rights id at 0x2A0
                if (e.size < sizeof t || !in->read(e.off, t, sizeof t) || rd32(t) != 0x10004 || t[0x281] != 0) continue;
                Key r, key;
                std::memcpy(r.data(), t + 0x2A0, 16), std::memcpy(key.data(), t + 0x180, 16);
                k.title.emplace(r, key);
            }
            tops.push_back({path, file, std::move(in), std::move(top)});
        }
        for (const Top& tp : tops) {
            const std::string &path = tp.path, &file = tp.file;
            const std::vector<Entry>& top = tp.entries;
            const std::shared_ptr<FileStorage>& in = tp.in;
            std::vector<Meta> metas;
            std::vector<Nca> programs, data;
            std::vector<std::string> said;
            for (const Entry& e : top) {
                const std::string l = lower(e.name);
                if (l.size() < 4 || l.compare(l.size() - 4, 4, ".nca") != 0) continue;
                Nca n;
                if (!nca_header(std::make_shared<SubStorage>(in, e.off, e.size), file + ": " + e.name, k, n, error))
                    return false;
                const bool game = n.title == kAcnhProgramId || n.title == kUpdateId,
                           addon = (n.title & ~0xFFFull) == kAocBase;
                if (!game && !addon) {
                    if (std::find(other_titles.begin(), other_titles.end(), n.title) == other_titles.end())
                        other_titles.push_back(n.title), said.push_back("another title (" + hex16(n.title) + ")");
                    continue;
                }
                Key rights;
                std::memcpy(rights.data(), n.h.data() + 0x230, 16);
                if (std::any_of(rights.begin(), rights.end(), [](uint8_t b) { return b != 0; }) && !k.title.count(rights)) {
                    if (std::find(keyless.begin(), keyless.end(), file) == keyless.end()) keyless.push_back(file);
                    continue;
                }
                if (n.type == kMeta) {
                    Meta mt;
                    if (!meta(n, k, mt, error)) return false;
                    metas.push_back(mt);
                } else if (n.type == kProgram && game) {
                    programs.push_back(std::move(n));
                } else if (n.type == kPublicData && addon) {
                    data.push_back(std::move(n));
                }
            }
            uint32_t patch_version = 0, app_version = 0;
            for (const Meta& mt : metas) {
                if (mt.type == 0x81 && mt.title == kUpdateId) patch_version = std::max(patch_version, mt.version);
                if (mt.type == 0x80 && mt.title == kAcnhProgramId) app_version = mt.version;
            }
            for (Nca& n : programs) {
                const int r = n.find(kFsRomfs);
                if (r >= 0 && n.is_patch(r)) {
                    said.push_back("update (version " + std::to_string(patch_version) + ")");
                    upds.push_back({std::move(n), patch_version, path});
                } else {
                    said.push_back("base game (version " + std::to_string(app_version) + ")");
                    bases.push_back({std::move(n), app_version, path});
                }
            }
            for (Nca& n : data) {
                const int index = int(n.title & 0xFFF);
                const char* dn = dlc_name(index);
                said.push_back("add-on " + std::to_string(index) + (dn ? std::string(" (") + dn + ")" : ""));
                aoc.push_back({std::move(n), path});
            }
            std::string what;
            for (const std::string& s : said) what += (what.empty() ? "" : ", ") + s;
            parts.push_back({path, what.empty() ? "nothing of this game" : what});
        }
        if (!keyless.empty()) {
            std::string list;
            for (const std::string& f : keyless) list += (list.empty() ? "" : ", ") + f;
            return error = list + ": no title key in title.keys (nor in a ticket of the files picked)", false;
        }
        format = nsp && xci ? "NSP, XCI" : xci ? "XCI" : "NSP";

        // The newest update, over the base.
        Program* base = bases.empty() ? nullptr : &bases[0];
        Program* upd = nullptr;
        for (Program& u : upds)
            if (!upd || u.version > upd->version) upd = &u;
        has_base = base, has_game = base || upd, updates = upds.size();
        if (base) base_version = base->version;
        if (upd) update_version = upd->version;
        if (upd && !base) {
            unreadable = "the update's RomFS is a patch of the base game's: add the base game's NSP or XCI too";
        } else if (has_game) {
            Program& exe = upd ? *upd : *base;
            const int ei = exe.nca.find(kFsPfs0), bi = base->nca.find(kFsRomfs), ui = upd ? upd->nca.find(kFsRomfs) : -1;
            if (ei < 0 || bi < 0 || (upd && ui < 0)) return error = exe.nca.name + ": no ExeFS or RomFS section", false;
            StorageP es = section(exe.nca, ei, k, error);
            StorageP rs = es ? (upd ? patched(base->nca, bi, upd->nca, ui, k, error) : section(base->nca, bi, k, error))
                             : nullptr;
            if (!rs || !tree(exe.nca, ei, es, false, exefs, error) || !tree(upd ? upd->nca : base->nca, upd ? ui : bi, rs,
                                                                             true, romfs, error))
                return false;
        }
        for (auto& [n, from] : aoc) {
            if (std::any_of(addons.begin(), addons.end(), [&](const ArchiveAddon& a) { return a.title_id == n.title; }))
                continue;  // the same add-on in two files: the first
            ArchiveAddon a;
            a.title_id = n.title, a.from = from;
            const int ri = n.find(kFsRomfs);
            StorageP s = ri >= 0 ? section(n, ri, k, error) : nullptr;
            if (ri >= 0 && (!s || !tree(n, ri, s, true, a.romfs, error))) return false;
            addons.push_back(std::move(a));
        }
        return true;
    }

protected:
    bool stream(const ArchiveFile& f, const Sink& sink, std::string& error) override {
        const Src& s = files_[size_t(f.ref)];
        std::vector<uint8_t> buf(size_t(std::min<uint64_t>(f.size, 1 << 20)));
        for (uint64_t at = 0; at < f.size;) {
            const size_t n = size_t(std::min<uint64_t>(buf.size(), f.size - at));
            if (!s.st->read(s.off + at, buf.data(), n)) return error = f.path + ": cannot be read", false;
            if (!sink(buf.data(), n)) return true;
            at += n;
        }
        return true;
    }

private:
    struct Src {
        StorageP st;
        uint64_t off;
    };

    static std::string hex16(uint64_t v) {
        char b[17];
        std::snprintf(b, sizeof b, "%016llX", (unsigned long long)v);
        return b;
    }

    // The files of a section's PFS0 or RomFS, read from `st`.
    bool tree(const Nca& n, int i, const StorageP& st, bool rom, std::vector<ArchiveFile>& out, std::string& error) {
        uint64_t off, size;
        if (!data_layer(n, i, st->size, off, size, error)) return false;
        std::vector<Entry> es;
        std::string err;
        if (!(rom ? romfs_files(*st, off, size, es, err) : partition(*st, off, false, es, err)))
            return error = n.name + ": " + err, false;
        for (const Entry& e : es) {
            if (!in_range(e.off, e.size, st->size)) return error = n.name + ": a damaged partition", false;
            ArchiveFile f;
            f.path = e.name, f.size = e.size, f.ref = files_.size(), f.has_sha256 = false;
            files_.push_back({st, e.off});
            out.push_back(std::move(f));
        }
        return true;
    }

    // A meta NCA's .cnmt: its header's title, version and type.
    bool meta(Nca& n, const Keys& k, Meta& m, std::string& error) {
        const int i = n.find(kFsPfs0);
        if (i < 0) return error = n.name + ": no content meta", false;
        StorageP s = section(n, i, k, error);
        uint64_t off, size;
        std::vector<Entry> es;
        std::string err;
        if (!s || !data_layer(n, i, s->size, off, size, error)) return false;
        if (!partition(*s, off, false, es, err)) return error = n.name + ": " + err, false;
        for (const Entry& e : es) {
            uint8_t h[16];
            if (e.name.size() < 5 || lower(e.name).compare(e.name.size() - 5, 5, ".cnmt") != 0) continue;
            if (!s->read(e.off, h, sizeof h)) return error = n.name + ": its content meta is damaged", false;
            m = {rd64(h), rd32(h + 8), h[12]};
            return true;
        }
        return error = n.name + ": no content meta", false;
    }

    std::vector<Src> files_;
};

}  // namespace

bool is_package(const std::string& name) {
    const std::string l = lower(name);
    return l.size() > 4 && (l.compare(l.size() - 4, 4, ".nsp") == 0 || l.compare(l.size() - 4, 4, ".xci") == 0);
}

std::unique_ptr<Archive> open_packages(const std::vector<std::string>& paths, const std::string& prod_keys,
                                       const std::string& title_keys, std::string& error,
                                       std::vector<std::string>* keyless) {
    Keys k;
    if (!load_keys(prod_keys, title_keys, k, error)) return nullptr;
    auto a = std::make_unique<Packages>();
    if (!a->load(paths, k, error)) {
        if (keyless) *keyless = a->keyless;
        return nullptr;
    }
    return a;
}

}  // namespace nx::prepare
