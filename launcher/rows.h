// The launcher's rows, buttons and small marks, in the settings screen's look (docs/UI_DESIGN.md, ui/theme.h), and the
// list the arrow keys move through. Every page is made of these.
#pragma once

#include "launcher.h"

#include "imgui.h"
#include "imgui_internal.h"
#include "ui/i18n.h"
#include "ui/theme.h"

#include <functional>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace launcher {

using nx::ui::tr;
using nx::ui::trf;

inline ImU32 rgb(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }
// The Horizons look (docs/UI_DESIGN.md, ui/theme.h): the page's ink and creams, the focus
// bar's orange for what is chosen; the button's teal marks what is done, its opposite red what is wrong.
const ImU32 kInk = nx::ui::kHzText, kInkSoft = nx::ui::kHzSubtext;
const ImU32 kSand = nx::ui::kHzStrip, kSandDeep = nx::ui::kHzDash, kBoard = nx::ui::kHzPage;
const ImU32 kPaper = kSand;  // cards and panels on the page
const ImU32 kOk = nx::ui::kHzTeal, kDanger = nx::ui::kHzDanger, kChosen = nx::ui::kHzBalloon;  // the one in use
const ImU32 kMint = nx::ui::kHzTabSel, kLagoonDeep = nx::ui::kHzTabSel;  // buttons, focus edges
const ImU32 kYellow = nx::ui::kHzBarA;  // chosen marks
const ImU32 kBlue = nx::ui::kHzHeader;
const ImU32 kGrey = nx::ui::kHzDim;
const ImU32 kWhite = rgb(255, 255, 255);
const ImU32 kBeige = rgb(229, 230, 204);  // a button beside the main one, a bar's empty part

inline ImVec4 col4(ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); }

// Every icon is ui/theme.h's: its solid picture, about 1.4 r wide.
inline void draw_icon(ImDrawList* dl, int icon, ImVec2 c, float r, ImU32 col) { nx::ui::theme_icon(dl, icon, c, r, col); }

// ---- the frame's state, shared by the pages and the rows ------------------------------------------------------

extern float g_scale;
extern ImFont* g_title;
extern float g_title_em;
extern ImFont* g_body;
extern nx::ui::ThemeFonts g_fonts;
extern float g_card_right;    // a choice balloon's right edge at the least, as F1's: past the column's padding
extern bool g_animating;      // something is on its way: the frames are drawn at full rate (pages_busy)
extern bool g_value_focused;  // a choice or switch has the focus this frame: left / right change it, not the focus
extern std::string g_banner;  // an error under the page title (a refused file or folder)
extern std::string g_footer;  // the lit row's explanation, shown at the bottom left (as F1's)
extern std::string g_toast;
extern double g_toast_until;

inline float S(float v) { return v * g_scale; }  // design pixels
void toast(const std::string& t);

// ---- keyboard and controller focus ----------------------------------------------------------------------------

struct NavItem {
    ImGuiID id;
    ImGuiWindow* window;
    ImGuiID focus_scope;
    ImRect rect;
    int section;  // 0: header, 1: page, 2: footer
    bool primary;
    bool list_row;  // row()'s: Home's Play leads to the first of them
};
extern std::vector<NavItem> g_nav_items;
extern int g_nav_section;  // of the items being drawn; 3: a popup, -1: none are listed

void nav_item(bool primary = false, bool list_row = false);
void nav_focus(const NavItem& item);
bool nav_focused();
bool nav_card(const char* id, ImVec2 size, bool primary = false, bool list_row = false);
float hover_anim(bool clickable = true);

// ---- text -----------------------------------------------------------------------------------------------------

float font_size(ImFont* f);
ImVec2 measure(ImFont* f, float size, const char* text, float wrap);
float text_middle(ImFont* font, float size);
std::string fit_wrapped_lines(const char* text, float wrap_w, int max_lines);
std::string clock_text(double seconds);
void text_small(const char* text, ImU32 color = kInkSoft);
void centered(const char* text, ImFont* font, float size_mul, ImU32 color);
void title_line(const char* title);
void section_line(const char* title);
void heading(const char* title, const char* text);
void page_title(const char* title);  // and the error of the page (g_banner)
void popup_title(const char* title);
void words(const char* text, ImU32 color = kInk);  // a sentence on the page
void space(float h);
void card_title(const char* title);
void badge(const char* text, ImU32 bg, ImU32 fg, float line_h, float room);

// ---- marks and shapes -----------------------------------------------------------------------------------------

ImU32 mix(ImU32 a, ImU32 b, float t);
void draw_stitch(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, ImU32 color, float thick);
void lip_shape(ImDrawList* dl, ImVec2 p, ImVec2 size, float lip, float rounding, ImU32 face, ImU32 lip_col,
               ImU32 border, float border_w, bool down, float lift = 0);
ImU32 status_color(Status s);
void status_mark(ImDrawList* dl, ImVec2 c, float r, Status s);
void spinner(ImDrawList* dl, ImVec2 c, float r);
void progress_bar(const char* what, float fraction, bool failed);  // what is running and the percent over it

// ---- buttons --------------------------------------------------------------------------------------------------

float toggle_width(const char* label);
bool toggle(const char* label, bool* v);
float button_width(const char* label);
float button_height();
bool button(const char* label, ImU32 color = kMint, bool enabled = true, float w = 0, int icon = -1);
bool icon_button(const char* id, int icon, ImU32 color, const char* tip, bool enabled = true);
void align_right(std::initializer_list<const char*> labels);
void actions_line();
float actions_height();

// ---- rows: the settings screen's (docs/UI_DESIGN.md, Row), for every page and popup ---------------------------

using Choices = std::vector<std::pair<std::string, std::string>>;

void row_end(ImVec2 size);  // a row's place on the page: the next one follows without a gap
void setting_line(const char* name, const char* desc, const std::function<bool(float w, float h, bool lit)>& control);
bool choice_value(const std::string& cur, const Choices& choices, float w, float h, bool lit,
                  const std::function<void(const std::string&)>& pick);
bool on_off_row(const char* label, const char* desc, bool* v);
void choice_row(const char* label, const char* desc, const std::string& cur, const Choices& choices,
                const std::function<void(const std::string&)>& pick);
// A row that is one button: it opens a page (an arrow at its end), or does something. `right`: room left at its end.
bool row(const char* title, const char* value = nullptr, bool opens = true, ImU32 ink = kInk, const char* desc = nullptr,
         float right = 0);
bool button_row(const char* label, const char* desc, const char* text, bool enabled = true);

}  // namespace launcher
