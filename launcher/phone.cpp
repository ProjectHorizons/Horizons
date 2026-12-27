#include "phone.h"

#include "nav.h"
#include "pages.h"
#include "rows.h"
#include "touch.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace launcher {

#if !defined(__ANDROID__)
Insets insets() { return {}; }  // a computer's window has none
#endif

namespace {

struct Tab {
    Page page;
    const char* name;
    int icon;
};
constexpr Tab kTabs[] = {{Page::Home, "launcher.home", nx::ui::kIconHouse},
                         {Page::Mods, "launcher.mods.title", nx::ui::kIconPuzzle},
                         {Page::Saves, "launcher.home.saves", nx::ui::kIconFolder},
                         {Page::SettingsList, "launcher.settings.title", nx::ui::kIconGear}};
constexpr float kBottomTabs = 120, kSideTabs = 140, kHeader = 98, kLowHeader = 80;
constexpr float kWaveIn = 6, kWaveHigh = 4, kWaveSpeed = 16;  // the bars' wavy edge: how far in, how high, design px a second

std::string g_name;
bool g_side = false;  // the tabs at the left: the page starts with its name, no header over it
nx::ui::HzRect g_page_rect;

ImFont* large() { return g_fonts.large ? g_fonts.large : g_body; }

void overlay(const char* id, ImVec2 at, ImVec2 size) {
    ImGui::SetNextWindowPos(at, ImGuiCond_Always);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    // Not NoBringToFrontOnFocus, as the page has: it would also start behind the page.
    ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                  ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav);
    ImGui::PopStyleVar();
}

// The header's and the tabs' blue from a to b, one wave along its inner edge: the header's drifts right, the tabs' left.
enum class Edge { Bottom, Top, Right };
void wavy_bar(ImDrawList* dl, ImVec2 a, ImVec2 b, Edge edge) {
    const bool side = edge == Edge::Right;
    const float along = side ? b.y - a.y : b.x - a.x, out = S(2);  // `out`: past the screen's sides, whose edge is not blurred
    const float moved = float(std::fmod(ImGui::GetTime() * kWaveSpeed * g_scale / along, 1.0)) * (edge == Edge::Bottom ? -1 : 1);
    const auto in = [&](float t) { return S(kWaveIn) + S(kWaveHigh) * std::sin((t + moved) * 2 * IM_PI); };
    constexpr int n = 48;
    // all clockwise, which ImGui's edges need
    if (edge == Edge::Bottom) dl->PathLineTo(ImVec2(a.x - out, a.y - out)), dl->PathLineTo(ImVec2(b.x + out, a.y - out));
    if (edge == Edge::Top) dl->PathLineTo(ImVec2(b.x + out, b.y + out)), dl->PathLineTo(ImVec2(a.x - out, b.y + out));
    if (side) dl->PathLineTo(ImVec2(a.x - out, b.y + out)), dl->PathLineTo(ImVec2(a.x - out, a.y - out));
    for (int i = 0; i <= n; i++) {
        const float t = float(edge == Edge::Bottom ? n - i : i) / n, p = -out + (along + 2 * out) * t;
        dl->PathLineTo(side ? ImVec2(b.x - in(t), a.y + p) : ImVec2(a.x + p, edge == Edge::Top ? a.y + in(t) : b.y - in(t)));
    }
    dl->PathFillConcave(nx::ui::kHzHeader);
}

// "< Name", its middle at `y`; `h` is as tall as the finger may hit it. Without a page to go back to, the name alone.
void name_and_back(ImVec2 at, float y, float h, ImU32 ink) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float fs = font_size(g_body) * 1.45f;
    float x = at.x;
    if (can_go_back()) {
        ImGui::SetCursorScreenPos(ImVec2(at.x - S(16), y - h * 0.5f));
        if (ImGui::InvisibleButton("##back", ImVec2(S(60) + measure(large(), fs, g_name.c_str(), -1).x, h))) go_back();
        const ImVec2 c(at.x + S(6), y);
        const ImVec2 pts[3] = {ImVec2(c.x + S(5), c.y - S(10)), ImVec2(c.x - S(5), c.y), ImVec2(c.x + S(5), c.y + S(10))};
        dl->AddPolyline(pts, 3, ink, 0, S(4));
        x += S(30);
    }
    const float room = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - x - S(16);
    const std::string name = nx::ui::hz_fit_text(g_name, room, large(), fs);
    dl->AddText(large(), fs, ImVec2(x, y - text_middle(large(), fs)), ink, name.c_str());
}

void header(float height, float top) {
    const float wide = ImGui::GetIO().DisplaySize.x;
    overlay("##header", ImVec2(0, 0), ImVec2(wide, height));
    wavy_bar(ImGui::GetWindowDrawList(), ImVec2(0, 0), ImVec2(wide, height), Edge::Bottom);
    const float end = height - S(kWaveIn + kWaveHigh);  // the wave's highest
    // as far apart as on a computer: they would overlap in half a phone's width
    nx::ui::hz_clouds(ImGui::GetWindowDrawList(), ImVec2(0, 0), ImVec2(std::max(wide, S(1180)), end), g_scale);
    const float y = (top + end) * 0.5f, left = insets().left;
    if (g_page == Page::Home || g_page == Page::Welcome)
        nx::ui::hz_wordmark(ImGui::GetWindowDrawList(), g_fonts, ImVec2(left + S(240), y), "Horizons", g_scale * 0.76f);
    else
        name_and_back(ImVec2(left + S(24), y), y, height - top, kWhite);
    ImGui::End();
}

