// Branch counts as the file clang's -fprofile-instrument-use-path reads: LLVM's indexed profile, version 13 (clang 22),
// which every later clang takes too (llvm/ProfileData/InstrProf.h; its text form is for llvm-profdata only).
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace gl {

struct CountedFunction {
    std::string name;           // mangled
    uint64_t control_flow = 0;  // clang's hash of it
    std::vector<uint64_t> counts;
};

namespace profile {

inline void put(std::string& s, uint64_t v, int bytes = 8) {
    for (int i = 0; i < bytes; i++) s += char(v >> (8 * i));
}

// The first 8 bytes of the name's MD5 (RFC 1321), which the profile finds functions by
inline uint64_t name_id(std::string s) {
    static const int turns[4][4] = {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}};
    const uint64_t bits = s.size() * 8;
    s += char(0x80);
    while (s.size() % 64 != 56) s += '\0';
    put(s, bits);
    std::array<uint32_t, 4> h = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    for (size_t at = 0; at < s.size(); at += 64) {
        auto [a, b, c, d] = h;
        for (int i = 0; i < 64; i++) {
            const int round = i / 16;
            const uint32_t f = round == 0 ? (b & c) | (~b & d) : round == 1 ? (d & b) | (~d & c) : round == 2 ? b ^ c ^ d : c ^ (b | ~d);
            const int word = (round == 0 ? i : round == 1 ? 5 * i + 1 : round == 2 ? 3 * i + 5 : 7 * i) % 16;
            uint32_t m = 0;
            for (int k = 0; k < 4; k++) m |= uint32_t(uint8_t(s[at + size_t(word) * 4 + size_t(k)])) << (8 * k);
            const uint32_t sum = a + f + m + uint32_t(int64_t(std::floor(std::fabs(std::sin(double(i + 1))) * 4294967296.0)));
            a = d, d = c, c = b, b += std::rotl(sum, turns[round][i % 4]);
        }
        h = {h[0] + a, h[1] + b, h[2] + c, h[3] + d};
    }
    return uint64_t(h[1]) << 32 | h[0];
}

}  // namespace profile

inline std::string indexed_profile(const std::vector<CountedFunction>& functions) {
    using profile::put;
    std::string out = "\xfflprofi\x81";
    put(out, 13);  // the version: clang chooses how it hashes the control flow by it, 13 being how it counts today
    put(out, 0);
    put(out, 0);  // names by MD5
    const size_t offsets_at = out.size();
    out.resize(out.size() + 5 * 8);

    // The summary, by which clang tells hot code from cold
    uint64_t blocks = 0, total = 0, most_entered = 0, most = 0, most_inside = 0;
    std::map<uint64_t, uint64_t, std::greater<>> seen;  // a count: how many blocks have it
    for (const CountedFunction& f : functions)
        for (size_t i = 0; i < f.counts.size(); i++) {
            const uint64_t n = f.counts[i];
            blocks++, total += n, seen[n]++, most = std::max(most, n);
            (i ? most_inside : most_entered) = std::max(i ? most_inside : most_entered, n);
        }
    static const uint64_t cutoffs[] = {10000,  100000, 200000, 300000, 400000, 500000, 600000, 700000,
                                       800000, 900000, 950000, 990000, 999000, 999900, 999990, 999999};
    put(out, 6);
    put(out, std::size(cutoffs));
    for (const uint64_t v : {uint64_t(functions.size()), blocks, most_entered, most, most_inside, total}) put(out, v);
    uint64_t sum = 0, least = 0, covered = 0;
    auto next = seen.begin();
    for (const uint64_t cutoff : cutoffs) {  // the blocks that make up so many millionths of everything run
        const uint64_t wanted = uint64_t(double(total) * double(cutoff) / 1e6);
        for (; sum < wanted && next != seen.end(); ++next) least = next->first, sum += least * next->second, covered += next->second;
        put(out, cutoff), put(out, least), put(out, covered);
    }

    // The functions, in a chained hash table
    std::vector<std::vector<const CountedFunction*>> buckets(std::bit_ceil(functions.size() * 4 / 3 + 1));
    for (const CountedFunction& f : functions) buckets[profile::name_id(f.name) & (buckets.size() - 1)].push_back(&f);
    std::vector<uint64_t> at(buckets.size(), 0);
    for (size_t b = 0; b < buckets.size(); b++) {
        if (buckets[b].empty()) continue;
        at[b] = out.size();
        put(out, buckets[b].size(), 2);
        for (const CountedFunction* f : buckets[b]) {
            put(out, profile::name_id(f->name));
            put(out, f->name.size());
            put(out, 8 * (f->counts.size() + 4));
            out += f->name;
            put(out, f->control_flow);
            put(out, f->counts.size());
            for (const uint64_t n : f->counts) put(out, n);
            put(out, 0);                  // no bitmap
            put(out, 8, 4), put(out, 0, 4);  // no value profile: its own size, no kinds
        }
    }
    while (out.size() % 8) out += '\0';
    const uint64_t table = out.size();
    put(out, buckets.size());
    put(out, functions.size());
    for (const uint64_t v : at) put(out, v);

    // Where the parts are: the table, no memory profile, the binaries' ids, no traces, the vtables' names (both empty)
    const uint64_t end = out.size();
    std::string offsets;
    for (const uint64_t v : {table, uint64_t(0), end, uint64_t(0), end + 8}) put(offsets, v);
    out.replace(offsets_at, offsets.size(), offsets);
    put(out, 0), put(out, 0);
    return out;
}

}  // namespace gl
