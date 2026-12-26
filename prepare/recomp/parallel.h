// A loop over several threads.
#pragma once

#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace rc {

inline unsigned threads_of(unsigned jobs) { return jobs ? jobs : std::max(1u, std::thread::hardware_concurrency()); }

// fn(k, thread) for every k < n in no order, on `jobs` threads (thread < jobs). What one throws is thrown here.
template <class Fn>
void parallel(size_t n, unsigned jobs, Fn&& fn) {
    constexpr size_t STEP = 64;
    std::atomic<size_t> next{0};
    std::exception_ptr error;
    std::mutex mx;
    auto work = [&](unsigned thread) {
        try {
            for (size_t lo; (lo = next.fetch_add(STEP)) < n;)
                for (size_t k = lo; k < std::min(lo + STEP, n); k++) fn(k, thread);
        } catch (...) {
            next = n;
            std::lock_guard<std::mutex> l(mx);
            error = std::current_exception();
        }
    };
    std::vector<std::thread> pool;
    for (unsigned t = 1; t < jobs && t * STEP < n; t++) pool.emplace_back(work, t);
    work(0);
    for (std::thread& t : pool) t.join();
    if (error) std::rethrow_exception(error);
}

}  // namespace rc
