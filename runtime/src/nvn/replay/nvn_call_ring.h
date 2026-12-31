// The ring the replay thread's Vulkan calls go through to the recorder thread (nvn_vk_defer.cpp), apart so that
// tests/nvn/call_ring_test.cpp can run it. One writer, one reader; positions only grow, position p is byte p % bytes.
#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

namespace nx::nvn {

struct CallRing {
    using Exec = void (*)(const uint8_t* payload);
    struct Header {
        Exec exec;      // null: skip to the start of the ring
        uint32_t size;  // header + payload, 16-byte multiple
    };

    uint8_t* ring = nullptr;
    uint64_t bytes = 0;
    std::atomic<uint64_t> head{0}, tail{0};  // bytes written by the replay thread / executed by the recorder
    std::atomic<bool> sleeping{false};
    std::mutex lock;
    std::condition_variable cv;
    uint64_t reserved = 0;  // size of the call being written

    void wake() {
        // The head's store before the look at `sleeping`: the recorder does the two the other way round, so one of
        // them sees the other.
        std::atomic_thread_fence(std::memory_order_seq_cst);
        if (sleeping.load(std::memory_order_seq_cst)) {
            std::lock_guard lk(lock);
            cv.notify_all();
        }
    }

    // Room for `n` bytes of payload; the caller fills it and calls publish(). Never straddles the end of the ring.
    uint8_t* reserve(Exec exec, size_t n) {
        const uint64_t size = (sizeof(Header) + n + 15) & ~15ull;
        uint64_t h = head.load(std::memory_order_relaxed);
        uint64_t at = h % bytes;
        if (at + size > bytes) {  // skip to the start
            const uint64_t skip = bytes - at;
            while (h + skip + size - tail.load(std::memory_order_acquire) > bytes) std::this_thread::yield();
            Header* to = reinterpret_cast<Header*>(ring + at);
            to->exec = nullptr, to->size = uint32_t(skip);
            h += skip;
            head.store(h, std::memory_order_release);
            at = 0;
        }
        while (h + size - tail.load(std::memory_order_acquire) > bytes) wake(), std::this_thread::yield();
        Header* to = reinterpret_cast<Header*>(ring + at);
        to->exec = exec, to->size = uint32_t(size);
        reserved = size;
        return reinterpret_cast<uint8_t*>(to + 1);
    }

    // `submit`: a queue submit. The replay's copies into write-combined memory must have left this CPU before the
    // recorder can hand them to the GPU: on x86 a seq_cst store waits for them, a release store does not.
    void publish(bool submit = false) {
        const uint64_t h = head.load(std::memory_order_relaxed) + reserved;
        head.store(h, submit ? std::memory_order_seq_cst : std::memory_order_release);
        // The replay makes a call about every microsecond (~5300 a frame on the island) and the recorder runs them much
        // faster, so it is always caught up: woken for each call, both sides paid a syscall per call; kept awake by
        // spinning between calls, it took ~65% of a core. Woken 64 KB at a time (or by a submit or a drain), it sleeps
        // in between (~15% of a core). Island at 120, 16 processes of background load: 108-110 -> 114-117 fps, process CPU 3.6 -> 3.0
        // cores; without the load the same 120 fps and replay time.
        // 256 KB at a time and no wake at the submit, the replay waited longer for it at its end: 4.98 ms, 4.68 so.
        if (h - tail.load(std::memory_order_relaxed) >= 64 << 10) wake();
    }

    bool empty() const { return tail.load(std::memory_order_acquire) == head.load(std::memory_order_seq_cst); }

    // Replay thread: until everything published has run.
    void drain() {
        const uint64_t h = head.load(std::memory_order_seq_cst);
        wake();
        for (int k = 0; tail.load(std::memory_order_acquire) != h; k++)
            if (k > 1000) {
                std::unique_lock lk(lock);
                cv.wait_for(lk, std::chrono::microseconds(200), [&] { return tail.load(std::memory_order_acquire) == h; });
            }
    }

    // Recorder thread, one turn: runs what is waiting, or sleeps until enough is (publish), a submit or a drain.
    void run() {
        uint64_t t = tail.load(std::memory_order_relaxed), h = head.load(std::memory_order_acquire);
        for (int k = 0; k < 200 && h == t; k++) h = head.load(std::memory_order_acquire);
        if (h == t) {
            std::unique_lock lk(lock);
            sleeping.store(true, std::memory_order_seq_cst);
            cv.wait(lk, [&] { return head.load(std::memory_order_seq_cst) != t; });
            sleeping.store(false, std::memory_order_relaxed);
            return;
        }
        while (t != h) {
            const Header* c = reinterpret_cast<const Header*>(ring + t % bytes);
            if (c->exec) c->exec(reinterpret_cast<const uint8_t*>(c + 1));
            t += c->size;
            tail.store(t, std::memory_order_release);
        }
        // A drain may be waiting. The lock orders the tail before its check: between its check and its wait, a
        // notify without the lock was lost and the drain slept out its timeout (1 ms with the timer's resolution).
        { std::lock_guard lk(lock); }
        cv.notify_all();
    }
};

}  // namespace nx::nvn
