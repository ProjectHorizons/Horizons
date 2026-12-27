// Where Back leads from the launcher's pages, and which tab stays selected (launcher/nav.h).
#include "nav.h"

#include <cstdio>

static int g_failed = 0;
#define CHECK(c) \
    do { \
        if (!(c)) g_failed++, std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c); \
    } while (0)

int main() {
    using namespace launcher;
    CHECK(parent_of(Page::Mods) == Page::Home);
    CHECK(parent_of(Page::ModOne) == Page::Mods);
    CHECK(parent_of(Page::Saves) == Page::Home);
    CHECK(parent_of(Page::SaveOne) == Page::Saves);
    CHECK(parent_of(Page::SaveImport) == Page::Saves);
    CHECK(parent_of(Page::Backups) == Page::SaveOne);
    CHECK(parent_of(Page::AddOns) == Page::Home);
    CHECK(parent_of(Page::Home) == Page::Home);
    CHECK(parent_of(Page::Video) == Page::Video);

    CHECK(tab_of(Page::Backups) == Page::Home);
    CHECK(tab_of(Page::ModOne) == Page::Home);
    CHECK(tab_of(Page::Video) == Page::Video);
    CHECK(tab_of(Page::Preparing) == Page::Preparing);

    CHECK(within(Page::Backups, Page::Saves));
    CHECK(within(Page::Saves, Page::Saves));
    CHECK(!within(Page::Mods, Page::Saves));

    for (int p = 0; p < int(Page::Count); p++) {  // no page is its own grandparent
        Page q = Page(p);
        for (int step = 0; step < int(Page::Count) && parent_of(q) != q; step++) q = parent_of(q);
        CHECK(parent_of(q) == q);
    }
    std::printf(g_failed ? "%d failed\n" : "ok\n", g_failed);
    return g_failed != 0;
}
