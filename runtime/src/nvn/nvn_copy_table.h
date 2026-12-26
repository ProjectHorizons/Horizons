// The copies a submit made of guest memory, by address (nvn_dedup.cpp): open addressing, a new generation empties it.
#pragma once
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace nx::nvn {

template <typename Copy>
class CopyTable {
public:
    // p's copy, null when there is none. Valid until the next call that is not find().
    const Copy* find(const uint8_t* p) const {
        const Slot& s = slots_[at(p)];
        return s.generation == generation_ && s.bytes ? &s.copy : nullptr;
    }

    void put(const uint8_t* p, uint64_t bytes, const Copy& copy) {  // in place of p's copy
        size_t k = at(p);
        if (slots_[k].generation != generation_) {
            if (++used_ * 2 > slots_.size()) grow(), k = at(p);
        }
        slots_[k] = {p, generation_, bytes, copy};
        made_.push_back({p, bytes});
    }

    void invalidate(const uint8_t* p, uint64_t bytes) {  // forgets every copy of any of these bytes
        size_t kept = 0;
        for (const auto& [q, n] : made_) {
            if (q < p + bytes && q + n > p) {
                Slot& s = slots_[at(q)];
                if (s.bytes == n) s.bytes = 0;  // else put() replaced it: an entry of its own
            } else {
                made_[kept++] = {q, n};
            }
        }
        made_.resize(kept);
    }

    void clear() { generation_++, used_ = 0, made_.clear(); }

private:
    struct Slot {
        const uint8_t* p = nullptr;
        uint64_t generation = 0, bytes = 0;  // bytes 0: forgotten, its place kept for the search past it
        Copy copy{};
    };

    size_t at(const uint8_t* p) const {  // its slot, or the free one for it
        const size_t mask = slots_.size() - 1;
        size_t k = size_t(uint64_t(uintptr_t(p)) * 0x9E3779B97F4A7C15ull >> 32) & mask;
        while (slots_[k].generation == generation_ && slots_[k].p != p) k = (k + 1) & mask;
        return k;
    }

    void grow() {
        std::vector<Slot> old(slots_.size() * 2);
        old.swap(slots_);
        for (const Slot& s : old)
            if (s.generation == generation_) slots_[at(s.p)] = s;
    }

    std::vector<Slot> slots_ = std::vector<Slot>(1 << 12);
    std::vector<std::pair<const uint8_t*, uint64_t>> made_;  // what invalidate() looks through
    uint64_t generation_ = 1;
    size_t used_ = 0;
};

}  // namespace nx::nvn
