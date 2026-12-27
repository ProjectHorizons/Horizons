// What F1 and the launcher both use of their texts and dates (ui/i18n.h, ui/settings_catalog.h).
#include "ui/i18n.h"
#include "ui/settings_catalog.h"

#include <cstdio>
#include <string>

static int g_failed = 0;
#define CHECK(c) \
    do { \
        if (!(c)) g_failed++, std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c); \
    } while (0)

int main() {
    using namespace nx::ui;
    CHECK(days_in_month(2026, 12) == 31);
    CHECK(days_in_month(2026, 4) == 30);
    CHECK(days_in_month(2026, 2) == 28);
    CHECK(days_in_month(2024, 2) == 29);
    CHECK(days_in_month(2100, 2) == 28);
    CHECK(days_in_month(2000, 2) == 29);
    CHECK(days_in_month(2026, 13) == 31);  // out of range: the nearest month's
    CHECK(days_in_month(2026, 0) == 31);
    std::tm noon = local_time(1798372800);
    CHECK(std::mktime(&noon) == 1798372800);

    // Every language names what A does, taken out of its line of key hints.
    for (const UiLanguage& l : ui_languages()) {
        ui_set_language(l.code);
        const std::string a = choose_label();
        CHECK(a != "OK" && !a.empty() && a.find("  ") == std::string::npos);
        CHECK(a != "Select" || std::string(l.code) == "en");  // a missing text would show in English
    }
    ui_set_language("en");
    CHECK(choose_label() == "Select");
    ui_set_language("pt-BR");
    CHECK(choose_label() == "Selecionar");

    std::printf(g_failed ? "%d failed\n" : "ok\n", g_failed);
    return g_failed != 0;
}
