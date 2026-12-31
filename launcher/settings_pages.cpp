// The settings' pages: F1's (runtime/src/ui/settings_catalog.h), on the game folder's config.ini, and the launcher's own.
#include "core/config_presets.h"
#include "ui/settings_catalog.h"
#include "launcher.h"
#include "pages.h"
#include "rows.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>

#include "imgui.h"

#include "ui/i18n.h"
#include "ui/theme.h"
#include "util/files.h"

namespace launcher {

namespace {

// ---- settings: F1's pages (runtime/src/ui/settings_catalog.h), on the game folder's config.ini ----------------

using nx::ui::Setting;
using nx::ui::SettingKind;
using nx::ui::SettingsPage;

// A setting as the game reads it: a key config.ini leaves out is the preset's (config.cpp config_load).
std::string game_setting(const std::string& key, const std::string& fallback) {
    const char* p = nx::config_preset_value(g_game_ini.get("video.preset", "custom"), key);
    return g_game_ini.get(key, p ? p : fallback);
}

int64_t island_unix_seconds();

}  // namespace

// The player sets `key`: it and what follows from it (setting_changes, as F1), saved at once.
void store_setting(const std::string& key, const std::string& value) {
    if (key == "ui.language") return set_language(value);  // the launcher's own menu too
    // A new clock speed goes on from the island's time now, as F1's (game_clock_apply_config): stopped, at that moment.
    if (key == "game.clock_speed") {
        const int64_t at = island_unix_seconds();
        g_game_ini.set("game.time_travel_offset", std::to_string(at - int64_t(std::time(nullptr))));
        g_game_ini.set("game.clock_frozen_at", value == "0" ? std::to_string(at) : "");
    }
    for (const nx::ui::SettingChange& c : nx::ui::setting_changes(key, value, game_setting)) g_game_ini.set(c.key, c.value);
    if (!g_game_ini.save()) toast(tr("launcher.settings.save_failed"));
}

// The menu language: "auto" (the system's) or one of the menus'.
void language_row() {
    Choices langs = {{"auto", tr("common.auto")}};
    for (const nx::ui::UiLanguage& l : nx::ui::ui_languages()) langs.push_back({l.code, l.native_name});
    choice_row(tr("ui.language"), nullptr, menu_language(), langs, set_language);
}

namespace {

// The size of every page (pages_user_scale); main.cpp reads it every frame.
void ui_scale_row() {
    choice_row(tr("ui.scale"), nullptr, settings().get("launcher.ui_scale", "100"),
               nx::ui::theme_user_scales(), [](const std::string& v) {
                   settings().set("launcher.ui_scale", v);
                   settings().save();
               });
}

// An int setting on a slider, as F1's: saved when a drag or a step ends. Returns whether it has the focus.
bool slider_value(const std::string& key, int lo, int hi, const char* fallback, const char* fmt, float w, float h) {
    const std::string text = game_setting(key, "");
    int v = std::atoi(text.empty() ? fallback : text.c_str());
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + (h - ImGui::GetFrameHeight()) * 0.5f));
    const bool changed = nx::ui::hz_slider("##s", v, lo, hi, fmt, w, true, g_scale);
    nav_item();
    const bool focused = nav_focused();
    g_value_focused |= focused;
    if (changed) g_game_ini.set(key, std::to_string(v));
    if ((ImGui::IsItemDeactivatedAfterEdit() || (changed && !ImGui::IsItemActive())) && !g_game_ini.save())
        toast(tr("launcher.settings.save_failed"));
    return focused;
}

// A volume as F1's: a click on the speaker before it, or A on the slider, mutes it (mute_key) and keeps the value.
bool volume_value(const Setting& s, float w, float h) {
    const bool muted = nx::ui::setting_on(game_setting, s.mute_key, false);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    const bool clicked = ImGui::InvisibleButton("##mute", ImVec2(h, h));
    draw_icon(ImGui::GetWindowDrawList(), muted ? nx::ui::kIconSpeakerOff : nx::ui::kIconSpeaker,
              ImVec2(p.x + h * 0.5f, p.y + h * 0.5f), h * 0.32f, ImGui::IsItemHovered() ? kBlue : muted ? kDanger : kInk);
    ImGui::SetCursorScreenPos(ImVec2(p.x + h + gap, p.y));
    if (muted) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * 0.5f);
    const bool focused = slider_value(s.key, 0, 100, s.fallback, "%d%%", w - h - gap, h);
    if (muted) ImGui::PopStyleVar();
    if (clicked || (focused && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false) ||
                                ImGui::IsKeyPressed(ImGuiKey_Enter, false))))
        store_setting(s.mute_key, muted ? "0" : "1");
    return focused;
}

}  // namespace

