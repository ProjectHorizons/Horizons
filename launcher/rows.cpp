#include "rows.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace launcher {

float g_scale = 1;
ImFont* g_title = nullptr;
// The titles are Nunito (the wordmark alone is Fredoka): ThemeFonts::large drawn at the em Fredoka had at the title's
// 30 px. ImGui sizes a font by its line, Fredoka's 1.21 em and Nunito's 1.364: 30 / 1.21 * 1.364 = 33.8 px of 42.
float g_title_em = 1;
ImFont* g_body = nullptr;
nx::ui::ThemeFonts g_fonts;
float g_card_right = 0;
bool g_animating = false;
bool g_value_focused = false;
std::string g_banner;
std::string g_footer;
std::string g_toast;
double g_toast_until = 0;
std::vector<NavItem> g_nav_items;
int g_nav_section = -1;

void nav_item(bool primary, bool list_row) {
    if (g_nav_section < 0) return;
    ImGuiContext& ctx = *ImGui::GetCurrentContext();
    const ImGuiLastItemData& item = ctx.LastItemData;
    if (ctx.CurrentWindow->SkipItems || !item.ID || (item.ItemFlags & ImGuiItemFlags_Disabled)) return;
    g_nav_items.push_back({item.ID, ctx.CurrentWindow, ctx.CurrentFocusScopeId, item.NavRect, g_nav_section, primary, list_row});
}

void nav_focus(const NavItem& item) {
    ImGui::ClearActiveID();
    ImGui::FocusWindow(item.window);
    // Discard ImGui's pending default focus, which otherwise selects the header on the next frame.
    ImGuiContext& ctx = *ImGui::GetCurrentContext();
    ctx.NavInitRequest = false;
    ctx.NavInitRequestFromMove = false;
    ctx.NavInitResult.Clear();
    ImGui::NavMoveRequestCancel();
    ImRect relative(ImVec2(item.rect.Min.x - item.window->Pos.x, item.rect.Min.y - item.window->Pos.y),
                    ImVec2(item.rect.Max.x - item.window->Pos.x, item.rect.Max.y - item.window->Pos.y));
    ImGui::SetNavID(item.id, ImGuiNavLayer_Main, item.focus_scope, relative);
    ctx.NavIdIsAlive = true;
    ImGui::SetNavCursorVisibleAfterMove();  // the focused item lit, not the hovered one (hz_nav_driving)
    ImGui::ScrollToRectEx(item.window, item.rect, ImGuiScrollFlags_KeepVisibleEdgeY);
}

