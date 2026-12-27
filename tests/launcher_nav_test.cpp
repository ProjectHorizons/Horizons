// Where Back leads from the launcher's pages, and which tab stays selected (launcher/nav.h).
#include "nav.h"

#include <cstdio>
#include <initializer_list>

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
    CHECK(parent_of(Page::Report) == Page::Home);
    CHECK(parent_of(Page::Home) == Page::Home);
    CHECK(parent_of(Page::Video) == Page::Video);

    CHECK(tab_of(Page::Backups) == Page::Home);
    CHECK(tab_of(Page::ModOne) == Page::Home);
    CHECK(tab_of(Page::Video) == Page::Video);
    CHECK(tab_of(Page::Preparing) == Page::Preparing);

    // The phone: Mods, Saves and Settings are tabs, and the settings' pages open from a list
    CHECK(parent_of(Page::Mods, true) == Page::Mods);
    CHECK(parent_of(Page::ModOne, true) == Page::Mods);
    CHECK(parent_of(Page::Video, true) == Page::SettingsList);
    CHECK(parent_of(Page::Credits, true) == Page::SettingsList);
    CHECK(parent_of(Page::GameFiles, true) == Page::SettingsList);
    CHECK(parent_of(Page::Report, true) == Page::SettingsList);
    CHECK(parent_of(Page::AddOns, true) == Page::GameFiles);
    CHECK(tab_of(Page::Backups, true) == Page::Saves);
    CHECK(tab_of(Page::AddOns, true) == Page::SettingsList);
    CHECK(tab_of(Page::Home, true) == Page::Home);
    CHECK(tab_of(Page::Prepare, true) == Page::Prepare);

    CHECK(within(Page::Backups, Page::Saves));
    CHECK(within(Page::Saves, Page::Saves));
    CHECK(!within(Page::Mods, Page::Saves));

    for (const bool phone : {false, true})
        for (int p = 0; p < int(Page::Count); p++) {  // no page is its own grandparent
            Page q = Page(p);
            for (int step = 0; step < int(Page::Count) && parent_of(q, phone) != q; step++) q = parent_of(q, phone);
            CHECK(parent_of(q, phone) == q);
        }
    std::printf(g_failed ? "%d failed\n" : "ok\n", g_failed);
    return g_failed != 0;
}
