// The recorded lists by handle (nvn_cmd.cpp): a table the handle itself indexes, as a frame looks up thousands and a hash
// map missed the cache at each. No lock of its own.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace nx::nvn {

// A handle: the list's serial number, its slot, and whether it calls lists or dispatches. A serial number never comes
// again, so a dropped list's handle finds nothing once its slot has another list.
constexpr int kSlotBit = 1, kSerialBit = 25;
constexpr uint64_t kSlotMask = (uint64_t(1) << (kSerialBit - kSlotBit)) - 1;
constexpr uint64_t handle_serial(uint64_t handle) { return handle >> kSerialBit; }
constexpr size_t handle_slot_of(uint64_t handle) { return size_t(handle >> kSlotBit & kSlotMask); }
constexpr bool calls_or_dispatches(uint64_t handle) { return handle & 1; }

template <typename List>  // has a `handle`, set by add()
class LiveLists {
public:
    struct Slot {
        uint64_t handle = 0;
        std::shared_ptr<List> list;  // null: a free slot
        uint64_t used = 0;           // tick() when it was last looked up, 0: never
    };

    uint64_t add(std::shared_ptr<List> list, bool calls_or_dispatches) {
        size_t k = slots_.size();
        if (free_.empty()) slots_.emplace_back();
        else k = free_.back(), free_.pop_back();
        const uint64_t handle = ++serial_ << kSerialBit | uint64_t(k) << kSlotBit | uint64_t(calls_or_dispatches);
        list->handle = handle;
        slots_[k] = {handle, std::move(list), 0};
        live_++;
        return handle;
    }

    Slot* find(uint64_t handle) {
        const size_t k = handle_slot_of(handle);
        return k < slots_.size() && slots_[k].handle == handle && slots_[k].list ? &slots_[k] : nullptr;
    }

    // For the submit being replayed: the list lives, and is found, until the next begin_submit() even if dropped before.
    List* pin(uint64_t handle, uint64_t now) {
        if (Slot* s = find(handle)) {
            s->used = now;
            return s->list.get();
        }
        for (const auto& l : dropped_)
            if (l->handle == handle) return l.get();
        return nullptr;
    }

    void prefetch(uint64_t handle) const {
        if (const size_t k = handle_slot_of(handle); k < slots_.size()) __builtin_prefetch(&slots_[k], 1);
    }

    void drop(uint64_t handle) {
        Slot* s = find(handle);
        if (!s) return;
        if (s->used > submit_) dropped_.push_back(std::move(s->list));  // the submit may have its pointer
        *s = {};
        free_.push_back(uint32_t(handle_slot_of(handle)));
        live_--;
    }

    // What pin() gave is not used any more. Returns the dropped lists it kept: freed by the caller, without its lock.
    std::vector<std::shared_ptr<List>> begin_submit() {
        submit_ = tick();
        return std::exchange(dropped_, {});
    }

    uint64_t tick() { return ++clock_; }
    size_t live() const { return live_; }
    uint64_t last_serial() const { return serial_; }

private:
    std::vector<Slot> slots_;
    std::vector<uint32_t> free_;
    std::vector<std::shared_ptr<List>> dropped_;
    uint64_t serial_ = 0, clock_ = 0, submit_ = 0;
    size_t live_ = 0;
};

}  // namespace nx::nvn