// These controls draw their own focus outline but still use ImGui's gamepad navigation.
bool nav_card(const char* id, ImVec2 size, bool primary, bool list_row) {
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    bool pressed = ImGui::InvisibleButton(id, size, ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    nav_item(primary, list_row);
    return pressed;
}

void toast(const std::string& t) {
    g_toast = t;
    g_toast_until = ImGui::GetTime() + std::clamp(double(t.size()) * 0.1, 4.0, 20.0);  // time to read a long one
}

float font_size(ImFont* f) { return f->FontSize * ImGui::GetIO().FontGlobalScale * (f == g_title ? g_title_em : 1.0f); }

ImVec2 measure(ImFont* f, float size, const char* text, float wrap) {
    return f->CalcTextSizeA(size, FLT_MAX, wrap, text);
}

// Wrap to at most `max_lines` (ellipsis if longer). Used for mod tile titles.
std::string fit_wrapped_lines(const char* text, float wrap_w, int max_lines) {
    if (!text || !*text || max_lines < 1) return {};
    ImFont* font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize();
    const float line_h = ImGui::GetTextLineHeight();
    const float limit = line_h * float(max_lines) + 0.5f;
    if (font->CalcTextSizeA(fs, FLT_MAX, wrap_w, text).y <= limit) return text;
    const std::string src(text);
    size_t lo = 0, hi = src.size();
    while (lo < hi) {
        const size_t mid = (lo + hi + 1) / 2;
        const std::string cand = src.substr(0, mid) + "...";
        if (font->CalcTextSizeA(fs, FLT_MAX, wrap_w, cand.c_str()).y <= limit) lo = mid;
        else hi = mid - 1;
    }
    // Prefer cutting on a space when the ellipsis still fits.
    size_t cut = lo;
    while (cut > 0 && src[cut - 1] != ' ') --cut;
    if (cut < lo / 2) cut = lo;
    while (cut > 0 && src[cut - 1] == ' ') --cut;
    return src.substr(0, cut) + "...";
}

// The board's stitched edge: a dashed rounded rectangle.
void draw_stitch(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, ImU32 color, float thick) {
    dl->PathRect(a, b, rounding);
    ImVector<ImVec2> pts;
    pts.swap(dl->_Path);
    dl->PathClear();
    if (pts.Size < 2) return;
    pts.push_back(pts[0]);
    const float on = S(6), period = S(12);
    float d = 0;
    for (int k = 1; k < pts.Size; k++) {
        ImVec2 p = pts[k - 1], q = pts[k];
        float len = std::sqrt((q.x - p.x) * (q.x - p.x) + (q.y - p.y) * (q.y - p.y));
        for (float s = 0; s < len;) {
            float phase = std::fmod(d + s, period), step = std::min(len - s, phase < on ? on - phase : period - phase);
            if (phase < on) {
                float t0 = s / len, t1 = (s + step) / len;
                dl->AddLine(ImVec2(p.x + (q.x - p.x) * t0, p.y + (q.y - p.y) * t0),
                            ImVec2(p.x + (q.x - p.x) * t1, p.y + (q.y - p.y) * t1), color, thick);
            }
            s += std::max(step, 0.01f);
        }
        d += len;
    }
}

// A face with a lip under it (the Importer's buttons); pressed, it sinks onto the lip.
// `lift` (hovered) raises the face off its lip, which stays where it is.
void lip_shape(ImDrawList* dl, ImVec2 p, ImVec2 size, float lip, float rounding, ImU32 face, ImU32 lip_col,
               ImU32 border, float border_w, bool down, float lift) {
    if (down) lift = 0;
    if (!down)
        dl->AddRectFilled(ImVec2(p.x, p.y + lip - lift), ImVec2(p.x + size.x, p.y + size.y + lip), lip_col, rounding);
    ImVec2 a(p.x, p.y + (down ? lip : -lift)), b(a.x + size.x, a.y + size.y);
    dl->AddRectFilled(a, b, face, rounding);
    if (border_w > 0) dl->AddRect(a, b, border, rounding, 0, border_w);
}

ImU32 mix(ImU32 a, ImU32 b, float t) {
    return ImGui::ColorConvertFloat4ToU32(ImLerp(col4(a), col4(b), std::clamp(t, 0.0f, 1.0f)));
}

// Keyboard or controller focus (not a mouse click's).
bool nav_focused() { return ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible; }

// The last item's hover, eased in and out (about 0.1 s) and kept per item in the window's storage; a hovered
// clickable item shows the pointing hand. Frames are drawn at full rate while one is on its way (pages_busy).
float hover_anim(bool clickable) {
    bool hov = clickable && ImGui::IsItemHovered();
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    float* v = ImGui::GetStateStorage()->GetFloatRef(ImGui::GetItemID() ^ 0x5eedu, 0.0f);
    float target = hov ? 1.0f : 0.0f;
    *v += (target - *v) * std::min(1.0f, ImGui::GetIO().DeltaTime * 18.0f);
    if (std::fabs(target - *v) < 0.01f) *v = target;
    else g_animating = true;
    return *v;
}

// An on/off choice as a chip: a pill, a filled check when on, an empty ring when off, the change fading over 0.16 s. True when clicked (`*v` flipped).
float toggle_width(const char* label) {
    return S(10) + 2 * S(8.5f) + S(6) + measure(g_body, font_size(g_body) * 0.87f, label, -1).x + S(14);
}

bool toggle(const char* label, bool* v) {
    float fs = font_size(g_body) * 0.87f, ir = S(8.5f);
    ImVec2 ts = measure(g_body, fs, label, -1);
    ImVec2 size(toggle_width(label), std::max(ts.y, 2 * ir) + S(14));
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool clicked = nav_card(label, size);
    if (clicked) *v = !*v;
    hover_anim();
    float* on = ImGui::GetStateStorage()->GetFloatRef(ImGui::GetItemID() ^ 0x70661eu, *v ? 1.0f : 0.0f);
    float target = *v ? 1.0f : 0.0f;
    *on += (target - *on) * std::min(1.0f, ImGui::GetIO().DeltaTime / 0.16f * 3);
    if (std::fabs(target - *on) < 0.01f) *on = target;
    else g_animating = true;
    float t = *on;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 q(p.x + size.x, p.y + size.y);
    bool focus = nav_focused();
    dl->AddRectFilled(p, q, mix(kBoard, kChosen, t), size.y * 0.5f);
    dl->AddRect(p, q, focus ? kLagoonDeep : mix(kSandDeep, kOk, t), size.y * 0.5f, 0, focus ? S(3) : S(1.5f));
    ImVec2 c(p.x + S(10) + ir, p.y + size.y * 0.5f);
    if (t > 0) dl->AddCircleFilled(c, ir * t, kOk);
    if (t < 1) dl->AddCircle(c, ir - S(1), mix(kInkSoft, kOk, t), 0, S(1.8f));
    if (t > 0.5f) draw_icon(dl, nx::ui::kIconCheck, c, ir * 0.75f, kWhite);
    dl->AddText(g_body, fs, ImVec2(c.x + ir + S(6), p.y + (size.y - ts.y) * 0.5f), kInk, label);
    return clicked;
}

ImU32 status_color(Status s) {
    switch (s) {
        case Status::Ok: return kOk;
        case Status::Warning:
        case Status::Error: return kDanger;
        default: return kGrey;
    }
}

// A small round status mark at centre c.
void status_mark(ImDrawList* dl, ImVec2 c, float r, Status s) {
    dl->AddCircleFilled(c, r, status_color(s));
    int icon = s == Status::Ok ? nx::ui::kIconCheck : s == Status::Error ? nx::ui::kIconCross
             : s == Status::Warning ? nx::ui::kIconWarning : -1;
    if (icon >= 0) draw_icon(dl, icon, c, r * 0.8f, kWhite);
}

static ImFont* button_font() { return g_fonts.large ? g_fonts.large : g_body; }
static float button_font_size() { return font_size(g_body) * 1.35f; }
float button_height() { return std::max(ImGui::GetFrameHeight(), S(40)) + S(3.5f); }
float button_width(const char* label) {
    return std::max(S(120), measure(button_font(), button_font_size(), label, -1).x + S(40));
}

// The game's button (hz_button_face): teal, kDanger a destructive one in red; selected (hovered, focused or held) it
// grows to its whole rect with a rim and drifting stripes. `icon` (a ThemeIcon): drawn in place of the label's text.
bool button(const char* label, ImU32 color, bool enabled, float w, int icon) {
    const ImVec2 size(w > 0 ? w : button_width(label), button_height());
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!enabled);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    bool r = ImGui::InvisibleButton(label, size, ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    nav_item();
    ImGui::EndDisabled();
    if (enabled) hover_anim();  // the pointing hand
    const bool selected = enabled && (ImGui::IsItemHovered() || nav_focused() || ImGui::IsItemActive());
    if (selected) g_animating = true;  // the stripes move
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 q(p.x + size.x, p.y + size.y);
    ImU32 ink = kInk;
    if (color == kWhite && enabled && !selected) {  // beside the main one: beige, the normal face's size
        const ImVec2 m(size.x * 0.0125f, S(1));
        dl->AddRectFilled(ImVec2(p.x + m.x, p.y + m.y), ImVec2(q.x - m.x, q.y - m.y), kBeige, size.y * 0.5f);
    } else {
        ink = nx::ui::hz_button_face(dl, p, q, !enabled ? nx::ui::kHzButtonDisabled
                                     : selected ? nx::ui::kHzButtonSelected : nx::ui::kHzButtonNormal, g_scale, color == kDanger);
    }
    if (icon >= 0) {  // as icon_button's: 0.32 of the height
        draw_icon(dl, icon, ImVec2(p.x + size.x * 0.5f, p.y + (size.y) * 0.5f), size.y * 0.32f, ink);
        return r && enabled;
    }
    ImFont* f = button_font();
    float fs = button_font_size();
    ImVec2 ts = measure(f, fs, label, -1);
    if (const float room = size.x - S(20); ts.x > room) fs *= room / ts.x, ts = measure(f, fs, label, -1);
    dl->AddText(f, fs, ImVec2(p.x + (size.x - ts.x) * 0.5f, p.y + (size.y) * 0.5f - text_middle(f, fs)), ink, label);
    return r && enabled;
}

// Puts the next `count` buttons at the right of the current line.
void align_right(std::initializer_list<const char*> labels) {
    float w = 0;
    for (const char* l : labels) w += button_width(l);
    w += ImGui::GetStyle().ItemSpacing.x * float(labels.size() - 1);
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - w));
}

