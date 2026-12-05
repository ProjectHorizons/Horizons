// Synthetic NX and NUP files for the preparation's tests (archive.h), written to the specs' layouts: no game data.
// Trees are maps of '/'-separated paths to bytes; a package's root holds exefs/ and romfs/ as the packers write them.
#pragma once

#include <cstring>
#include <map>
#include <string>
#include <vector>

#include <zstd.h>

#include "test_inputs.h"

namespace nx::prepare::test {

using Tree = std::map<std::string, Bytes>;

// Every file below `d`, by its path from it.
inline Tree load_tree(const fs::path& d) {
    Tree t;
    for (const auto& e : fs::recursive_directory_iterator(d))
        if (e.is_regular_file()) t[e.path().lexically_relative(d).generic_string()] = read_all(e.path());
    return t;
}

inline Tree with_prefix(const Tree& t, const std::string& p) {
    Tree o;
    for (const auto& [k, v] : t) o[p + k] = v;
    return o;
}

inline uint32_t test_crc32c(const uint8_t* p, size_t n) {
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = c & 1 ? (c >> 1) ^ 0x82f63b78u : c >> 1;
    }
    return c ^ 0xffffffffu;
}

inline void sha(const Bytes& b, uint8_t out[32]) {
    nx::Sha256 h;
    h.update(b.data(), b.size());
    h.final(out);
}

inline void pad16(Bytes& b) { b.resize((b.size() + 15) & ~size_t(15)); }
inline void pad8(Bytes& b) { b.resize((b.size() + 7) & ~size_t(7)); }

// A tree as folders and files, each folder's children sorted by name (folders, files: their indexes).
struct Nodes {
    struct Dir {
        std::string name;
        std::vector<std::pair<std::string, std::pair<bool, size_t>>> kids;  // name -> (is dir, index)
    };
    struct File {
        std::string name;
        Bytes data;
    };
    std::vector<Dir> dirs;
    std::vector<File> files;
    size_t add(const std::string& name, const Tree& t) {
        const size_t me = dirs.size();
        dirs.push_back({name, {}});
        std::map<std::string, Tree> sub;
        std::map<std::string, size_t> leaf;
        for (const auto& [p, b] : t) {
            const size_t s = p.find('/');
            if (s == std::string::npos) {
                leaf[p] = files.size();
                files.push_back({p, b});
            } else {
                sub[p.substr(0, s)][p.substr(s + 1)] = b;
            }
        }
        std::map<std::string, std::pair<bool, size_t>> kids;
        for (const auto& [n, i] : leaf) kids[n] = {false, i};
        for (const auto& [n, st] : sub) kids[n] = {true, add(n, st)};
        for (const auto& k : kids) dirs[me].kids.push_back(k);
        return me;
    }
};

struct TestPackage {
    uint8_t kind;  // NUP: 0 base, 1 update, 2 add-on. NX: 0 base, 1 update, 2 DLC
    uint64_t title;
    uint32_t version;
    Tree tree;  // "exefs/main", "romfs/Model/x", ...
};

// ---- NUP (SPEC.md 1.0-draft) ------------------------------------------------------------------------------------