bool g_show_advanced = false;  // the Video tab's Advanced switch: this session only, as F1's

namespace {

// The version in use, and a newer one or that there is none once that was looked for (never on a phone)
std::string version_text() {
    const UpdateInfo u = update_info();
    std::string text = current_version();
    if (u.done && !kPhone) text += "  ·  " + (u.available ? trf("launcher.update.newer", u.version) : std::string(tr("launcher.update.latest")));
    return text;
}

}  // namespace

// `own_heading`: the page's settings start with a heading, which a computer needs no other over
void settings_title(const char* name, bool own_heading) {
    if (kPhone) return page_title(tr(name));
    if (!g_banner.empty()) heading("", nullptr);
    if (!own_heading) section_line(tr(name));
}

// A page of the catalogue as rows; its Special rows drawn by `special` (or left out).
void draw_settings(SettingsPage page, const std::function<void(const Setting&)>& special) {
    for (const Setting& s : nx::ui::settings_page(page)) {
        if (s.shown && !s.shown(game_setting)) continue;
        const char* desc_key = s.desc_of ? s.desc_of(game_setting) : s.desc;
        const char* label = s.label ? tr(s.label) : "";
        const char* desc = desc_key ? tr(desc_key) : nullptr;
        switch (s.kind) {
            case SettingKind::Section:
                if (std::strcmp(s.key, "online.section.room") == 0) space(26);  // its first row says it
                else if (std::strcmp(s.key, "online.section.rustendo") == 0) break;  // online_server_rows
                else if (std::strcmp(s.key, "launcher.section") == 0) section_line(tr(s.key), {version_text()});
                else if (std::strcmp(s.key, "tab.online") != 0) section_line(tr(s.key));  // the page's title does
                break;
            case SettingKind::Choice:
                choice_row(label, desc, game_setting(s.key, s.fallback), s.choices(game_setting),
                           [&](const std::string& v) { store_setting(s.key, v); });
                break;
            case SettingKind::Toggle: {
                bool on = nx::ui::setting_on(game_setting, s.key, *s.fallback == '1');
                if (on_off_row(label, desc, &on)) store_setting(s.key, on ? "1" : "0");
                break;
            }
            case SettingKind::Slider:
                setting_line(label, desc, [&](float w, float h, bool) {
                    return slider_value(s.key, s.lo, s.hi, s.fallback, s.fmt, w, h);
                });
                break;
            case SettingKind::Volume:
                setting_line(label, desc, [&](float w, float h, bool) { return volume_value(s, w, h); });
                break;
            case SettingKind::Advanced:
                on_off_row(label, desc, &g_show_advanced);
                if (!g_show_advanced) return;
                break;
            case SettingKind::Special: special(s); break;
        }
    }
}