// A page's own buttons (Next, Start, Retry...) as F1 has them, in the page: a line at its end, the buttons at the right
// (align_right), a note at the left; the footer only says what the keys do.
void actions_line() {
    ImGui::Dummy(ImVec2(0, S(6)));
    ImGui::Dummy(ImVec2(0, 0));  // the line the buttons join (SameLine)
}

// The room actions_line and its buttons take: + the buttons' lip (button())
float actions_height() { return S(6) + button_height() + 2 * ImGui::GetStyle().ItemSpacing.y; }

void text_small(const char* text, ImU32 color) {
    ImGui::PushStyleColor(ImGuiCol_Text, col4(color));
    ImGui::SetWindowFontScale(0.84f);
    ImGui::TextWrapped("%s", text);
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopStyleColor();
}

// A title as the settings screen's section headings: blue, dashes under it.
void title_line(const char* title) {
    ImFont* f = g_fonts.large ? g_fonts.large : g_body;
    const float fs = f->FontSize * ImGui::GetIO().FontGlobalScale * 0.94f, w = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos(), ts = measure(f, fs, title, w);
    ImGui::GetWindowDrawList()->AddText(f, fs, p, nx::ui::kHzTabSel, title, nullptr, w);
    // as the settings screen's: the dashes half a row inset past the text on either side
    nx::ui::hz_dashes(ImGui::GetWindowDrawList(), ImVec2(p.x - S(13.33f), p.y + ts.y + S(4)), w + S(26.67f), g_scale);
    ImGui::Dummy(ImVec2(w, ts.y + S(12)));
}

