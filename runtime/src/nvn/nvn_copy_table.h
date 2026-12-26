// The copies a submit made of guest memory, by address (nvn_dedup.cpp): open addressing, a new generation empties it.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace nx::nvn {

template <typename Copy>
class CopyTable {
public:
    // p's copy, null when there is none. Valid until the next call that is not find().
    const Copy* find(const uint8_t* p) const {
        const Place& s = places_[at(p)];
        return s.generation == generation_ && made_[s.made].bytes ? &made_[s.made].copy : nullptr;
    }

    void put(const uint8_t* p, uint64_t bytes, const Copy& copy) {  // in place of p's copy; bytes > 0
        size_t k = at(p);
        if (places_[k].generation != generation_ && ++used_ * 2 > places_.size()) grow(), k = at(p);
        places_[k] = {p, generation_, uint32_t(made_.size())};
        made_.push_back({p, bytes, copy});
    }

    // Forgets every copy of any of these bytes (bytes > 0). By page: a frame of a heavy island writes hundreds of times
    // among thousands of copies.
    void invalidate(const uint8_t* p, uint64_t bytes) {
        for (; listed_ < made_.size(); listed_++) list(uint32_t(listed_));
        for (uint64_t g = page(p), last = page(p + bytes - 1); g <= last; g++) {
            Page& h = pages_[g % pages_.size()];
            if (h.generation != generation_) continue;
            for (uint32_t* l = &h.link; *l != kEnd;) {
                Made& m = made_[links_[*l].made];
                if (m.p < p + bytes && m.p + m.bytes > p) m.bytes = 0;
                if (m.bytes) l = &links_[*l].next;
                else *l = links_[*l].next;
            }
        }
    }

    void clear() { generation_++, used_ = listed_ = 0, made_.clear(), links_.clear(); }

private:
    static constexpr uint32_t kEnd = UINT32_MAX;
    struct Place {
        const uint8_t* p = nullptr;
        uint32_t generation = 0, made = 0;  // p's latest in made_
    };
    struct Made {
        const uint8_t* p;
        uint64_t bytes;  // 0: forgotten
        Copy copy;
    };
    struct Page {  // the copies with bytes in it (and in the pages that share its place), as a list through links_
        uint32_t generation = 0, link = 0;
    };
    struct Link {
        uint32_t made, next;
    };

    static uint64_t page(const uint8_t* p) { return uint64_t(uintptr_t(p)) >> 12; }

    void list(uint32_t made) {
        const Made& m = made_[made];
        for (uint64_t g = page(m.p), last = page(m.p + m.bytes - 1); g <= last; g++) {
            Page& h = pages_[g % pages_.size()];
            links_.push_back({made, h.generation == generation_ ? h.link : kEnd});
            h = {generation_, uint32_t(links_.size() - 1)};
        }
    }

    size_t at(const uint8_t* p) const {  // its place, or the free one for it
        const size_t mask = places_.size() - 1;
        size_t k = size_t(uint64_t(uintptr_t(p)) * 0x9E3779B97F4A7C15ull >> 32) & mask;
        while (places_[k].generation == generation_ && places_[k].p != p) k = (k + 1) & mask;
        return k;
    }

    void grow() {
        std::vector<Place> old(places_.size() * 2);
        old.swap(places_);
        for (const Place& s : old)
            if (s.generation == generation_) places_[at(s.p)] = s;
    }

    std::vector<Place> places_ = std::vector<Place>(1 << 12);
    std::vector<Made> made_;
    std::vector<Page> pages_ = std::vector<Page>(1 << 11);
    std::vector<Link> links_;
    uint32_t generation_ = 1;
    size_t used_ = 0, listed_ = 0;  // listed_: how many of made_ the pages' lists have
};

}  // namespace nx::nvn