void tab_bar() {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const Insets e = insets();
    const float thick = g_side ? S(kSideTabs) + e.left : S(kBottomTabs) + e.bottom;
    const ImVec2 at = g_side ? ImVec2(0, 0) : ImVec2(0, ds.y - thick), size = g_side ? ImVec2(thick, ds.y) : ImVec2(ds.x, thick);
    overlay("##tabs", at, size);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float along = g_side ? size.y : size.x;
    wavy_bar(dl, at, ImVec2(at.x + size.x, at.y + size.y), g_side ? Edge::Right : Edge::Top);
    const float fs = font_size(g_body) * 0.92f, start = g_side ? S(20) + e.top : S(8);
    const float cell = (along - 2 * start) / float(std::size(kTabs));
    for (size_t i = 0; i < std::size(kTabs); i++) {
        const Tab& t = kTabs[i];
        const float mid = start + cell * (float(i) + 0.5f);
        const ImVec2 c = g_side ? ImVec2(e.left + S(66), mid - S(12)) : ImVec2(mid, at.y + S(50));
        const bool on = t.page == tab_of(g_page);
        if (on) dl->AddRectFilled(ImVec2(c.x - S(36), c.y - S(21)), ImVec2(c.x + S(36), c.y + S(21)), nx::ui::kHzStrip, S(21));
        nx::ui::hz_icon(dl, t.icon, c, S(32), on ? nx::ui::kHzTabSel : kWhite);
        const char* name = tr(t.name);
        float size_of = fs;
        ImVec2 ts = measure(large(), size_of, name, -1);
        if (const float room = (g_side ? S(kSideTabs) : cell) - S(12); ts.x > room)
            size_of *= room / ts.x, ts = measure(large(), size_of, name, -1);
        dl->AddText(large(), size_of, ImVec2(c.x - ts.x * 0.5f, c.y + S(24)), kWhite, name);
        ImGui::SetCursorScreenPos(g_side ? ImVec2(0, start + cell * float(i)) : ImVec2(start + cell * float(i), at.y));
        ImGui::PushID(int(i));
        if (ImGui::InvisibleButton("##tab", g_side ? ImVec2(thick, cell) : ImVec2(cell, thick))) open_page(t.page);
        ImGui::PopID();
    }
    ImGui::End();
}

// What the footer says on a computer
void note() {
    if (ImGui::GetTime() >= g_toast_until) return;
    const float fs = font_size(g_body), pad = S(20), room = g_page_rect.max.x - g_page_rect.min.x - S(40) - 2 * pad;
    const ImVec2 ts = measure(g_body, fs, g_toast.c_str(), room);
    const ImVec2 b((g_page_rect.min.x + g_page_rect.max.x + ts.x) * 0.5f + pad, g_page_rect.max.y - S(18));
    const ImVec2 a(b.x - ts.x - 2 * pad, b.y - ts.y - S(24));
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(a, b, nx::ui::kHzTabSel, S(22));
    dl->AddText(g_body, fs, ImVec2(a.x + pad, a.y + S(12)), kWhite, g_toast.c_str(), nullptr, room + 1);
}

float header_height() { return S(phone_upright() ? kHeader : kLowHeader) + insets().top; }

}  // namespace

bool phone_upright() { return ImGui::GetIO().DisplaySize.x < ImGui::GetIO().DisplaySize.y; }

nx::ui::HzRect phone_frame(bool tabs) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const Insets e = insets();
    g_side = tabs && !phone_upright();
    g_page_rect = {ImVec2(e.left, e.top), ImVec2(ds.x - e.right, ds.y - e.bottom)};
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), ds, nx::ui::kHzPage);
    if (g_side) {
        g_page_rect.min.x += S(kSideTabs);
    } else {  // up to the waves' farthest: it scrolls under them
        g_page_rect.min.y = header_height() - S(kWaveIn + kWaveHigh);
        if (tabs) g_page_rect.max.y -= S(kBottomTabs - kWaveIn - kWaveHigh);
    }
    if (e.keyboard > 0) g_page_rect.max.y = std::min(ds.y - e.keyboard, g_page_rect.max.y);
    g_name.clear();
    return g_page_rect;
}

void phone_title(const char* title) {
    g_name = title;
    if (!g_side) return;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    name_and_back(p, p.y + S(28), S(56), kMint);
    ImGui::SetCursorScreenPos(p);
    row_end(ImVec2(0, S(58)));
}

void phone_scroll() {
    nx::ui::hz_drag_scroll(false, g_scale);
    static bool typing = false;
    const bool keyboard = insets().keyboard > 0;
    const ImGuiPlatformImeData& ime = ImGui::GetCurrentContext()->PlatformImeData;
    if (typing && !keyboard && ime.WantVisible) ImGui::ClearActiveID();  // Back put the keyboard away: the text stays
    if (keyboard && !typing && ime.WantVisible)
        ImGui::SetScrollY(ImGui::GetScrollY() + scroll_into_view(ime.InputPos.y - S(12), ime.InputPos.y + ime.InputLineHeight + S(24),
                                                                 ImGui::GetWindowPos().y, g_page_rect.max.y));
    typing = keyboard;
}

void phone_over(bool tabs) {
    if (!g_side) header(header_height(), insets().top);
    if (tabs && insets().keyboard <= 0) tab_bar();
    note();
}

}  // namespace launcher