// A heading as the settings screen's sections.
void section_line(const char* title) {
    ImGui::Dummy(ImVec2(0, S(ImGui::GetCursorPosY() > S(60) ? 40 : 14)));  // more under what comes before it
    title_line(title);
}

static void banner() {
    if (g_banner.empty()) return;
    ImGui::Dummy(ImVec2(0, S(2)));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, col4(kSand));
    ImGui::BeginChild("##banner", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PushStyleColor(ImGuiCol_Text, col4(kDanger));
    ImGui::TextWrapped("%s", g_banner.c_str());
    ImGui::PopStyleColor();
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void heading(const char* title, const char* text) {
    if (*title) section_line(title);
    if (text && *text) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextWrapped("%s", text);
        ImGui::PopTextWrapPos();
    }
    banner();
    ImGui::Dummy(ImVec2(0, S(4)));
}

void page_title(const char* title) { heading(title, nullptr); }

void popup_title(const char* title) {
    ImFont* f = g_fonts.large ? g_fonts.large : g_body;
    const float fs = font_size(g_title), w = ImGui::GetContentRegionAvail().x;
    ImGui::GetWindowDrawList()->AddText(f, fs, ImGui::GetCursorScreenPos(), nx::ui::kHzTabSel, title, nullptr, w);
    ImGui::Dummy(ImVec2(w, measure(f, fs, title, w).y + S(6)));
}