inline Bytes make_nup(const std::vector<TestPackage>& pkgs, bool compress) {
    Nodes n;
    std::vector<std::pair<size_t, size_t>> exro;  // a package's exefs/, romfs/ dir (or SIZE_MAX)
    std::vector<size_t> roots;
    for (const TestPackage& p : pkgs) {
        const size_t root = n.add("", p.tree);
        roots.push_back(root);
        size_t e = SIZE_MAX, r = SIZE_MAX;
        for (const auto& [name, k] : n.dirs[root].kids) {
            if (k.first && name == "exefs") e = k.second;
            if (k.first && name == "romfs") r = k.second;
        }
        exro.push_back({e, r});
    }
    const size_t dc = n.dirs.size(), fc = n.files.size();
    Bytes pool;
    auto str = [&](const std::string& s) {
        const uint32_t off = uint32_t(pool.size());
        pool.insert(pool.end(), s.begin(), s.end());
        return off;
    };
    std::vector<uint32_t> children;
    Bytes dirs(dc * 0x18), files(fc * 0x50);
    for (size_t i = 0; i < dc; i++) {
        put32(dirs, i * 0x18, n.dirs[i].name.empty() ? 0 : str(n.dirs[i].name));
        put32(dirs, i * 0x18 + 4, uint32_t(n.dirs[i].name.size()));
        put32(dirs, i * 0x18 + 8, uint32_t(children.size()));
        put32(dirs, i * 0x18 + 12, uint32_t(n.dirs[i].kids.size()));
        for (const auto& [nm, k] : n.dirs[i].kids) children.push_back(uint32_t(k.first ? k.second : dc + k.second));
    }
    for (size_t i = 0; i < fc; i++) {
        put32(files, i * 0x50, str(n.files[i].name));
        put32(files, i * 0x50 + 4, uint32_t(n.files[i].name.size()));
    }
    const size_t toc_head = 0x30, pkg_off = toc_head, dir_off = pkg_off + pkgs.size() * 0x40,
                 file_off = dir_off + dc * 0x18, child_off = file_off + fc * 0x50,
                 pool_off = child_off + children.size() * 4;
    const size_t toc_size = pool_off + pool.size();
    size_t blob = (0x80 + toc_size + 15) & ~size_t(15);
    Bytes data;  // the blob region
    for (size_t i = 0; i < fc; i++) {
        const Bytes& d = n.files[i].data;
        Bytes stored = d;
        uint8_t codec = 0;
        if (compress && !d.empty()) {
            stored.resize(ZSTD_compressBound(d.size()));
            stored.resize(ZSTD_compress(stored.data(), stored.size(), d.data(), d.size(), 3));
            codec = 1;
        }
        pad16(data);
        put64(files, i * 0x50 + 8, d.size());
        put64(files, i * 0x50 + 0x10, blob + data.size());
        put64(files, i * 0x50 + 0x18, stored.size());
        sha(d, &files[i * 0x50 + 0x20]);
        files[i * 0x50 + 0x40] = codec;
        data.insert(data.end(), stored.begin(), stored.end());
    }
    Bytes toc(toc_size);
    std::memcpy(toc.data(), "TOC\x01", 4);
    put32(toc, 4, uint32_t(pkgs.size()));
    put64(toc, 8, dc);
    put64(toc, 0x10, fc);
    put64(toc, 0x18, pool_off);
    put64(toc, 0x20, pool.size());
    for (size_t i = 0; i < pkgs.size(); i++) {
        const size_t o = pkg_off + i * 0x40;
        put64(toc, o, pkgs[i].title);
        put32(toc, o + 8, uint32_t(roots[i]));
        put32(toc, o + 0x0C, exro[i].first == SIZE_MAX ? 0xFFFFFFFFu : uint32_t(exro[i].first));
        put32(toc, o + 0x10, exro[i].second == SIZE_MAX ? 0xFFFFFFFFu : uint32_t(exro[i].second));
        put32(toc, o + 0x14, pkgs[i].version);
        toc[o + 0x18] = pkgs[i].kind;
    }
    std::memcpy(&toc[dir_off], dirs.data(), dirs.size());
    std::memcpy(&toc[file_off], files.data(), files.size());
    for (size_t i = 0; i < children.size(); i++) put32(toc, child_off + i * 4, children[i]);
    std::memcpy(&toc[pool_off], pool.data(), pool.size());

    Bytes out(0x80);
    std::memcpy(out.data(), "NUP\x01", 4);
    put32(out, 4, 0x80 | 1u << 16);  // header_size, header_version
    put64(out, 0x08, 0x80);
    put64(out, 0x10, toc.size());
    sha(toc, &out[0x18]);
    put64(out, 0x38, blob);
    put32(out, 0x48, uint32_t(pkgs.size()));
    out.insert(out.end(), toc.begin(), toc.end());
    out.resize(blob);
    out.insert(out.end(), data.begin(), data.end());
    put64(out, 0x40, out.size());
    return out;
}

// ---- NX (docs/SPEC.md) ------------------------------------------------------------------------------------------

