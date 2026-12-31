// When things last changed, by a hash of their key: the replay keeps what a texture handle resolves to from submit to
// submit (nvn_sets.cpp) while nothing it was made from changed. Keys that share an entry only cost a lookup more.
// Epochs are nvn_incarnation.cpp's. Written under objects_lock (alone); a replay reads it without, after its mark.
#pragma once

#include <atomic>
#include <cstdint>

namespace nx::nvn {

class ChangeTable {
public:
    void changed(uint64_t key, uint64_t epoch) { at_[index(key)].store(epoch, std::memory_order_relaxed); }
    // Whether what was read of `key` at `mark` holds at every later mark so far. Not when it changed in the mark's own
    // epoch: some changes start no new one, and may have come after the read.
    bool same_since(uint64_t key, uint64_t mark) const { return at_[index(key)].load(std::memory_order_relaxed) < mark; }
    static uint64_t slot_key(uint64_t pool, uint32_t id) { return pool + (uint64_t(id) + 1) * 0xC2B2AE3D27D4EB4Full; }

private:
    static constexpr int kBits = 12;
    static uint32_t index(uint64_t key) { return uint32_t(key * 0x9E3779B97F4A7C15ull >> (64 - kBits)); }
    std::atomic<uint64_t> at_[size_t(1) << kBits] = {};
};

}  // namespace nx::nvn
