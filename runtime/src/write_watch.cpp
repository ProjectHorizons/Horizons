// Write watches: whether the CPU wrote a range since it was last asked, from page protection instead of hashing. A
// watched range is mapped read-only; the first write into one of its pages faults, the crash handler
// (platform_android.cpp, platform_mac.cpp) hands the address here first, and the page is made writable again, then
// marked written, so the store retries and succeeds. write_watch_take reads the mark, then re-protects the range: a
// store before the re-protection is in the memory the caller reads next, or its page is marked for the next take; one
// after it faults again. The other order on either side loses a store whose fault is taken meanwhile.
//
// For large textures the CPU writes without a flush (a glyph cache, say), which would otherwise be hashed in full every
// few frames. Only for game code's stores: the kernel writing into a read-only page fails the syscall instead
// (EFAULT), so it is kept to textures, and dropped with them. Windows asks the kernel instead (below). With
// NX_WRITE_WATCH=0 write_watch_add fails and callers hash the range instead.
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <utility>

#include "platform.h"

#if defined(_WIN32)
#include <vector>

#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace nx::plat {

#if !defined(_WIN32)
namespace {

struct Watch {
    std::atomic<uint64_t> addr{0};  // the caller's address (0: a free slot)
    std::atomic<uint64_t> begin{0}, end{0};  // the pages it covers
    uint64_t size = 0;                       // the caller's size
    bool fresh = false;                      // not taken yet: written
    std::atomic<uint64_t> pages{0};          // those written since the last take: the first << 32 | the end; 0: none
};
constexpr int kWatches = 16;
Watch g_watches[kWatches];

uint64_t page_size() {
    static const uint64_t p = uint64_t(sysconf(_SC_PAGESIZE));
    return p;
}

bool enabled() {
    static const bool on = [] {
        const char* e = std::getenv("NX_WRITE_WATCH");
        return !(e && e[0] == '0');
    }();
    return on;
}

}  // namespace

bool write_watch_add(uint64_t addr, uint64_t size) {
    if (!enabled() || !addr || !size) return false;
    uint64_t ps = page_size(), b = addr & ~(ps - 1), e = (addr + size + ps - 1) & ~(ps - 1);
    for (Watch& w : g_watches) {
        uint64_t expected = 0;
        if (!w.addr.compare_exchange_strong(expected, addr)) continue;
        w.begin = b, w.end = e, w.size = size, w.fresh = true, w.pages = 0;
        if (mprotect(reinterpret_cast<void*>(b), e - b, PROT_READ) != 0) {
            w.addr = 0;
            return false;
        }
        return true;
    }
    return false;
}

void write_watch_remove(uint64_t addr) {
    for (Watch& w : g_watches)
        if (w.addr == addr) {
            mprotect(reinterpret_cast<void*>(w.begin.load()), w.end - w.begin, PROT_READ | PROT_WRITE);
            w.begin = w.end = 0;
            w.addr = 0;
        }
}

bool write_watch_take(uint64_t addr, uint64_t* lo, uint64_t* hi) {
    if (lo) *lo = 0, *hi = UINT64_MAX;  // unknown: all of it
    for (Watch& w : g_watches)
        if (w.addr == addr) {
            const uint64_t pages = w.pages.exchange(0);
            mprotect(reinterpret_cast<void*>(w.begin.load()), w.end - w.begin, PROT_READ);
            if (std::exchange(w.fresh, false)) return true;
            if (lo && !pages) *lo = *hi = 0;  // nothing written
            if (lo && pages) {  // the written pages, clipped to the caller's range and made relative to it
                const uint64_t a = w.begin + (pages >> 32) * page_size(), b = w.begin + uint32_t(pages) * page_size();
                *lo = a > addr ? a - addr : 0;
                *hi = std::max(*lo, std::min<uint64_t>(b - addr, w.size));
            }
            return pages != 0;
        }
    return true;
}

bool write_watch_fault(void* at) {
    const uint64_t a = reinterpret_cast<uint64_t>(at), page = a & ~(page_size() - 1);
    bool hit = false;
    for (Watch& w : g_watches)
        if (w.addr && a >= w.begin && a < w.end) {
            if (!hit) mprotect(reinterpret_cast<void*>(page), page_size(), PROT_READ | PROT_WRITE);
            hit = true;
            const uint64_t n = (page - w.begin) / page_size();
            uint64_t was = w.pages, now;
            do now = was ? std::min(was >> 32, n) << 32 | std::max<uint64_t>(uint32_t(was), n + 1) : n << 32 | (n + 1);
            while (!w.pages.compare_exchange_weak(was, now));
        }
    return hit;
}
#else
// Windows: the guest's ranges are reserved with MEM_WRITE_WATCH (platform_win.cpp), so the kernel keeps which pages
// were written, by the kernel's own writes too: nothing is protected and no fault is taken. A range outside them fails
// write_watch_add (the caller hashes it, as before).
namespace {

struct Watch {
    std::atomic<uint64_t> addr{0};  // the caller's address (0: a free slot)
    uint64_t begin = 0, end = 0;     // the pages it covers
    uint64_t size = 0;               // the caller's size
    bool fresh = false;              // not taken yet: written
};
constexpr int kWatches = 16;
Watch g_watches[kWatches];

bool enabled() {
    static const bool on = [] {
        const char* e = std::getenv("NX_WRITE_WATCH");
        return !(e && e[0] == '0');
    }();
    return on;
}

}  // namespace

bool write_watch_add(uint64_t addr, uint64_t size) {
    if (!enabled() || !addr || !size) return false;
    const uint64_t b = addr & ~0xFFFull, e = (addr + size + 0xFFF) & ~0xFFFull;
    if (ResetWriteWatch(reinterpret_cast<void*>(b), SIZE_T(e - b)) != 0) return false;
    for (Watch& w : g_watches) {
        uint64_t expected = 0;
        if (!w.addr.compare_exchange_strong(expected, addr)) continue;
        w.begin = b, w.end = e, w.size = size, w.fresh = true;
        return true;
    }
    return false;
}

void write_watch_remove(uint64_t addr) {
    for (Watch& w : g_watches)
        if (w.addr == addr) w.begin = w.end = 0, w.addr = 0;
}

bool write_watch_take(uint64_t addr, uint64_t* lo, uint64_t* hi) {
    if (lo) *lo = 0, *hi = UINT64_MAX;  // unknown: all of it
    for (Watch& w : g_watches)
        if (w.addr == addr) {
            thread_local std::vector<void*> pages;
            pages.resize(size_t((w.end - w.begin) >> 12));
            ULONG_PTR n = pages.size();
            DWORD granularity = 0;
            if (GetWriteWatch(WRITE_WATCH_FLAG_RESET, reinterpret_cast<void*>(w.begin), SIZE_T(w.end - w.begin),
                              pages.data(), &n, &granularity) != 0)
                return true;
            const bool was = w.fresh;
            w.fresh = false;
            if (n) {  // the written pages, clipped to the caller's range and made relative to it
                uint64_t a = UINT64_MAX, b = 0;
                for (ULONG_PTR k = 0; k < n; k++) {
                    const uint64_t page = uint64_t(pages[k]);
                    a = std::min(a, page), b = std::max(b, page + granularity);
                }
                a = a > addr ? a - addr : 0;
                b = std::min<uint64_t>(b - addr, w.size);
                if (lo) *lo = a, *hi = std::max(a, b);
                return true;
            }
            if (lo && !was) *lo = *hi = 0;  // nothing written
            return was;
        }
    return true;
}

bool write_watch_fault(void*) { return false; }
#endif

}  // namespace nx::plat