// One application (`app`), one snapshot per package (kind: its snapshot_type; a DLC's title in content_id), every
// file in 64 KiB chunks.
inline Bytes make_nx(uint64_t app, const std::vector<TestPackage>& pkgs, bool compress) {
    Nodes n;
    std::vector<size_t> roots;
    for (const TestPackage& p : pkgs) roots.push_back(n.add("", p.tree));
    const size_t dc = n.dirs.size(), fc = n.files.size();
    Bytes out(8192), index, integrity, refs;
    Bytes files(fc * 64);
    uint32_t checks = 0, block_id = 0;
    for (size_t i = 0; i < fc; i++) {
        const Bytes& d = n.files[i].data;
        const size_t chunk = 1 << 16, blocks = (d.size() + chunk - 1) / chunk;
        put64(files, i * 64, d.size());
        put32(files, i * 64 + 8, uint32_t(refs.size() / 4));
        put32(files, i * 64 + 12, uint32_t(blocks));
        files[i * 64 + 16] = 16;
        sha(d, &files[i * 64 + 20]);
        for (size_t b = 0; b < blocks; b++) {
            const Bytes part(d.begin() + long(b * chunk), d.begin() + long(std::min(d.size(), (b + 1) * chunk)));
            Bytes stored = part;
            uint8_t codec = 0;
            if (compress) {
                stored.resize(ZSTD_compressBound(part.size()));
                stored.resize(ZSTD_compress(stored.data(), stored.size(), part.data(), part.size(), 3));
                codec = 1;
            }
            pad16(out);
            Bytes rec(24);
            put64(rec, 0, out.size());
            put32(rec, 8, uint32_t(stored.size()));
            put32(rec, 12, uint32_t(part.size()));
            rec[16] = codec;
            put32(rec, 20, checks);
            index.insert(index.end(), rec.begin(), rec.end());
            out.insert(out.end(), stored.begin(), stored.end());
            for (size_t s = 0; s < part.size(); s += 16384, checks++) {
                Bytes c(4);
                put32(c, 0, test_crc32c(part.data() + s, std::min<size_t>(16384, part.size() - s)));
                integrity.insert(integrity.end(), c.begin(), c.end());
            }
            Bytes r(4);
            put32(r, 0, block_id++);
            refs.insert(refs.end(), r.begin(), r.end());
        }
    }
    // Manifest: header, directories, files, entries, block references, path pool.
    Bytes pool, entries, dirs(dc * 16);
    std::vector<std::pair<size_t, Bytes>> names;  // entry record offset, name (placed once the pool's start is known)
    for (size_t i = 0; i < dc; i++) {
        put32(dirs, i * 16, uint32_t(entries.size() / 24));
        put32(dirs, i * 16 + 4, uint32_t(n.dirs[i].kids.size()));
        for (const auto& [nm, k] : n.dirs[i].kids) {
            Bytes e(24);
            put32(e, 8, uint32_t(nm.size()));
            put32(e, 12, uint32_t(k.second));
            e[16] = k.first ? 1 : 2;
            names.push_back({entries.size(), Bytes(nm.begin(), nm.end())});
            entries.insert(entries.end(), e.begin(), e.end());
        }
    }
    Bytes man(96);
    std::memcpy(man.data(), "NXMF", 4);
    man[4] = 1, man[6] = 96;
    put32(man, 16, uint32_t(dc));
    put32(man, 20, uint32_t(fc));
    put32(man, 24, uint32_t(entries.size() / 24));
    put32(man, 28, uint32_t(refs.size() / 4));
    auto place = [&](size_t field, const Bytes& t) {
        pad8(man);
        put64(man, field, man.size());
        man.insert(man.end(), t.begin(), t.end());
    };
    place(32, dirs);
    place(40, files);
    const size_t entry_at = (man.size() + 7) & ~size_t(7);
    place(48, entries);
    place(56, refs);
    pad8(man);
    const size_t pool_at = man.size();
    for (const auto& [at, nm] : names) {
        put64(man, entry_at + at, man.size());
        man.insert(man.end(), nm.begin(), nm.end());
    }
    put64(man, 64, pool_at);
    put64(man, 72, man.size() - pool_at);
    put64(man, 8, man.size());

    // Catalog: header, one application, the snapshots.
    Bytes cat(128);
    std::memcpy(cat.data(), "NXCT", 4);
    cat[4] = 1, cat[6] = 128;
    put32(cat, 20, 1);
    put32(cat, 28, uint32_t(pkgs.size()));
    Bytes a(80);
    put64(a, 0, app);
    a[8] = 1;
    put32(a, 20, 0);
    put32(a, 24, uint32_t(pkgs.size()));
    put64(cat, 48, cat.size());
    cat.insert(cat.end(), a.begin(), a.end());
    pad8(cat);
    put64(cat, 64, cat.size());
    for (size_t i = 0; i < pkgs.size(); i++) {
        Bytes s(120);
        put32(s, 0, pkgs[i].kind == 2 ? 0xFFFFFFFFu : 0);
        s[4] = pkgs[i].kind;
        if (pkgs[i].kind == 2) s[5] = 2, put64(s, 32, pkgs[i].title);  // ADDON_TITLE_ID
        put32(s, 8, pkgs[i].version);
        put32(s, 12, uint32_t(roots[i]));
        cat.insert(cat.end(), s.begin(), s.end());
    }
    put64(cat, 8, cat.size());

    Bytes h(256);
    std::memcpy(h.data(), "NXAR", 4);
    h[6] = 2, h[12] = 1;
    put32(h, 8, 256);
    pad16(out);
    put64(h, 88, out.size());  // block index
    put64(h, 96, index.size() / 24);
    out.insert(out.end(), index.begin(), index.end());
    pad16(out);
    put64(h, 104, out.size());
    put64(h, 112, integrity.size());
    out.insert(out.end(), integrity.begin(), integrity.end());
    pad16(out);
    put64(h, 24, out.size());
    put64(h, 32, cat.size());
    out.insert(out.end(), cat.begin(), cat.end());
    pad16(out);
    put64(h, 72, out.size());
    put64(h, 80, man.size());
    out.insert(out.end(), man.begin(), man.end());
    put64(h, 16, out.size());
    put64(h, 56, 8192);
    sha(cat, &h[120]);
    sha(man, &h[152]);
    Bytes ix = index;
    ix.insert(ix.end(), integrity.begin(), integrity.end());
    sha(ix, &h[184]);
    put64(h, 216, 1);  // generation
    put32(h, 224, 16384);
    put32(h, 252, test_crc32c(h.data(), 252));
    std::memcpy(out.data(), h.data(), 256);
    std::memcpy(out.data() + 4096, h.data(), 256);
    return out;
}

}  // namespace nx::prepare::test
