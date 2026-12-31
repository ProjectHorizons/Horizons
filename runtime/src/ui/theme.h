// The Animal Crossing look shared by the settings screen (ui.cpp, settings.cpp) and the launcher (launcher/):
// ImGui colours and rounded shapes, the menu fonts and the small vector icons.
//
// Sizes are "design pixels" for a 1280x720 window times a scale (theme_scale), so a screen reads the same on a 13"
// laptop, a 4K monitor or a portrait phone. docs/UI_DESIGN.md is the design every menu follows: its colours, type,
// parts, states and sizes; a new menu or control is built from it.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "imgui.h"

namespace nx::ui {

struct ThemeFonts {
    ImFont* body = nullptr;   // 20 design pixels
    ImFont* title = nullptr;  // 30 design pixels
    ImFont* icons = nullptr;  // the embedded icon font (theme_set_embedded_icons), 56 design pixels; else nullptr
    ImFont* large = nullptr;     // the body's face at 42 design pixels (its line): the Horizons rows and key guides
    ImFont* wordmark = nullptr;  // the title's face at 77 design pixels, the wordmark's letters only; else nullptr
};

// Fonts compiled into the program (the launcher's Fredoka and Nunito), used in place of the system's for the body or the
// title; the system's cover and CJK fonts are still merged under them. Call before theme_build_fonts.
void theme_set_embedded_fonts(const void* body, int body_size, const void* title, int title_size);
// An icon font compiled into the program (the launcher's Lucide), built as ThemeFonts::icons over the private-use
// area. Call before theme_build_fonts.
void theme_set_embedded_icons(const void* data, int size);

// Design 1280x720: the shorter side decides (a portrait window is laid out on its width).
float theme_scale(float width, float height);
// The "Menu size" setting (ui.scale in config.ini, launcher.ui_scale in launcher.ini), a percentage of theme_scale: a
// big screen shows more at once instead of the same layout magnified. The factor for a value (1 for an unknown one),
// and the choices as (value, shown text).
float theme_user_scale(const std::string& percent);
std::vector<std::pair<std::string, std::string>> theme_user_scales();

// Rebuilds ImGui's font atlas at `scale` for ui_language() (a CJK font merged in for ja/ko/zh). `user_font` is a
// .ttf tried before the system's ("" = none). The renderer backend must recreate its font texture afterwards.
ThemeFonts theme_build_fonts(float scale, const std::string& user_font);

// ImGui's own widgets and windows in the Horizons colours (the kHz* below); every size times `scale`.
void theme_apply_style(float scale);

// Bell orange: shaded to 0.78, the "applies after a restart" note.
constexpr ImU32 kThemeBell = IM_COL32(240, 164, 58, 255);

ImU32 theme_shade(ImU32 c, float k);         // k < 1 darker, k > 1 lighter (toward white), alpha kept
ImU32 theme_mix(ImU32 a, ImU32 b, float t);  // a..b

// The Project Horizons emblem (the app's icon, tools/generate/make_emblem.py), `size` square with its margin, centred at c.
void theme_emblem(ImDrawList* dl, ImVec2 c, float size);
// The last item's hover eased in and out (about 0.1 s), with the pointing hand while hovered.
float theme_hover(bool clickable = true);
// The last item has keyboard or controller focus (not a mouse click's).
bool theme_nav_focused();
// The game's button (hz_button_face): teal, or its opposite red when `danger` (quit, delete). size.x: 0 the text's
// width, < 0 the rest of the line; its height 1.1 x the frame height. Navigable and disabled like ImGui::Button.
bool theme_button(const char* label, ImVec2 size = ImVec2(0, 0), bool danger = false);

enum ThemeIcon {
    kIconLeaf, kIconScreen, kIconNote, kIconController, kIconHouse, kIconInfo,  // the settings pages
    kIconFolder, kIconKey, kIconBox, kIconPlus, kIconCheck, kIconCross, kIconPlay, kIconGear, kIconGlobe,
    kIconWarning, kIconText, kIconUp, kIconDown, kIconTrash, kIconSignal, kIconHammer,
    kIconArrow,  // pointing up: hz_icon's `turns` points it elsewhere
    kIconMonitorDown, kIconRefresh, kIconHeart, kIconPuzzle, kIconDownload,  // the launcher's actions and chips
    kIconSpeaker, kIconSpeakerOff,  // Audio: a group's volume, muted
};

// An icon at centre c with radius r: its solid picture (hz_icon) about 1.4 r wide, else Lucide's glyph with the
// embedded icon font (theme_set_embedded_icons), else a drawn line icon.
void theme_icon(ImDrawList* dl, int icon, ImVec2 c, float r, ImU32 col);

// ---- The Horizons look (docs/UI_DESIGN.md) ----------------------------------------------------------------------
// A rounded card: a blue header with the page tabs and the wordmark, a cream page of catalogue rows, key guides at
// the bottom. The colours come from the approved reference (private/ui_reference): use the names.
constexpr ImU32 kHzHeader = IM_COL32(21, 145, 209, 255), kHzCapsule = IM_COL32(56, 160, 215, 255);
constexpr ImU32 kHzPage = IM_COL32(245, 247, 225, 255), kHzStrip = IM_COL32(253, 253, 229, 255);
constexpr ImU32 kHzTabSel = IM_COL32(0, 109, 166, 255), kHzTabText = IM_COL32(242, 246, 247, 255);
constexpr ImU32 kHzTabOff = IM_COL32(185, 197, 194, 255), kHzShoulder = IM_COL32(138, 121, 101, 255);
constexpr ImU32 kHzBarA = IM_COL32(251, 195, 112, 255), kHzBarB = IM_COL32(249, 208, 118, 255);
constexpr ImU32 kHzText = IM_COL32(21, 22, 24, 255), kHzSubtext = IM_COL32(151, 117, 67, 255);
constexpr ImU32 kHzDim = IM_COL32(186, 188, 171, 255), kHzDash = kHzBarA;  // dashes and edges: the focus bar's orange
// The choice balloon's (the game's MsgWinSelWin, its linear material colours in sRGB): the balloon, the choices'
// text and the mark under the one pointed at.
constexpr ImU32 kHzBalloon = IM_COL32(253, 236, 159, 255), kHzChoiceText = IM_COL32(124, 104, 69, 255);
constexpr ImU32 kHzChoiceMark = IM_COL32(255, 206, 0, 255);
// A warning, and the face of a button that destroys (hz_button_face's danger): teal's opposite red.
constexpr ImU32 kHzDanger = IM_COL32(198, 13, 27, 255);
// The button's teal (LCmnDialogBtn's face, (1,144,122) linear, in sRGB): marks for what is done, found or chosen.
constexpr ImU32 kHzTeal = IM_COL32(13, 198, 184, 255);

// The card from a to b (its rim included): the rim lit from the top left, the cream page, the header band down to
// `header_h` below the card's inner top with a gentle wave, and its pale capsules drifting right (kHzCloudSpeed: redraw
// while it shows). Not `framed` (the launcher, its whole window): no rim, square corners. Returns the inner area.
struct HzRect {
    ImVec2 min, max;
};
// The launcher on a phone: values, choice lists and sliders sized for a finger held close (the game's own menu is not).
inline bool g_hz_touch = false;
float hz_value_size(const ThemeFonts& fonts);  // a value's text, against the font's own size
// At a scrolling list's end: a finger dragged over it scrolls it. Phones only.
void hz_drag_scroll(bool horizontal, float scale);
void hz_take_drag();  // this frame's drag moves the item under the finger, not the list
std::string hz_fit_text(std::string text, float room, ImFont* font, float size);  // ending in "…" when wider than `room`
constexpr float kHzCloudSpeed = 8.0f;  // design px a second
void hz_clouds(ImDrawList* dl, ImVec2 a, ImVec2 b, float scale);  // the header's capsules alone, between a and b
HzRect hz_card(ImDrawList* dl, ImVec2 a, ImVec2 b, float header_h, float scale, bool framed = true);
// The page tabs: a cream strip of bumps, one per page with its solid icon, the open page's name in a blue pill above
// it, and the shoulder buttons' labels (l, r) at its ends. `left` is the strip's left end (the L label's edge) at the
// strip's centre height. Returns the page clicked (a tab, or the one before or after for L / R), else -1. Without l and
// r (nullptr) the strip only shows, nothing to click: the launcher's setup steps, `left` its first bump's left end.
int hz_tabs(ImVec2 left, int count, int selected, const int* icons, const char* name, const char* l, const char* r,
            float scale, const ThemeFonts& fonts);
float hz_tabs_width(int count, const char* l, const char* r, float scale);
// A button as the game's (LCmnDialogBtn) in the rect a..b: teal, at 95 % of the rect; selected (hovered or focused),
// the whole rect with a light rim and stripes drifting to the right and pulsing; disabled, grey. `danger`: teal's
// opposite red, its hue turned halfway round (quit, delete). Returns the text's colour. Selected stripes move: redraw while one is shown.
enum HzButtonState { kHzButtonNormal, kHzButtonSelected, kHzButtonDisabled };
ImU32 hz_button_face(ImDrawList* dl, ImVec2 a, ImVec2 b, HzButtonState state, float scale, bool danger = false);
// The focused row's bar: rounded ends, orange stripes rising to the right.
void hz_focus_bar(ImDrawList* dl, ImVec2 a, ImVec2 b, float scale);
// Orange dashes `w` wide, centred on y: a heading's underline, or a separator.
void hz_dashes(ImDrawList* dl, ImVec2 p, float w, float scale);
// A keyboard or controller is driving: the focused item is the one lit, not the one under the pointer (ImGui's rule,
// until the mouse moves or clicks). Moves of our own set it with ImGui::SetNavCursorVisibleAfterMove().
bool hz_nav_driving();
// Left / right on a focused value: -1, 1 or 0 from the arrow keys or, with `pad`, the d-pad and left stick (repeating
// while held). `pad` false where the d-pad's press already moved to an item beside it.
int hz_value_step(bool pad = true);
// Right before the text field `id`: a controller's A on it opens it for typing.
void hz_next_input(const char* id);
// An on/off switch at the right of a to b, centred on its height: a pill track, teal when on and kHzDim when off, its
// cream knob sliding across (eased per item: call it right after the switch's item).
void hz_switch(ImDrawList* dl, ImVec2 a, ImVec2 b, bool on, float scale);
float hz_switch_width(float scale);
// An int from lo to hi on a track `width` wide: the part up to the value teal, a cream knob on it, the value (fmt) at
// the right. Dragging or a click on it sets the value; left / right while focused step it (hz_value_step(pad)). Its
// item is the last one. Returns whether the value changed.
bool hz_slider(const char* id, int& v, int lo, int hi, const char* fmt, float width, bool pad, float scale);
// The same with the value's text from `text` (a value kept in steps of a float, say).
bool hz_slider(const char* id, int& v, int lo, int hi, const std::function<std::string(int)>& text, float width, bool pad,
               float scale);
// A group's title inside a section: the headings' blue, the text's size, no dashes.
void hz_subheading(const char* text, float scale);
// A section heading that folds the rows under it away, dashes under it: a triangle before the title points down while
// *open, right while folded; a click or A flips *open (true then). It lights as a row does, `pad` past the content on
// either side. The caller registers it for its own navigation.
bool hz_fold_heading(const char* id, const char* title, bool* open, ImFont* f, float fs, float pad, float scale);
// A row's value as the catalogue shows it: the text right-aligned in the `width` from p, centred in `h`; with `arrows`
// (the row hovered or focused) chevrons either side. Returns -1 or 1 while the pointer is over a chevron, else 0;
// *used the width it takes from the right edge, the left chevron's room included shown or not.
int hz_value(ImVec2 p, float width, float h, const char* text, ImU32 col, bool arrows, float scale, const ThemeFonts& fonts,
             float* used = nullptr);
// `text` as hz_value shows it in `room`: ending in "…" when wider, cut between whole UTF-8 characters.
std::string hz_fit_value(std::string text, float room, const ThemeFonts& fonts);
// A value's list as the game's choice balloon: a yellow balloon, the choices in the rows' type 54.7 px apart, a yellow
// mark under the one hovered or focused (the current one when it opens); no cursor. Draws popup `id` when open, its
// top right corner at `anchor`. Returns the choice picked, else -1. `inside`: called in the popup after the choices
// (the settings screen's touch scrolling).
int hz_choice_list(const char* id, ImVec2 anchor, const std::vector<std::string>& labels, int current, float scale,
                   const ThemeFonts& fonts);
// A solid page icon (the ThemeIcon of a page): its picture (assets/ui_icons) in a `size`
// square centred at c, tinted `col`, turned `turns` quarter turns clockwise; the picture places the icon in its
// square as the reference does.
void hz_icon(ImDrawList* dl, int icon, ImVec2 c, float size, ImU32 col, int turns = 0);
// A key guide: a blue pill with the key's mark (a disc with its letter, a key cap for longer names, none for "")
// and what it does. `right` is the pill's right edge and its centre height. Returns whether it was clicked; *width
// its width. `nav`: it joins keyboard and controller navigation.
bool hz_key_guide(const char* key, const char* label, ImVec2 right, float scale, const ThemeFonts& fonts,
                  float* width = nullptr, bool nav = false);
float hz_key_guide_width(const char* key, const char* label, float scale, const ThemeFonts& fonts);
// "Horizons" in the title's face, heavy and slanted, its right edge at right_cy.x and centred on its y.
void hz_wordmark(ImDrawList* dl, const ThemeFonts& fonts, ImVec2 right_cy, const char* text, float scale);

}  // namespace nx::ui