namespace {

// The island's time while the game is closed, as the game takes it up (game_clock.cpp game_clock_apply_config):
// a stopped clock at game.clock_frozen_at, else the computer's clock plus game.time_travel_offset.
int64_t island_unix_seconds() {
    const int64_t real = int64_t(std::time(nullptr));
    const int64_t offset = std::strtoll(g_game_ini.get("game.time_travel_offset", "0").c_str(), nullptr, 10);
    const std::string frozen = g_game_ini.get("game.clock_frozen_at");
    if (g_game_ini.get("game.clock_speed", "1") == "0" && !frozen.empty()) return std::strtoll(frozen.c_str(), nullptr, 10);
    return real + offset;
}

// The island set to `tm` (local time), as F1's date and time rows (game_clock_set_offset).
void set_island_time(std::tm tm) {
    tm.tm_isdst = -1;
    const int64_t at = int64_t(std::mktime(&tm)), real = int64_t(std::time(nullptr));
    g_game_ini.set("game.time_travel_offset", std::to_string(at - real));
    if (g_game_ini.get("game.clock_speed", "1") == "0") g_game_ini.set("game.clock_frozen_at", std::to_string(at));
    if (!g_game_ini.save()) toast(tr("launcher.settings.save_failed"));
}

std::tm island_tm() { return nx::ui::local_time(std::time_t(island_unix_seconds())); }

// One part of the island's date or time (day, month, ...): its numbers as a choice.
bool time_part(const char* id, int value, int lo, int hi, const char* fmt, float w, float h, int std::tm::*field,
               int base = 0) {
    Choices numbers;
    char text[16];
    for (int n = lo; n <= hi; n++) std::snprintf(text, sizeof text, fmt, n), numbers.push_back({std::to_string(n), text});
    ImGui::PushID(id);
    const bool focused = choice_value(std::to_string(value), numbers, w, h, false, [&](const std::string& v) {
        std::tm tm = island_tm();
        tm.*field = std::atoi(v.c_str()) - base;
        tm.tm_mday = std::min(tm.tm_mday, nx::ui::days_in_month(tm.tm_year + 1900, tm.tm_mon + 1));  // 31 March -> February
        set_island_time(tm);
    });
    ImGui::PopID();
    return focused;
}

// The launcher's own settings (launcher.ini) and its shader build before play (config.ini); F1 shows them too.
void launcher_rows() {
    if (kPhone) {
        bool quick = quick_play_on();
        if (on_off_row(tr("launcher.quick_play"), tr("launcher.quick_play.desc"), &quick)) save_game_ini("launcher.quick_play", quick ? "1" : "0");
        return;
    }
    // Read by play(), not by the game: the builder runs before it (shader_popup).
    bool precompile = g_game_ini.get("video.precompile_shaders", "1") != "0";
    if (on_off_row(tr("launcher.settings.precompile"), tr("launcher.settings.precompile.desc"), &precompile)) {
        g_game_ini.set("video.precompile_shaders", precompile ? "1" : "0");
        if (!g_game_ini.save()) toast(tr("launcher.settings.save_failed"));
    }
    // The launcher's own: new releases looked for at each start (launcher.ini).
    {
        Ini& li = settings();
        if (updated_elsewhere()) {
            text_small(tr("launcher.update.recomplauncher"));
        } else {
            bool check = li.get("launcher.update_check", "1") != "0";
            if (on_off_row(tr("launcher.update.check"), nullptr, &check)) {
                li.set("launcher.update_check", check ? "1" : "0");
                li.save();
                if (check) update_check_start();
            }
        }
        // The game folder's, not launcher.ini's: RecompLauncher's settings write it (recomplauncher.json).
        bool quick = quick_play_on();
        if (on_off_row(tr("launcher.quick_play"), tr("launcher.quick_play.desc"), &quick)) {
            g_game_ini.set("launcher.quick_play", quick ? "1" : "0");
            if (!g_game_ini.save()) toast(tr("launcher.settings.save_failed"));
        }
        bool fullscreen = li.get("launcher.fullscreen", "0") == "1";
        bool fullscreen_changed = on_off_row(tr("launcher.fullscreen"), nullptr, &fullscreen);
        if (fullscreen_changed) {
            if (SDL_SetWindowFullscreen(g_window, fullscreen)) {
                li.set("launcher.fullscreen", fullscreen ? "1" : "0");
                if (!li.save()) toast(tr("launcher.settings.save_failed"));
            } else {
                toast(SDL_GetError());
            }
        }
    }
}

}  // namespace