void words(const char* text, ImU32 color) {
    ImGui::PushStyleColor(ImGuiCol_Text, col4(color));
    ImGui::SetWindowFontScale(1.3f);
    ImGui::TextWrapped("%s", text);
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopStyleColor();
}

void space(float h) { ImGui::Dummy(ImVec2(0, S(h))); }

std::string clock_text(double seconds) {
    int s = int(std::max(0.0, seconds));
    char b[32];
    std::snprintf(b, sizeof b, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    return b;
}

void row_end(ImVec2 size) {
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0));
    ImGui::Dummy(size);
    ImGui::PopStyleVar();
}

// A setting row as the settings screen's (docs/UI_DESIGN.md, Row): the name at the left, the value at the right, under the name when narrow; 53 px apart, the name and the value each centred on the row. Hovered
// or focused, the striped bar lies under it and `desc` is the footer's explanation; in a popup, over the footer, the
// explanation is under the name. `control` draws the value in the width and height it is given, `lit`
// (the row hovered) showing its chevrons, and returns whether it has the focus.
void setting_line(const char* name, const char* desc, const std::function<bool(float w, float h, bool lit)>& control) {
    const char* footer_desc = nullptr;
    const float inset = S(26.67f), pitch = S(53.33f), ch = S(40);
    const ImVec2 p(ImGui::GetCursorScreenPos().x - inset, ImGui::GetCursorScreenPos().y);  // the bar reaches past the text
    const float avail = ImGui::GetContentRegionAvail().x + inset * 2;
    const bool narrow = avail < S(560);
    const float ctrl_w = narrow ? avail - inset * 2 : std::min(S(360), avail * 0.45f);
    const float text_w = narrow ? avail - inset * 2 : avail - inset * 2 - ctrl_w - S(24);
    if (g_nav_section != 3) {
        footer_desc = desc;
        desc = nullptr;
    }
    ImGui::PushID(name);
    // The row's height is known once its name is laid out, after the control: last frame's places it.
    // By ID, not GetFloatRef: the control adds keys of its own to the storage, which moves the ref.
    const ImGuiID h_id = ImGui::GetID("##h");
    const float last_h = ImGui::GetStateStorage()->GetFloat(h_id, pitch);
    // A popup above this window blocks the hover (not one this row is in: the mod settings' rows)
    const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                         ImGui::IsMouseHoveringRect(p, ImVec2(p.x + avail, p.y + last_h));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImDrawListSplitter split;  // the bar under the row, drawn once its height is known
    split.Split(dl, 2);
    split.SetCurrentChannel(dl, 1);
    ImFont* f = g_fonts.large ? g_fonts.large : g_body;
    // the face at its own size, as F1's rows (font_size shrinks it to a title's when it is the title face)
    const float fs = f->FontSize * ImGui::GetIO().FontGlobalScale, dfs = font_size(g_body) * 0.84f;
    const ImVec2 ns = measure(f, fs, name, text_w);
    const ImVec2 ds = desc ? measure(g_body, dfs, desc, text_w) : ImVec2(0, 0);
    const float block = ns.y + (desc ? ds.y : 0);
    float h, y;
    bool focus;
    if (narrow) {
        y = p.y + S(6);
        ImGui::SetCursorScreenPos(ImVec2(p.x + inset, y + block + S(4)));
        focus = control(ctrl_w, ch, hovered);
        h = block + ch + S(16);
    } else {
        ImGui::SetCursorScreenPos(ImVec2(p.x + avail - inset - ctrl_w, std::round(p.y + (last_h - ch) * 0.5f)));
        focus = control(ctrl_w, ch, hovered);
        h = std::max(pitch, block + S(12));
        y = p.y + (h - block) * 0.5f;
    }
    dl->AddText(f, fs, ImVec2(p.x + inset, std::round(y)), kInk, name, nullptr, text_w);
    if (desc) dl->AddText(g_body, dfs, ImVec2(p.x + inset, std::round(y + ns.y)), kInkSoft, desc, nullptr, text_w);
    ImGui::GetStateStorage()->SetFloat(h_id, h);
    split.SetCurrentChannel(dl, 0);
    if (nx::ui::hz_nav_driving() ? focus : hovered) {  // one row lit: the focused one while a controller drives
        const float bar = S(49.33f), top = h > pitch ? p.y + S(2) : p.y + (pitch - bar) * 0.5f;
        nx::ui::hz_focus_bar(dl, ImVec2(p.x, top), ImVec2(p.x + avail, h > pitch ? p.y + h - S(2) : top + bar), g_scale);
        if (footer_desc) g_footer = footer_desc;
    }
    split.Merge(dl);
    ImGui::SetCursorScreenPos(ImVec2(p.x + inset, p.y));
    row_end(ImVec2(avail - inset * 2, h));
    ImGui::PopID();
}

