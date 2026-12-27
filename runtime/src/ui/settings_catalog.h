// The settings both screens offer: F1's pages in the game (settings.cpp) and the launcher's (launcher/pages.cpp). One
// list per page, in order, with each setting's key, default, choices and when it shows, so the two screens cannot
// drift apart. Data only: each screen draws the rows with its own widgets, and the rows that need what only it has
// (kind Special: the running game's state, an account, a key capture) itself, or not at all.
#pragma once

#include <algorithm>
#include <ctime>
#include <functional>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace nx::rustendo {
struct Friend;
}

namespace nx::ui {

using Choices = std::vector<std::pair<std::string, std::string>>;  // value, shown text (already translated)
// A setting's value in config.ini, `fallback` when the file leaves it out (config_get, or the launcher's Ini).
using SettingGet = std::function<std::string(const std::string& key, const std::string& fallback)>;

enum class SettingKind {
    Section,   // a heading: `key` is its title (i18n)
    Choice,    // one of `choices`
    Toggle,    // on / off: "1" / "0"
    Slider,    // lo..hi, shown with fmt
    Volume,    // a 0..100 % slider with a mute switch (mute_key) before it
    Advanced,  // the Advanced switch (the screen's own, not saved): the rows after it only while it is on
    Special,   // drawn by the screen itself; `key` names the row
};

struct Setting {
    SettingKind kind;
    const char* key;
    const char* label = nullptr;   // i18n
    const char* desc = nullptr;    // i18n; desc_of instead when set
    const char* fallback = "";     // the value when config.ini leaves it out ("1" / "0" for a toggle)
    std::function<Choices(const SettingGet&)> choices;      // Choice
    int lo = 0, hi = 0;                                     // Slider
    const char* fmt = nullptr;                              // Slider
    const char* mute_key = nullptr;                         // Volume
    std::function<bool(const SettingGet&)> shown;           // null: always
    std::function<const char*(const SettingGet&)> desc_of;  // an explanation that depends on other settings
};

enum class SettingsPage { Game, Video, Audio, Controls, Online };
const std::vector<Setting>& settings_page(SettingsPage page);

// config_get_bool's reading of a value: "1", "on", "true", "yes"; `fallback` when left out.
bool setting_on(const SettingGet& get, const std::string& key, bool fallback);

struct SettingChange {
    std::string key, value;
    bool live;  // the setting itself or one a preset sets; false for bookkeeping (the preset turned "custom", ...)
};
// What setting `key` to `value` writes: it first, then what follows from it, each only where it changes the value.
// A preset writes its keys; a preset's key set by hand to another value makes the preset "custom"; leaving real-time
// sync starts the custom time at the computer's clock.
std::vector<SettingChange> setting_changes(const std::string& key, const std::string& value, const SettingGet& get);

// Anti-aliasing is one choice over two keys: video.temporal (DLSS / FSR) and video.antialiasing (FXAA / SMAA, or the
// supersampling kept under the temporal ones).
std::string aa_method(const SettingGet& get);
Choices aa_methods(const std::string& method, bool nvidia);  // DLSS only on NVIDIA's GPUs (or already chosen)
std::vector<std::pair<std::string, std::string>> aa_changes(const std::string& method, const SettingGet& get);

// Keyboard bindings: the action, its config key and its default key (SDL scancode name).
struct KeyBinding {
    const char* action;  // i18n key
    const char* key;     // input.key.<key>
    const char* def;
};
inline constexpr KeyBinding kKeyBindings[] = {
    {"action.move", "move_up", "W"},      {"action.move", "move_down", "S"},   {"action.move", "move_left", "A"},
    {"action.move", "move_right", "D"},   {"action.camera", "cam_up", "I"},    {"action.camera", "cam_down", "K"},
    {"action.camera", "cam_left", "J"},   {"action.camera", "cam_right", "L"}, {"action.a", "a", "Space"},
    {"action.b", "b", "Left Shift"},      {"action.x", "x", "X"},              {"action.y", "y", "F"},
    {"action.l", "l", "Q"},               {"action.r", "r", "E"},              {"action.zl", "zl", "Z"},
    {"action.zr", "zr", "C"},             {"action.plus", "plus", "Return"},   {"action.minus", "minus", "Escape"},
    {"action.dpad", "dpad_up", "Up"},     {"action.dpad", "dpad_down", "Down"}, {"action.dpad", "dpad_left", "Left"},
    {"action.dpad", "dpad_right", "Right"},
    {"action.screenshot", "screenshot", "F12"},  // not a game button: ui.cpp (an HDR PNG with HDR on, nvn_screenshot.cpp)
};
// The game buttons have a second key (input.key2.<key>): all but the screenshot key, which comes last.
constexpr int kAltKeyBindings = int(std::size(kKeyBindings)) - 1;
// The direction a binding's key points, in quarter turns clockwise from up (kIconArrow's); -1 for none.
int key_binding_turns(const char* key);

// Rustendo friends, as both screens show them: a friend's state (offline, online, in ACNH or online in it, another
// game), and a request sent, accepted or declined (rustendo.h) on a thread, one at a time. friend_action_note: what
// it is doing or how it ended (done_key's text when the server said nothing), "" before the first.
std::string friend_state(const rustendo::Friend& f);
void friend_action(std::function<bool(std::string&)> fn, const char* done_key);
bool friend_action_busy();
std::string friend_action_note();

// The island's date rows: a time as this computer's local one, and the days a month (1-12, kept in range) has.
inline std::tm local_time(std::time_t t) {
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    return tm;
}
inline int days_in_month(int year, int month) {
    static const int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    month = std::clamp(month, 1, 12);
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return month == 2 && leap ? 29 : kDays[month - 1];
}

std::string console_text(const char* key);  // the choice the console has, tagged as such
bool lsfg_available();                       // lsfg-vk's Vulkan layer is installed

}  // namespace nx::ui
