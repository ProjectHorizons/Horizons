// The recorded lists by handle (runtime/src/nvn/replay/nvn_live_lists.h) against plain maps, through random recordings, drops,
// lookups and submits. Exit code 0: a handle finds its own list or nothing, and a submit's lists live until the next.
#include <algorithm>
#include <cstdio>
#include <map>
#include <random>
#include <set>

#include "nvn/replay/nvn_live_lists.h"

namespace {
std::set<uint64_t> g_freed;
struct List {
    uint64_t handle = 0;
    ~List() { g_freed.insert(handle); }
};
}  // namespace

int main() {
    using namespace nx::nvn;
    std::mt19937 rng(1);
    auto below = [&](size_t n) { return size_t(rng() % n); };
    LiveLists<List> lists;
    std::vector<uint64_t> handles;          // every handle ever given
    std::map<uint64_t, List*> live, pinned;  // the model: what is not dropped; what this submit looked up
    size_t found = 0, stale = 0, kept = 0;
    for (int step = 0; step < 1'000'000; step++) {
        const size_t what = below(1000);
        // Mostly recent handles, so that live, dropped and dropped but pinned ones all come up.
        const uint64_t h = handles.empty() ? 0 : handles[handles.size() - 1 - below(std::min<size_t>(handles.size(), 300))];
        if (what < 100) {
            const bool calls = below(2);
            auto list = std::make_shared<List>();
            List* const p = list.get();
            const uint64_t made = lists.add(std::move(list), calls);
            const bool repeats = !handles.empty() && made <= handles.back();
            if (!made || p->handle != made || calls_or_dispatches(made) != calls || repeats) {
                std::printf("FAIL step %d: handle %llx\n", step, (unsigned long long)made);
                return 1;
            }
            handles.push_back(made), live[made] = p;
        } else if (what < 200) {
            lists.drop(h);
            kept += live.count(h) && pinned.count(h);
            live.erase(h);
        } else if (what < 999) {
            const List* const p = lists.pin(h, lists.tick());
            const auto l = live.find(h), q = pinned.find(h);
            const List* const want = l != live.end() ? l->second : q != pinned.end() ? q->second : nullptr;
            if (p != want || (p && g_freed.count(h))) {
                std::printf("FAIL step %d: list %llx\n", step, (unsigned long long)h);
                return 1;
            }
            if (p) pinned[h] = live.count(h) ? live[h] : pinned[h], found++;
            else stale++;
        } else {
            for (const auto& [k, p] : pinned)
                if (g_freed.count(k)) {
                    std::printf("FAIL step %d: list %llx freed during its submit\n", step, (unsigned long long)k);
                    return 1;
                }
            lists.begin_submit();
            pinned.clear();
        }
        if (lists.live() != live.size()) {
            std::printf("FAIL step %d: %zu lists live, not %zu\n", step, lists.live(), live.size());
            return 1;
        }
    }
    lists.begin_submit();
    if (g_freed.size() != handles.size() - live.size() || lists.find(0) || lists.find(~0ull)) {
        std::printf("FAIL: %zu freed of %zu dropped\n", g_freed.size(), handles.size() - live.size());
        return 1;
    }
    std::printf("%zu lists, %zu found, %zu of dropped ones, %zu dropped while in use\n", handles.size(), found, stale, kept);
}