// A choice as the settings screen's: its value, < and > step through the choices (left / right while focused), a
// click or A on the value opens the whole list under it.
bool choice_value(const std::string& cur, const Choices& choices, float w, float h, bool lit,
                  const std::function<void(const std::string&)>& pick) {
    std::string shown = cur;
    int at = -1;
    for (size_t i = 0; i < choices.size(); i++)
        if (choices[i].first == cur) shown = choices[i].second, at = int(i);
    // As F1's (settings.cpp combo_control): the console's tag in the list only, a value wider than its room ending in "…".
    const std::string tag = std::string(" · ") + tr("common.console_tag");
    if (shown.size() > tag.size() && shown.compare(shown.size() - tag.size(), tag.size(), tag) == 0)
        shown.resize(shown.size() - tag.size());
    shown = nx::ui::hz_fit_value(shown, w - 2 * S(22), g_fonts);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    const bool clicked = ImGui::InvisibleButton("##c", ImVec2(w, h), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    nav_item();
    hover_anim();
    const bool focused = nav_focused();
    g_value_focused |= focused;
    const int zone = nx::ui::hz_value(p, w, h, shown.c_str(), kInk,
                                      nx::ui::hz_nav_driving() ? focused : lit || ImGui::IsItemHovered(), g_scale, g_fonts);
    const int n = int(choices.size());
    if (clicked && ImGui::GetIO().MouseReleased[ImGuiMouseButton_Left] && zone && at >= 0 && n > 1) {
        pick(choices[size_t((at + zone + n) % n)].first);
    } else if (clicked) {
        ImGui::OpenPopup("##list");
    } else if (const int step = focused && at >= 0 && n > 1 ? nx::ui::hz_value_step() : 0) {
        pick(choices[size_t((at + step + n) % n)].first);
    }
    std::vector<std::string> labels;
    for (auto& [v, t] : choices) labels.push_back(t);
    const int k = nx::ui::hz_choice_list("##list", ImVec2(std::max(p.x + w, g_card_right), p.y + h), labels, at, g_scale, g_fonts);
    if (k >= 0 && choices[size_t(k)].first != cur) pick(choices[size_t(k)].first);
    return focused;
}

// On/off as the settings screen's: a switch; a click or A flips it, left / right set it. True when it changed (`*v`).
bool on_off_row(const char* label, const char* desc, bool* v) {
    bool changed = false;
    setting_line(label, desc, [&](float w, float h, bool) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
        const bool clicked = ImGui::InvisibleButton("##t", ImVec2(w, h), ImGuiButtonFlags_EnableNav);
        ImGui::PopStyleColor();
        nav_item();
        hover_anim();
        const bool focused = nav_focused();
        g_value_focused |= focused;
        const bool was = *v;
        if (clicked) *v = !*v;
        else if (const int step = focused ? nx::ui::hz_value_step() : 0) *v = step > 0;
        changed = *v != was;
        nx::ui::hz_switch(ImGui::GetWindowDrawList(), p, ImVec2(p.x + w, p.y + h), *v, g_scale);
        return focused;
    });
    return changed;
}