void page_game() {
    settings_title("tab.game");
    draw_settings(SettingsPage::Game, [](const Setting& s) {
        const std::string name = s.key;
        const float gap = S(8);
        if (name == "launcher") return launcher_rows();
        if (name == "ui_scale") {
            ui_scale_row();
        } else if (name == "ptbr_note") {
            // The translation in the game folder, or in the package's mods/, which the game copies there as it starts
            // (mod_fetch.cpp); the language turns it on (config.cpp).
            const char* base = SDL_GetBasePath();
            const bool ptbr =
                is_dir(g_build.data + "/mods/ptbr/romfs") || (base && is_dir(std::string(base) + "mods/ptbr/romfs"));
            ImGui::PushTextWrapPos(0);
            ImGui::TextColored(col4(ptbr ? kInkSoft : kDanger), "%s",
                               tr(ptbr ? "game.language.ptbr_note" : "game.language.ptbr_missing"));
            ImGui::PopTextWrapPos();
        } else if (name == "time_date") {
            const std::tm tm = island_tm();
            setting_line(tr(s.label), nullptr, [&](float w, float h, bool) {
                const float part = (w - gap * 2) / 3;
                const int year = tm.tm_year + 1900, month = tm.tm_mon + 1;
                bool focused = time_part("day", tm.tm_mday, 1, nx::ui::days_in_month(year, month), "%02d", part, h, &std::tm::tm_mday);
                ImGui::SameLine(0, gap);
                focused |= time_part("month", month, 1, 12, "%02d", part, h, &std::tm::tm_mon, 1);
                ImGui::SameLine(0, gap);
                focused |= time_part("year", year, 2000, 2060, "%d", part, h, &std::tm::tm_year, 1900);
                return focused;
            });
        } else if (name == "time_time") {
            const std::tm tm = island_tm();
            setting_line(tr(s.label), nullptr, [&](float w, float h, bool) {
                const float part = (w - gap) / 2;
                bool focused = time_part("hour", tm.tm_hour, 0, 23, "%02d", part, h, &std::tm::tm_hour);
                ImGui::SameLine(0, gap);
                focused |= time_part("minute", tm.tm_min, 0, 59, "%02d", part, h, &std::tm::tm_min);
                return focused;
            });
        } else if (name == "time_now") {
            const std::tm tm = island_tm();
            char when[64];
            std::snprintf(when, sizeof when, "%04d-%02d-%02d %02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                          tm.tm_hour, tm.tm_min);
            ImGui::PushTextWrapPos(0);
            ImGui::TextColored(col4(kInkSoft), "%s", trf("game.time_travel.island_now", when).c_str());
            ImGui::PopTextWrapPos();
        }
    });
}

void page_video() {
    settings_title("tab.video", true);
    draw_settings(SettingsPage::Video, [](const Setting& s) {
        if (std::string(s.key) != "aa") return;  // the picture's size now: the running game's (F1)
        // DLSS on the GPU the game last ran on (video.gpu_vendor, nvn_vk.cpp)
        const std::string method = nx::ui::aa_method(game_setting);
        const bool nvidia = g_game_ini.get("video.gpu_vendor") == "nvidia";
        choice_row(tr(s.label), tr(s.desc), method, nx::ui::aa_methods(method, nvidia), [](const std::string& m) {
            for (const auto& [k, v] : nx::ui::aa_changes(m, game_setting)) store_setting(k, v);
        });
    });
}

void page_audio() {
    settings_title("tab.audio");
    draw_settings(SettingsPage::Audio, [](const Setting&) {});
}

// A keyboard binding waiting for its key (the Controls tab): pages_key hands it the next key pressed.
int g_capturing = -1;          // its index in kKeyBindings; -1: none

namespace {

bool g_capturing_alt = false;  // for the action's second key (input.key2.<key>)

}  // namespace

int g_captured = 0;            // the key's SDL scancode, once pressed
int g_capture_ended = -1;      // the frame a capture ended: its Escape doesn't also go back

namespace {

// The key a binding names (an SDL scancode name, a US keyboard's) as the player's keyboard layout names it.
std::string key_label(const std::string& name) {
    if (name.empty()) return "-";
    const SDL_Scancode sc = SDL_GetScancodeFromName(name.c_str());
    const char* shown = sc != SDL_SCANCODE_UNKNOWN ? SDL_GetKeyName(SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false)) : "";
    return shown && *shown ? shown : name;
}

// The keyboard bindings, as F1's: each key a button that waits for the next key pressed (Escape cancels, Backspace
// clears a second key).
void key_rows() {
    using nx::ui::kKeyBindings;
    const bool cancel = g_capturing >= 0 && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
    if (g_capturing >= 0 && (g_captured || cancel)) {
        const std::string key = std::string(g_capturing_alt ? "input.key2." : "input.key.") + kKeyBindings[g_capturing].key;
        if (cancel || g_captured == SDL_SCANCODE_ESCAPE) {
        } else if (g_captured == SDL_SCANCODE_BACKSPACE && g_capturing_alt) {
            store_setting(key, "");
        } else {
            store_setting(key, SDL_GetScancodeName(SDL_Scancode(g_captured)));
        }
        g_capturing = -1, g_captured = 0, g_capture_ended = ImGui::GetFrameCount();
    }
    text_small(tr("controls.alt_key.desc"));
    for (int k = 0; k < int(std::size(kKeyBindings)); k++) {
        const nx::ui::KeyBinding& b = kKeyBindings[k];
        ImGui::PushID(k);
        setting_line(tr(b.action), nullptr, [&](float w, float h, bool) {
            bool focused = false;
            const float gap = ImGui::GetStyle().ItemSpacing.x, half = (w - gap) * 0.5f;
            const ImVec2 p = ImGui::GetCursorScreenPos();
            if (const int turns = nx::ui::key_binding_turns(b.key); turns >= 0)  // the way it moves, before the keys
                nx::ui::hz_icon(ImGui::GetWindowDrawList(), nx::ui::kIconArrow, ImVec2(p.x - S(18), p.y + h * 0.5f), S(14),
                                kInk, turns);
            for (int alt = 0; alt < 2; alt++) {
                if (alt) ImGui::SameLine(0, gap);
                if (alt && k >= nx::ui::kAltKeyBindings) break;
                ImGui::PushID(alt);
                const std::string cur = alt ? g_game_ini.get(std::string("input.key2.") + b.key, "")
                                            : g_game_ini.get(std::string("input.key.") + b.key, b.def);
                const bool waiting = g_capturing == k && g_capturing_alt == bool(alt);
                const std::string text = waiting ? tr(alt ? "controls.press_key_alt" : "controls.press_key") : key_label(cur);
                if (button(text.c_str(), waiting ? kBlue : kWhite, true, half)) g_capturing = k, g_capturing_alt = alt, g_captured = 0;
                focused |= nav_focused();
                ImGui::PopID();
            }
            return focused;
        });
        ImGui::PopID();
    }
    actions_line();
    if (button(tr("controls.reset_keys"), kWhite)) {
        for (const nx::ui::KeyBinding& b : kKeyBindings) g_game_ini.set(std::string("input.key.") + b.key, b.def);
        for (int k = 0; k < nx::ui::kAltKeyBindings; k++) g_game_ini.set(std::string("input.key2.") + kKeyBindings[k].key, "");
        toast(tr(g_game_ini.save() ? "common.saved" : "launcher.settings.save_failed"));
    }
}

}  // namespace

