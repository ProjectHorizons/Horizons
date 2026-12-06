// Synthetic NSP and XCI files for the preparation's tests (package.cpp): NCAs in the layouts package.cpp reads,
// encrypted with made-up keys (no console's), holding the synthetic trees. No game data, no real keys.
#pragma once

#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include <mbedtls/aes.h>

#include "test_archives.h"

namespace nx::prepare::test {

// header_key, key_area_key_application_00, titlekek_00: made up.
struct TestKeys {
    uint8_t header[32], kak[16], kek[16];
};

inline TestKeys test_keys() {
    TestKeys k;
    for (int i = 0; i < 32; i++) k.header[i] = uint8_t(0x11 * i + 3);
    for (int i = 0; i < 16; i++) k.kak[i] = uint8_t(0x5A ^ (7 * i)), k.kek[i] = uint8_t(0xC3 + 13 * i);
    return k;
}

inline std::string test_hex(const uint8_t* p, size_t n) {
    static const char d[] = "0123456789ABCDEF";
    std::string s;
    for (size_t i = 0; i < n; i++) s += d[p[i] >> 4], s += d[p[i] & 15];
    return s;
}

inline Bytes ecb_encrypt(const uint8_t key[16], const uint8_t in[16]) {
    Bytes out(16);
    mbedtls_aes_context a;
    mbedtls_aes_init(&a);
    mbedtls_aes_setkey_enc(&a, key, 128);
    mbedtls_aes_crypt_ecb(&a, MBEDTLS_AES_ENCRYPT, in, out.data());
    mbedtls_aes_free(&a);
    return out;
}

// AES-CTR over `n` bytes at NCA offset `at` (16-aligned): the counter's high half `hi`, `lo`, then at / 16.
inline void ctr_crypt(const uint8_t key[16], uint32_t hi, uint32_t lo, uint64_t at, uint8_t* p, size_t n) {
    uint8_t c[16], stream[16];
    for (int i = 0; i < 4; i++) c[i] = uint8_t(hi >> (24 - 8 * i)), c[4 + i] = uint8_t(lo >> (24 - 8 * i));
    for (int i = 0; i < 8; i++) c[8 + i] = uint8_t((at >> 4) >> (56 - 8 * i));
    size_t nc = 0;
    mbedtls_aes_context a;
    mbedtls_aes_init(&a);
    mbedtls_aes_setkey_enc(&a, key, 128);
    mbedtls_aes_crypt_ctr(&a, n, &nc, c, stream, p, p);
    mbedtls_aes_free(&a);
}

// A PFS0 (an NSP, an ExeFS) or an HFS0 (an XCI's partitions) of these files.
inline Bytes make_pfs0(const std::vector<std::pair<std::string, Bytes>>& files, bool hfs = false) {
    const size_t es = hfs ? 0x40 : 0x18;
    Bytes strs;
    for (const auto& [n, d] : files) strs.insert(strs.end(), n.begin(), n.end()), strs.push_back(0);
    pad16(strs);
    Bytes h(0x10 + files.size() * es);
    std::memcpy(h.data(), hfs ? "HFS0" : "PFS0", 4);
    put32(h, 4, uint32_t(files.size()));
    put32(h, 8, uint32_t(strs.size()));
    Bytes data;
    uint32_t name = 0;
    for (size_t i = 0; i < files.size(); i++) {
        put64(h, 0x10 + i * es, data.size());
        put64(h, 0x18 + i * es, files[i].second.size());
        put32(h, 0x20 + i * es, name);
        name += uint32_t(files[i].first.size() + 1);
        data.insert(data.end(), files[i].second.begin(), files[i].second.end());
    }
    h.insert(h.end(), strs.begin(), strs.end());
    h.insert(h.end(), data.begin(), data.end());
    return h;
}

// A RomFS image of the tree: the 0x50-byte header, the files' data from 0x200, then the tables (hash tables empty).
inline Bytes make_romfs_image(const Tree& t) {
    Nodes n;
    n.add("", t);
    constexpr uint32_t kNone = 0xFFFFFFFFu;
    auto a4 = [](size_t v) { return (v + 3) & ~size_t(3); };
    std::vector<uint32_t> doff, foff, dparent(n.dirs.size(), 0), fparent(n.files.size(), 0);
    uint32_t at = 0;
    for (const auto& d : n.dirs) doff.push_back(at), at += uint32_t(0x18 + a4(d.name.size()));
    const uint32_t dsize = at;
    at = 0;
    for (const auto& f : n.files) foff.push_back(at), at += uint32_t(0x20 + a4(f.name.size()));
    const uint32_t fsize = at;
    for (size_t i = 0; i < n.dirs.size(); i++)
        for (const auto& [nm, k] : n.dirs[i].kids) (k.first ? dparent[k.second] : fparent[k.second]) = doff[i];
    Bytes img(0x200);
    std::vector<uint64_t> data_at;
    for (const auto& f : n.files) {
        data_at.push_back(img.size() - 0x200);
        img.insert(img.end(), f.data.begin(), f.data.end());
        pad16(img);
    }
    Bytes dirs(dsize), files(fsize);
    for (size_t i = 0; i < n.dirs.size(); i++) {
        uint32_t child_dir = kNone, child_file = kNone;
        std::vector<size_t> ds, fs_;
        for (const auto& [nm, k] : n.dirs[i].kids) (k.first ? ds : fs_).push_back(k.second);
        if (!ds.empty()) child_dir = doff[ds[0]];
        if (!fs_.empty()) child_file = foff[fs_[0]];
        for (size_t j = 0; j < ds.size(); j++) put32(dirs, doff[ds[j]] + 4, j + 1 < ds.size() ? doff[ds[j + 1]] : kNone);
        for (size_t j = 0; j < fs_.size(); j++) put32(files, foff[fs_[j]] + 4, j + 1 < fs_.size() ? foff[fs_[j + 1]] : kNone);
        const size_t o = doff[i];
        put32(dirs, o, dparent[i]);
        if (i == 0) put32(dirs, o + 4, kNone);
        put32(dirs, o + 8, child_dir);
        put32(dirs, o + 12, child_file);
        put32(dirs, o + 16, kNone);
        put32(dirs, o + 20, uint32_t(n.dirs[i].name.size()));
        std::memcpy(dirs.data() + o + 0x18, n.dirs[i].name.data(), n.dirs[i].name.size());
    }
    for (size_t i = 0; i < n.files.size(); i++) {
        const size_t o = foff[i];
        put32(files, o, fparent[i]);
        put64(files, o + 8, data_at[i]);
        put64(files, o + 16, n.files[i].data.size());
        put32(files, o + 24, kNone);
        put32(files, o + 28, uint32_t(n.files[i].name.size()));
        std::memcpy(files.data() + o + 0x20, n.files[i].name.data(), n.files[i].name.size());
    }
    const uint64_t dh = img.size();
    img.insert(img.end(), 4, 0xFF);
    const uint64_t dm = img.size();
    img.insert(img.end(), dirs.begin(), dirs.end());
    const uint64_t fh = img.size();
    img.insert(img.end(), 4, 0xFF);
    const uint64_t fm = img.size();
    img.insert(img.end(), files.begin(), files.end());
    const uint64_t hdr[10] = {0x50, dh, 4, dm, dirs.size(), fh, 4, fm, files.size(), 0x200};
    for (int i = 0; i < 10; i++) put64(img, size_t(i) * 8, hdr[i]);
    pad16(img);
    return img;
}

struct TestSection {
    uint8_t fs_type = 0, hash_type = 3, enc = 3;  // RomFS, IVFC, AES-CTR (PFS0: 1, 2)
    Bytes body;                                   // plain
    uint64_t target_size = 0;                     // the data layer, at 0
    // AesCtrEx (enc 4): the tables' places, and the runs before ex_off: (start, generation; -1 plain)
    uint64_t ind_off = 0, ind_size = 0, ex_off = 0, ex_size = 0;
    uint32_t ind_count = 0, ex_count = 0;
    std::vector<std::pair<uint64_t, int64_t>> runs;
};

struct TestNca {
    uint8_t type;  // 0 program, 1 meta, 5 public data
    uint64_t title;
    Bytes rights;  // 16 bytes, or empty: the key area's key
    std::vector<TestSection> sections;
};

// The NCA, its sections encrypted with `key` (the title key, or the key area's third key).
inline Bytes make_nca(const TestNca& n, const TestKeys& k, const uint8_t key[16]) {
    Bytes h(0xC00), body;
    std::memcpy(h.data() + 0x200, "NCA3", 4);
    h[0x205] = n.type;
    put64(h, 0x210, n.title);
    if (!n.rights.empty()) std::memcpy(h.data() + 0x230, n.rights.data(), 16);
    else std::memcpy(h.data() + 0x300 + 32, ecb_encrypt(k.kak, key).data(), 16);
    for (size_t i = 0; i < n.sections.size(); i++) {
        const TestSection& s = n.sections[i];
        Bytes b = s.body;
        b.resize((b.size() + 0x1FF) & ~size_t(0x1FF));
        const uint64_t start = 0xC00 + body.size();
        const uint32_t hi = 0xABCD0000u + uint32_t(i), lo = uint32_t(i + 1);
        put32(h, 0x240 + i * 0x10, uint32_t(start / 0x200));
        put32(h, 0x244 + i * 0x10, uint32_t((start + b.size()) / 0x200));
        const size_t f = 0x400 + i * 0x200;
        h[f] = 2, h[f + 2] = s.fs_type, h[f + 3] = s.hash_type, h[f + 4] = s.enc;
        if (s.hash_type == 2) put32(h, f + 0x2C, 2), put64(h, f + 0x48, s.target_size);
        else put32(h, f + 0x14, 2), put64(h, f + 0x20, s.target_size);
        put32(h, f + 0x140, lo), put32(h, f + 0x144, hi);
        if (s.enc == 3) ctr_crypt(key, hi, lo, start, b.data(), b.size());
        if (s.enc == 4) {
            put64(h, f + 0x100, s.ind_off), put64(h, f + 0x108, s.ind_size), std::memcpy(h.data() + f + 0x110, "BKTR", 4);
            put32(h, f + 0x114, 1), put32(h, f + 0x118, s.ind_count);
            put64(h, f + 0x120, s.ex_off), put64(h, f + 0x128, s.ex_size), std::memcpy(h.data() + f + 0x130, "BKTR", 4);
            put32(h, f + 0x134, 1), put32(h, f + 0x138, s.ex_count);
            for (size_t r = 0; r < s.runs.size(); r++) {
                const uint64_t a = s.runs[r].first, e = r + 1 < s.runs.size() ? s.runs[r + 1].first : s.ex_off;
                if (s.runs[r].second >= 0) ctr_crypt(key, hi, uint32_t(s.runs[r].second), start + a, b.data() + a, e - a);
            }
            ctr_crypt(key, hi, lo, start + s.ex_off, b.data() + s.ex_off, b.size() - s.ex_off);
        }
        body.insert(body.end(), b.begin(), b.end());
    }
    put64(h, 0x208, 0xC00 + body.size());
    Bytes enc(0xC00);
    mbedtls_aes_xts_context x;
    mbedtls_aes_xts_init(&x);
    mbedtls_aes_xts_setkey_enc(&x, k.header, 256);
    for (size_t s = 0; s < 6; s++) {
        uint8_t tweak[16] = {};
        tweak[15] = uint8_t(s);
        mbedtls_aes_crypt_xts(&x, MBEDTLS_AES_ENCRYPT, 0x200, tweak, h.data() + s * 0x200, enc.data() + s * 0x200);
    }
    mbedtls_aes_xts_free(&x);
    enc.insert(enc.end(), body.begin(), body.end());
    return enc;
}

// A bucket tree of one entry set: the L1 node, then the entry node.
inline Bytes bucket(const std::vector<Bytes>& entries, uint64_t end) {
    Bytes t(0x8000);
    put32(t, 4, 1), put64(t, 8, end);
    put32(t, 0x4004, uint32_t(entries.size())), put64(t, 0x4008, end);
    size_t at = 0x4010;
    for (const Bytes& e : entries) std::memcpy(t.data() + at, e.data(), e.size()), at += e.size();
    return t;
}

// An update's RomFS section over the base's image: the blocks of `patched` that differ from `base`, the indirect
// table mapping them, the AesCtrEx table (a run of generation 7, a plain one, generation 8 over the indirect table).
inline TestSection bktr_section(const Bytes& base, const Bytes& patched) {
    constexpr size_t kBlock = 0x1000;
    Bytes data;
    std::vector<Bytes> ind;
    int last = -1;
    for (size_t v = 0; v < patched.size(); v += kBlock) {
        const size_t n = std::min(kBlock, patched.size() - v);
        const bool same = v + n <= base.size() && std::memcmp(base.data() + v, patched.data() + v, n) == 0;
        const int which = same ? 0 : 1;
        if (which != last) {
            Bytes e(0x14);
            put64(e, 0, v), put64(e, 8, same ? v : data.size()), put32(e, 16, uint32_t(which));
            ind.push_back(e);
            last = which;
        }
        if (!same) data.insert(data.end(), patched.begin() + long(v), patched.begin() + long(v + n));
    }
    pad16(data);
    TestSection s;
    s.enc = 4;
    s.target_size = patched.size();
    s.ind_off = data.size(), s.ind_size = 0x8000, s.ind_count = uint32_t(ind.size());
    s.ex_off = s.ind_off + s.ind_size, s.ex_size = 0x8000;
    const uint64_t mid = (data.size() / 2) & ~uint64_t(15);
    s.runs = {{0, 7}, {mid, -1}, {s.ind_off, 8}};
    if (mid == 0) s.runs.erase(s.runs.begin());
    std::vector<Bytes> ex;
    for (const auto& [a, g] : s.runs) {
        Bytes e(0x10);
        put64(e, 0, a), e[8] = g < 0 ? 1 : 0, put32(e, 12, uint32_t(g < 0 ? 0 : g));
        ex.push_back(e);
    }
    s.ex_count = uint32_t(ex.size());
    s.body = data;
    const Bytes it = bucket(ind, patched.size()), et = bucket(ex, s.ex_off);
    s.body.insert(s.body.end(), it.begin(), it.end());
    s.body.insert(s.body.end(), et.begin(), et.end());
    return s;
}

inline TestSection pfs0_section(const Tree& t) {
    std::vector<std::pair<std::string, Bytes>> files(t.begin(), t.end());
    TestSection s;
    s.fs_type = 1, s.hash_type = 2;
    s.body = make_pfs0(files);
    s.target_size = s.body.size();
    return s;
}

inline TestSection romfs_section(const Bytes& image) {
    TestSection s;
    s.body = image;
    s.target_size = image.size();
    return s;
}

// A meta NCA's section: one .cnmt whose header names the title, its version and its kind (0x80, 0x81, 0x82).
inline TestSection cnmt_section(uint64_t title, uint32_t version, uint8_t type) {
    Bytes c(0x20);
    put64(c, 0, title), put32(c, 8, version), c[12] = type;
    return pfs0_section({{"Patch_0123.cnmt", c}});
}

// A common ticket: the title key, encrypted with titlekek_00, for these rights.
inline Bytes make_ticket(const TestKeys& k, const Bytes& rights, const uint8_t title_key[16]) {
    Bytes t(0x2C0);
    put32(t, 0, 0x10004);
    std::memcpy(t.data() + 0x180, ecb_encrypt(k.kek, title_key).data(), 16);
    std::memcpy(t.data() + 0x2A0, rights.data(), 16);
    return t;
}

// An XCI whose secure partition holds these files.
inline Bytes make_xci(const std::vector<std::pair<std::string, Bytes>>& secure) {
    Bytes x(0x1000);
    std::memcpy(x.data() + 0x100, "HEAD", 4);
    put64(x, 0x130, 0x1000);
    const Bytes root = make_pfs0({{"update", make_pfs0({}, true)}, {"secure", make_pfs0(secure, true)}}, true);
    x.insert(x.end(), root.begin(), root.end());
    return x;
}

}  // namespace nx::prepare::test