void choice_row(const char* label, const char* desc, const std::string& cur, const Choices& choices,
                const std::function<void(const std::string&)>& pick) {
    setting_line(label, desc, [&](float w, float h, bool lit) { return choice_value(cur, choices, w, h, lit, pick); });
}

bool row(const char* title, const char* value, bool opens, ImU32 ink, const char* desc, float right) {
    const float inset = S(26.67f), pitch = S(53.33f), w = ImGui::GetContentRegionAvail().x;
    ImFont* f = g_fonts.large ? g_fonts.large : g_body;
    const float fs = f->FontSize * ImGui::GetIO().FontGlobalScale, vfs = fs * 0.86f;
    const float arrow = opens ? S(26) : 0;
    std::string cut = value ? value : "";  // a long value (a path) keeps its end
    for (const char* c = cut.empty() ? "" : value; *c && measure(f, vfs, cut.c_str(), -1).x > w * 0.6f; cut = std::string("\xe2\x80\xa6") + c)
        do c++; while ((*c & 0xC0) == 0x80);
    if (value) value = cut.c_str();
    const float vw = value ? measure(f, vfs, value, -1).x + S(24) : 0;
    const float text_w = std::max(S(60), w - right - arrow - vw);
    const ImVec2 ts = measure(f, fs, title, text_w), at = ImGui::GetCursorScreenPos(), p(at.x - inset, at.y);
    const float h = std::max(pitch, ts.y + S(12)), cy = p.y + h * 0.5f, end = at.x + w - right;
    ImGui::SetCursorScreenPos(p);
    const bool pressed = nav_card(title, ImVec2(w + 2 * inset - right, h), false, true);
    const bool enabled = !(ImGui::GetItemFlags() & ImGuiItemFlags_Disabled);
    if (enabled) hover_anim();  // the pointing hand
    const bool lit = nx::ui::hz_nav_driving() ? nav_focused() : ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (lit) {
        nx::ui::hz_focus_bar(dl, ImVec2(p.x, p.y + S(2)), ImVec2(p.x + w + 2 * inset, p.y + h - S(2)), g_scale);
        if (desc) g_footer = desc;
    }
    if (!enabled) ink = kInkSoft;
    dl->AddText(f, fs, ImVec2(at.x, std::round(cy - ts.y * 0.5f)), ink, title, nullptr, text_w);
    if (opens) {
        const ImVec2 c(end - S(5), cy);
        const ImVec2 pts[3] = {ImVec2(c.x - S(4), c.y - S(8)), ImVec2(c.x + S(4), c.y), ImVec2(c.x - S(4), c.y + S(8))};
        dl->AddPolyline(pts, 3, lit ? kInk : kInkSoft, 0, S(3));
    }
    if (value)
        dl->AddText(f, vfs, ImVec2(end - arrow - (vw - S(24)), std::round(cy - text_middle(f, vfs))), lit ? kInk : kInkSoft, value);
    ImGui::SetCursorScreenPos(at);
    row_end(ImVec2(w, h));
    return pressed && enabled;
}

// A row whose control is a button as wide as the control column. True when pressed.
bool button_row(const char* label, const char* desc, const char* text, bool enabled) {
    bool pressed = false;
    setting_line(label, desc, [&](float w, float, bool) {
        pressed = button(text, kMint, enabled, w);
        return nav_focused();
    });
    return pressed;
}

// From the top of a line of text to the middle of its capitals
float text_middle(ImFont* font, float size) {
    const ImFontGlyph* h = font->FindGlyph('H');
    return (h->Y0 + h->Y1) * 0.5f * size / font->FontSize;
}