void page_controls() {
    settings_title("tab.controls");
    draw_settings(SettingsPage::Controls, [](const Setting& s) {
        if (std::string(s.key) == "keys") return key_rows();
        if (std::string(s.key) == "controller") {
            int n = 0;
            std::string name;
            if (SDL_JoystickID* ids = SDL_GetGamepads(&n)) {
                if (n > 0)
                    if (const char* gp = SDL_GetGamepadNameForID(ids[0])) name = gp;
                SDL_free(ids);
            }
            setting_line(tr(s.label), nullptr, [&](float w, float h, bool) {
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const std::string shown = nx::ui::hz_fit_value(name.empty() ? tr("controls.none") : name, w, g_fonts);
                nx::ui::hz_value(p, w, h, shown.c_str(), kInk, false, g_scale, g_fonts);
                ImGui::Dummy(ImVec2(w, h));
                return false;
            });
        }
    });
}

// The phone's Settings tab: a computer has a tab for each of these.
void page_settings_list() {
    page_title(tr("launcher.settings.title"));
    static const char* const names[] = {"tab.game", "tab.video", "tab.audio", "tab.controls", "tab.online"};
    for (size_t k = 0; k < std::size(kSettingsTabs); k++)
        if (row(tr(names[k]))) open_page(kSettingsTabs[k]);
    space(20);
    if (row(tr("launcher.game_files"))) open_page(Page::GameFiles);
    if (row(tr("report.title"))) open_page(Page::Report);
    if (row(tr("launcher.credits"))) open_page(Page::Credits);
}

void page_game_files() {
    page_title(tr("launcher.game_files"));
    home_rows(true, needs_preparing());
}

void actions_settings() {
    if (kPhone) return;
    actions_line();
    align_right({tr("launcher.settings.open_data")});
    if (button(tr("launcher.settings.open_data"), kWhite)) open_folder(g_build.data);
}

}  // namespace launcher