void centered(const char* text, ImFont* font, float size_mul, ImU32 color) {
    float w = ImGui::GetContentRegionAvail().x;
    float fs = font_size(font) * size_mul;
    float wrap = std::min(w, S(760));
    ImVec2 ts = measure(font, fs, text, wrap);
    ImVec2 p = ImGui::GetCursorScreenPos();
    // Line by line, each centred.
    const char* s = text;
    float y = p.y;
    while (*s) {
        const char* e = font->CalcWordWrapPositionA(fs / font->FontSize, s, s + std::strlen(s), wrap);
        if (e == s) e++;
        ImVec2 ls = font->CalcTextSizeA(fs, FLT_MAX, 0, s, e);
        ImGui::GetWindowDrawList()->AddText(font, fs, ImVec2(p.x + (w - ls.x) * 0.5f, y), color, s, e);
        y += fs * 1.25f;
        s = e;
        while (*s == ' ' || *s == '\n') s++;
    }
    ImGui::Dummy(ImVec2(w, std::max(ts.y, y - p.y)));
}

// A turning arc, as the stage running.
void spinner(ImDrawList* dl, ImVec2 c, float r) {
    float t = float(ImGui::GetTime());
    dl->AddCircle(c, r, kGrey, 0, S(3));
    dl->PathArcTo(c, r, t * 5.0f, t * 5.0f + 2.0f, 16);
    dl->PathStroke(kYellow, 0, S(3));
}

void progress_bar(const char* what, float fraction, bool failed) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* f = g_fonts.large ? g_fonts.large : g_body;
    const float fs = font_size(g_body) * 1.32f, w = ImGui::GetContentRegionAvail().x, h = S(22);
    char pct[16];
    std::snprintf(pct, sizeof pct, "%d%%", int(fraction * 100 + 0.5f));
    const ImVec2 p = ImGui::GetCursorScreenPos(), ps = measure(f, fs, pct, -1);
    const float room = w - ps.x - S(20);
    dl->AddText(f, fs, p, kInk, what, nullptr, room);
    dl->AddText(f, fs, ImVec2(p.x + w - ps.x, p.y), kInk, pct);
    ImGui::Dummy(ImVec2(w, measure(f, fs, what, room).y + S(4)));
    const ImVec2 b = ImGui::GetCursorScreenPos();
    dl->AddRectFilled(b, ImVec2(b.x + w, b.y + h), kBeige, h * 0.5f);
    if (fraction > 0) dl->AddRectFilled(b, ImVec2(b.x + std::max(h, w * fraction), b.y + h), failed ? kDanger : kOk, h * 0.5f);
    ImGui::Dummy(ImVec2(w, h));
}

// A round button with an icon (the game's button face); what it does is its tooltip. `color`: kDanger for one that
// destroys.
bool icon_button(const char* id, int icon, ImU32 color, const char* tip, bool enabled) {
    const bool pressed = button(id, color, enabled, ImGui::GetFrameHeight(), icon);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) || nav_focused()) ImGui::SetTooltip("%s", tip);
    return pressed;
}

// A small rounded label after the last item (on its line when it fits in `room`, else under it).
void badge(const char* text, ImU32 bg, ImU32 fg, float line_h, float room) {
    float fs = font_size(g_body) * 0.78f;
    ImVec2 ts = measure(g_body, fs, text, -1);
    ImVec2 size(ts.x + S(18), ts.y + S(6));
    bool same = ImGui::GetItemRectSize().x + S(10) + size.x <= room;
    if (same) ImGui::SameLine(0, S(10));
    ImVec2 p = ImGui::GetCursorScreenPos();
    if (same) p.y += (line_h - size.y) * 0.5f;
    ImGui::Dummy(ImVec2(size.x, same ? line_h : size.y));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), bg, size.y * 0.5f);
    dl->AddText(g_body, fs, ImVec2(p.x + S(9), p.y + S(3)), fg, text);
}

void card_title(const char* title) {
    ImGui::PushFont(g_title);
    ImGui::SetWindowFontScale(0.72f * g_title_em);
    ImGui::TextWrapped("%s", title);
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopFont();
}

}  // namespace launcher
