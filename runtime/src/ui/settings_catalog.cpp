#include "ui/settings_catalog.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <thread>

#include "config_presets.h"
#include "platform.h"
#include "rustendo_client.h"
#include "ui/i18n.h"

namespace nx::ui {

namespace {

using Get = const SettingGet&;

Setting section(const char* title) { return {SettingKind::Section, title}; }
Setting special(const char* name, const char* label = nullptr, const char* desc = nullptr) {
    return {SettingKind::Special, name, label, desc};
}
Setting choice(const char* key, const char* label, const char* desc, const char* fallback,
               std::function<Choices(Get)> choices) {
    Setting s{SettingKind::Choice, key, label, desc, fallback};
    s.choices = std::move(choices);
    return s;
}
Setting toggle(const char* key, const char* label, const char* desc, bool fallback) {
    return {SettingKind::Toggle, key, label, desc, fallback ? "1" : "0"};
}
Setting slider(const char* key, const char* label, const char* desc, int lo, int hi, const char* fallback,
               const char* fmt) {
    Setting s{SettingKind::Slider, key, label, desc, fallback};
    s.lo = lo, s.hi = hi, s.fmt = fmt;
    return s;
}
Setting volume(const char* key, const char* mute_key, const char* label, const char* desc = nullptr) {
    Setting s{SettingKind::Volume, key, label, desc, "100"};
    s.mute_key = mute_key;
    return s;
}
Setting when(Setting s, std::function<bool(Get)> shown) {
    s.shown = std::move(shown);
    return s;
}

bool time_travel_off(Get get) { return !setting_on(get, "game.time_travel_enabled", true); }
bool temporal_aa(Get get) {
    const std::string m = aa_method(get);
    return m == "dlaa" || m == "fsr";
}
bool hdr_on(Get get) { return get("video.hdr", "off") != "off"; }
bool rustendo(Get get) { return get("online.mode", "rustendo") != "local"; }  // a former "nextendo" too

std::vector<Setting> game_page() {
    return {
        choice("game.language", "game.language", "game.language.desc", "auto",
               [](Get) -> Choices {
                   return {{"auto", tr("game.language.system")},  {"en-US", "English (US)"},
                           {"en-GB", "English (UK)"},             {"es", "Español (España)"},
                           {"es-419", "Español (Latinoamérica)"}, {"fr", "Français"},
                           {"fr-CA", "Français (Canada)"},        {"de", "Deutsch"},
                           {"it", "Italiano"},                    {"nl", "Nederlands"},
                           {"ru", "Русский"},                     {"ja", "日本語"},
                           {"ko", "한국어"},                      {"zh-CN", "简体中文"},
                           {"zh-TW", "繁體中文"},                 {"pt-BR", "Português (Brasil)"}};
               }),
        // The pt-BR fan translation is a mod (config.cpp): whether it is installed.
        when(special("ptbr_note"), [](Get get) { return get("game.language", "auto") == "pt-BR"; }),
        choice("ui.language", "ui.language", "ui.language.desc", "auto",
               [](Get) {
                   Choices c = {{"auto", tr("common.auto")}};
                   for (const UiLanguage& l : ui_languages()) c.push_back({l.code, l.native_name});
                   return c;
               }),
        special("ui_scale", "ui.scale", "ui.scale.desc"),  // F1's in config.ini, the launcher's in launcher.ini
        toggle("video.show_fps", "video.show_fps", nullptr, false),
        section("game.section.time"),
        toggle("game.time_travel_enabled", "game.time_travel.sync", "game.time_travel.sync.desc", true),
        when(special("time_date", "game.time_travel.date"), time_travel_off),
        when(special("time_time", "game.time_travel.time"), time_travel_off),
        when(choice("game.clock_speed", "game.clock_speed", "game.clock_speed.desc", "1",
                    [](Get) -> Choices {
                        return {{"0", tr("game.clock_speed.stopped")}, {"1", tr("game.clock_speed.real")},
                                {"2", "2×"}, {"4", "4×"}, {"12", trf("game.clock_speed.day", "2 h")},
                                {"24", trf("game.clock_speed.day", "1 h")}, {"60", "60×"}};
                    }),
             time_travel_off),
        when(special("time_now"), time_travel_off),  // the island's date and time now
#if defined(NX_LAUNCHER_UI) || (!defined(__ANDROID__) && !NX_IOS)
        section("launcher.section"),
        special("launcher"),  // the launcher's own (launcher.ini) and its shader build before play (config.ini)
#endif
    };
}

std::vector<Setting> video_page() {
    std::vector<Setting> v = {section("video.section.screen")};
#if !defined(__ANDROID__)  // a phone's game is always the whole screen
    v.push_back(choice("video.fullscreen", "video.display", nullptr, "0", [](Get) -> Choices {
        return {{"0", tr("video.display.windowed")}, {"1", tr("video.display.fullscreen")}};
    }));
    v.push_back(when(choice("video.window", "video.window_size", nullptr, "auto",
                            [](Get) -> Choices {
                                return {{"auto", tr("common.auto")},    {"1280x720", "1280 × 720"},
                                        {"1600x900", "1600 × 900"},     {"1920x1080", "1920 × 1080"},
                                        {"2560x1440", "2560 × 1440"},   {"3840x2160", "3840 × 2160"}};
                            }),
                     [](Get get) { return get("video.fullscreen", "0") != "1"; }));
#endif
    v.push_back(toggle("video.vsync", "video.vsync", "video.vsync.desc", true));

    v.push_back(section("video.section.picture"));
    // The screen's own first: the picture drawn at the window's rows and in its shape.
    v.push_back(choice("video.resolution", "video.resolution", "video.resolution.desc", plat::kDefaultResolution,
                       [](Get) {
                           Choices c = {{"window", tr("video.resolution.window")},
                                        {"native", console_text("video.resolution.native")}};
#if defined(__ANDROID__)
                           c.insert(c.begin(), {"auto", tr("video.resolution.auto")});
#endif
                           // Below 540 for weak phones and integrated GPUs: blurrier, but the 3D scene's cost falls
                           // with the rows.
                           for (const char* r : {"360", "432", "480", "540", "720", "900", "1080", "1440"})
                               c.push_back({r, std::string(r) + "p"});
                           c.push_back({"2160", "2160p (4K)"});
                           return c;
                       }));
    v.push_back(choice("video.aspect", "video.aspect", "video.aspect.desc", plat::kDefaultAspect, [](Get) -> Choices {
        return {{"auto", tr("video.aspect.screen")}, {"16:9", console_text("video.aspect.original")},
                {"16:10", "16:10"}, {"4:3", "4:3"}, {"21:9", "21:9"}, {"32:9", "32:9"},
                {"20:9", trf("video.aspect.phone", "20:9")}, {"19.5:9", trf("video.aspect.phone", "19.5:9")}};
    }));
    v.push_back(special("picture_now"));  // what the two above give now: the 3D picture's rows and shape
    v.push_back(choice("video.mode", "video.mode", nullptr, "docked", [](Get) -> Choices {
        return {{"docked", console_text("video.render.docked")}, {"handheld", tr("video.render.handheld")}};
    }));

    v.push_back(section("video.section.performance"));
    v.push_back(choice("video.preset", "video.preset", "video.preset.desc", "custom", [](Get) -> Choices {
        return {{"custom", tr("video.preset.custom")}, {"quality", tr("video.preset.quality")},
                {"balanced", tr("video.preset.balanced")}, {"low", tr("video.preset.low")}};
    }));
    v.push_back(choice("video.frame_rate", "video.framerate", "video.framerate.desc", "30", [](Get) -> Choices {
        return {{"30", console_text("video.framerate.30")}, {"60", tr("video.framerate.60")},
                {"90", tr("video.framerate.90")}, {"120", tr("video.framerate.120")}};
    }));
    v.push_back(special("aa", "video.aa", "video.aa.desc"));  // one choice over two keys (aa_changes)
    // Built-in (nvn_framegen.cpp) always; lsfg-vk when it is installed (or already chosen); AMD FSR 3 (nvn_temporal.cpp)
    // on Windows, which needs DLSS or FSR anti-aliasing (their depth and motion vectors).
    Setting fg = choice("video.frame_gen", "video.framegen", nullptr, "off", [](Get get) {
        const std::string cur = get("video.frame_gen", "off");
        Choices c = {{"off", console_text("video.framegen.off")}, {"builtin", tr("video.framegen.builtin")}};
        if (lsfg_available() || cur == "lsfg") c.push_back({"lsfg", tr("video.framegen.lsfg")});
#if defined(_WIN32)
        if (get("video.temporal", "off") != "off" || cur == "fsr") c.push_back({"fsr", tr("video.framegen.fsr")});
#endif
        return c;
    });
    fg.desc_of = [](Get get) {
        const std::string cur = get("video.frame_gen", "off");
#if defined(_WIN32)
        const bool temporal_on = get("video.temporal", "off") != "off", fsr3 = true;
#else
        const bool temporal_on = false, fsr3 = false;  // builtin.only offers FSR 3: not here
#endif
        return cur == "lsfg"  ? (lsfg_available() ? "video.framegen.desc" : "video.framegen.missing")
               : cur == "fsr" ? (temporal_on ? "video.framegen.fsr.desc" : "video.framegen.fsr.needs")
                              : temporal_on || !fsr3 ? "video.framegen.builtin.desc" : "video.framegen.builtin.only";
    };
    v.push_back(std::move(fg));

    // Fine-tuning, behind the Advanced switch: upscaling quality, supersampling, HDR, filtering, legacy FSR 1, GPU.
    v.push_back(section("video.section.advanced"));
    v.push_back({SettingKind::Advanced, "video.advanced", "video.advanced", "video.advanced.desc"});
    v.push_back(section("video.section.aa"));
    v.push_back(when(choice("video.antialiasing", "video.supersample", "video.supersample.desc", "off",
                            [](Get) -> Choices {
                                return {{"off", tr("video.supersample.native")}, {"ssaa15", tr("video.supersample.15")},
                                        {"ssaa2", tr("video.supersample.2")}};
                            }),
                     [](Get get) {
                         const std::string m = aa_method(get);
                         return m != "fxaa" && m != "smaa";
                     }));
    v.push_back(when(choice("video.upscale", "video.upscale", "video.upscale.desc", "native",
                            [](Get get) -> Choices {
                                return {{"native", tr(aa_method(get) == "dlaa" ? "video.upscale.dlaa"
                                                                               : "video.upscale.native")},
                                        {"quality", tr("video.upscale.quality")},
                                        {"balanced", tr("video.upscale.balanced")},
                                        {"performance", tr("video.upscale.performance")},
                                        {"ultra", tr("video.upscale.ultra")}};
                            }),
                     temporal_aa));
    v.push_back(when(choice("video.dlss_model", "video.dlss_model", "video.dlss_model.desc", "4.5",  // nvn_temporal_dlss.cpp
                            [](Get) -> Choices {
                                return {{"4.5", tr("video.dlss_model.45")}, {"4", tr("video.dlss_model.4")}};
                            }),
                     [](Get get) { return aa_method(get) == "dlaa"; }));
    v.push_back(when(choice("video.fsr_version", "video.fsr_version", nullptr, "auto",
                            [](Get) -> Choices {
                                return {{"auto", tr("video.fsr_version.auto")}, {"3", tr("video.fsr_version.3")}};
                            }),
                     [](Get get) { return aa_method(get) == "fsr"; }));
    // FSR's own RCAS, or ours after DLSS (nvn_temporal.cpp)
    v.push_back(when(slider("video.temporal_sharpness_pct", "video.sharpness", nullptr, 0, 100, "60", "%d%%"),
                     temporal_aa));
    v.push_back(choice("video.hdr", "video.hdr", "video.hdr.desc", "off", [](Get) -> Choices {
        return {{"off", tr("video.hdr.off")}, {"scrgb", "scRGB"}, {"hdr10", "HDR10"}};
    }));
    // read live by the present pass (nvn_present.cpp)
    v.push_back(when(choice("video.hdr_tonemap", "video.hdr_tonemap", "video.hdr_tonemap.desc", "hdr",
                            [](Get) -> Choices {
                                return {{"hdr", tr("video.hdr_tonemap.hdr")},
                                        {"renodrt", tr("video.hdr_tonemap.renodrt")},
                                        {"vanilla", tr("video.hdr_tonemap.vanilla")}};
                            }),
                     hdr_on));
    v.push_back(when(slider("video.hdr_peak_nits", "video.hdr_peak", "video.hdr_peak.desc", 400, 4000, "1000", "%d nits"),
                     hdr_on));
    v.push_back(when(slider("video.hdr_game_nits", "video.hdr_game", "video.hdr_game.desc", 80, 500, "203", "%d nits"),
                     hdr_on));
    v.push_back(when(slider("video.hdr_ui_nits", "video.hdr_ui", "video.hdr_ui.desc", 80, 500, "203", "%d nits"),
                     hdr_on));
    v.push_back(when(choice("video.hdr_gamma", "video.hdr_gamma", "video.hdr_gamma.desc", "2.2",
                            [](Get) -> Choices { return {{"2.2", "2.2"}, {"srgb", "sRGB"}}; }),
                     hdr_on));
    v.push_back(choice("video.anisotropy", "video.aniso", "video.aniso.desc", "game", [](Get) -> Choices {
        return {{"game", console_text("video.aniso.game")}, {"2", "2x"}, {"4", "4x"}, {"8", "8x"}, {"16", "16x"}};
    }));
    // Read live: low draws the shadow maps at half size (nvn_ultrawide.cpp), off skips them (nvn_draw.cpp).
    v.push_back(choice("video.shadows", "video.shadows", "video.shadows.desc", "on", [](Get) -> Choices {
        return {{"on", console_text("common.on")}, {"low", tr("video.shadows.low")}, {"off", tr("common.off")}};
    }));

    // FSR 1: a spatial upscale of the finished picture to a window larger than it (what DLSS and FSR do better).
    v.push_back(section("video.section.legacy"));
    v.push_back(choice("video.upscaler", "video.upscaler", "video.upscaler.desc", plat::kDefaultUpscaler, [](Get) -> Choices {
        return {{"linear", tr("video.upscaler.linear")}, {"fsr", tr("video.upscaler.fsr")}};
    }));
    v.push_back(when(slider("video.fsr_sharpness_pct", "video.fsr1_sharpness", nullptr, 0, 100, "80", "%d%%"),
                     [](Get get) { return get("video.upscaler", plat::kDefaultUpscaler) == "fsr"; }));
#if !defined(__ANDROID__)  // one GPU in a phone
    v.push_back(choice("video.gpu", "video.gpu", nullptr, "auto", [](Get) -> Choices {
        return {{"auto", tr("common.auto")}, {"discrete", tr("video.gpu.discrete")},
                {"integrated", tr("video.gpu.integrated")}};
    }));
#endif
    v.push_back(toggle("video.shader_prepare", "video.shaders", "video.shaders.desc", true));
#if defined(__ANDROID__)
    v.push_back(toggle("video.async_shaders", "video.async_shaders", "video.async_shaders.desc", true));
    // Read live (thermal.cpp): no restart.
    v.push_back(choice("video.thermal", "video.thermal", "video.thermal.desc", "balanced", [](Get) -> Choices {
        return {{"performance", tr("video.thermal.performance")}, {"balanced", tr("video.thermal.balanced")},
                {"cool", tr("video.thermal.cool")}};
    }));
    v.push_back(toggle("video.root_clocks", "video.root_clocks", "video.root_clocks.desc", false));
    // Read when Vulkan is loaded (platform_android.cpp load_vulkan): a restart.
    v.push_back(choice("video.gpu_driver", "video.gpu_driver", "video.gpu_driver.desc", "auto", [](Get) -> Choices {
        return {{"auto", tr("common.auto")}, {"turnip", tr("video.gpu_driver.turnip")},
                {"system", tr("video.gpu_driver.system")}, {"custom", tr("video.gpu_driver.custom")}};
    }));
    // A custom driver without moving files by hand: picked, copied into drivers/ and chosen.
    v.push_back(special("gpu_driver_import", "video.gpu_driver.import", "video.gpu_driver.import.desc"));
#else
    v.push_back(toggle("video.async_shaders", "video.async_shaders", "video.async_shaders.desc", false));
#endif
    return v;
}

std::vector<Setting> audio_page() {
    std::vector<Setting> v = {
        volume("audio.volume", "audio.mute", "audio.volume"),
        volume("audio.music_volume", "audio.mute_music", "audio.music"),
        volume("audio.effects_volume", "audio.mute_effects", "audio.effects"),
        volume("audio.dialog_volume", "audio.mute_dialog", "audio.dialog", "audio.dialog.desc"),
        toggle("audio.reverb", "audio.reverb", "audio.reverb.desc", true),
    };
#if !defined(__ANDROID__)
    v.push_back(toggle("audio.surround", "audio.surround", "audio.surround.desc", false));
#endif
    v.push_back(toggle("audio.mute_background", "audio.background", nullptr, false));
    return v;
}

std::vector<Setting> controls_page() {
    std::vector<Setting> v = {
        special("controller", "controls.device"),
        choice("input.layout", "controls.layout", nullptr, "console",
               [](Get) -> Choices {
                   return {{"console", tr("controls.layout.console")}, {"xbox", tr("controls.layout.xbox")}};
               }),
        choice("controls.glyphs", "controls.glyphs", nullptr, "auto",
               [](Get) -> Choices {
                   return {{"auto", tr("controls.glyphs.auto")},
                           {"switch", tr("controls.glyphs.switch")},
                           {"xbox", tr("controls.glyphs.xbox")},
                           {"playstation", tr("controls.glyphs.playstation")},
                           {"playstation5", tr("controls.glyphs.playstation5")},
#if !defined(__ANDROID__)
                           {"keyboard", tr("controls.glyphs.keyboard")},
#endif
                   };
               }),
        toggle("input.rumble", "controls.rumble", nullptr, true),
    };
#if !defined(__ANDROID__)
    v.push_back(toggle("input.background", "controls.background", "controls.background.desc", false));
    v.push_back(toggle("input.hide_mouse", "controls.hide_mouse", "controls.hide_mouse.desc", true));
#endif
    v.push_back(slider("input.deadzone", "controls.deadzone", nullptr, 5, 50, "24", "%d%%"));
    for (const auto& [key, label] : {std::pair{"input.invert_l", "controls.invert_l"},  // hle_hid.cpp: invert_sticks
                                     std::pair{"input.invert_r", "controls.invert_r"}})
        v.push_back(choice(key, label, nullptr, "none", [](Get) -> Choices {
            return {{"none", tr("controls.invert.none")}, {"x", tr("controls.invert.x")},
                    {"y", tr("controls.invert.y")}, {"xy", tr("controls.invert.xy")}};
        }));
#if defined(__ANDROID__)
    // A controller whose X and Y arrive swapped (platform_android_input.cpp: swap_xy).
    v.push_back(toggle("input.swap_xy", "controls.swap_xy", "controls.swap_xy.desc", false));
    // Phones: the on-screen controls instead of keyboard keys.
    v.push_back(toggle("input.touch_controls", "controls.touch", "controls.touch.desc", true));
    v.push_back(slider("input.touch_opacity", "controls.touch_opacity", nullptr, 10, 100, "60", "%d%%"));
    v.push_back(slider("input.touch_size", "controls.touch_size", nullptr, 50, 150, "100", "%d%%"));
    v.push_back(toggle("input.touch_run", "controls.touch_run", "controls.touch_run.desc", true));
    v.push_back(toggle("input.touch_stick_hide", "controls.touch_stick_hide", "controls.touch_stick_hide.desc", false));
    v.push_back(special("touch_layout"));  // the right stick, the screen, the layout editor (the device's own)
#else
    v.push_back(section("controls.keyboard"));
    v.push_back(special("keys"));  // the keyboard bindings, each set by pressing the key
#endif
    return v;
}

// Network mode: Local Only (no online server) or Rustendo (account, friends, server status). Local Play peer visits
// (docs/LOCAL_PLAY.md) follow their own switch in all of them.
std::vector<Setting> online_page() {
    return {
        section("tab.online"),
        special("mode", "online.mode", "online.mode.desc"),
        toggle("online.show_ping", "online.show_ping", "online.show_ping.desc", false),
        when(section("online.section.rustendo"), rustendo),
        when(special("rustendo"), rustendo),  // the account, friends, a custom server, the last error
        when(toggle("online.auto_open", "online.auto_open", "online.auto_open.desc", false), rustendo),
        when(toggle("online.show_dodo", "online.show_dodo", "online.show_dodo.desc", false), rustendo),
        when(special("server_status", "online.server"), rustendo),
        // An Eden room, whatever the network mode and the local play switch: F1 joins it, the launcher tests it.
        section("online.section.room"),
        special("room"),
        section("online.section.local"),
        special("local_enabled", "online.enabled", "online.enabled.desc"),  // held on while a session runs
        when(special("local"), [](Get get) { return get("online.enabled", "0") == "1"; }),  // address, join, players
#if !defined(__ANDROID__)  // Rich Presence talks to the Discord desktop app (discord_presence.cpp): phones have none
        section("tab.discord"),
        toggle("discord.enabled", "discord.presence", "discord.presence.desc", true),
        choice("discord.join", "discord.join", "discord.join.desc", "private",
               [](Get) -> Choices {
                   return {{"private", tr("discord.join.private")}, {"invite", tr("discord.join.invite")},
                           {"public", tr("discord.join.public")}};
               }),
#endif
    };
}

}  // namespace

const std::vector<Setting>& settings_page(SettingsPage page) {
    static const std::vector<Setting> pages[] = {game_page(), video_page(), audio_page(), controls_page(), online_page()};
    return pages[int(page)];
}

bool setting_on(const SettingGet& get, const std::string& key, bool fallback) {
    const std::string v = get(key, "");
    if (v.empty()) return fallback;
    return v == "1" || v == "on" || v == "true" || v == "yes";
}

std::vector<SettingChange> setting_changes(const std::string& key, const std::string& value, const SettingGet& get) {
    std::vector<SettingChange> out;
    // Leaving real-time sync: the custom time starts at the computer's clock, not the last offset.
    if (key == "game.time_travel_enabled" && value == "0") out.push_back({"game.time_travel_offset", "0", false});
    out.push_back({key, value, true});
    if (key == "video.preset") {
        if (const ConfigPreset* p = config_preset_named(value))
            for (const auto& [k, v] : p->keys)
                if (get(k, "") != v) out.push_back({k, v, true});
    } else if (const char* v = config_preset_value(get("video.preset", "custom"), key); v && value != v) {
        out.push_back({"video.preset", "custom", false});
    }
    return out;
}

std::string aa_method(const SettingGet& get) {
    const std::string aa = get("video.antialiasing", "off");
    const std::string fxaa_smaa = aa == "fxaa" || aa == "smaa" ? aa : "off";
#if defined(_WIN32)
    const std::string temporal = get("video.temporal", "off");
    return temporal != "off" ? temporal : fxaa_smaa;
#else
    return fxaa_smaa;
#endif
}

Choices aa_methods(const std::string& method, [[maybe_unused]] bool nvidia) {
    Choices c;
#if defined(_WIN32)
    if (nvidia || method == "dlaa") c.push_back({"dlaa", tr("video.aa.dlss")});
    c.push_back({"fsr", tr("video.aa.fsr")});
#endif
    c.push_back({"smaa", tr("video.aa.smaa")});
    c.push_back({"fxaa", tr("video.aa.fxaa")});
    c.push_back({"off", console_text("video.aa.off")});
    return c;
}

std::vector<std::pair<std::string, std::string>> aa_changes(const std::string& method, const SettingGet& get) {
    const bool temporal = method == "dlaa" || method == "fsr";
    const std::string aa = get("video.antialiasing", "off");
    std::vector<std::pair<std::string, std::string>> out = {{"video.temporal", temporal ? method : "off"}};
    if (method == "fxaa" || method == "smaa") out.push_back({"video.antialiasing", method});
    else if (aa == "fxaa" || aa == "smaa") out.push_back({"video.antialiasing", "off"});  // supersampling kept otherwise
    // AMD's frame generation needs DLSS's or FSR's depth and motion vectors
    if (!temporal && get("video.frame_gen", "off") == "fsr") out.push_back({"video.frame_gen", "off"});
    return out;
}

int key_binding_turns(const char* key) {
    if (std::strstr(key, "_up")) return 0;
    if (std::strstr(key, "_right")) return 1;
    if (std::strstr(key, "_down")) return 2;
    if (std::strstr(key, "_left")) return 3;
    return -1;
}

std::string friend_state(const rustendo::Friend& f) {
    if (f.status == 0) return tr("online.friends.offline");
    if (!f.app_id.empty() && std::strtoull(f.app_id.c_str(), nullptr, 16) == rustendo::kAcnhTitleId)
        return tr(f.status == 2 ? "online.friends.acnh_online" : "online.friends.acnh");
    return tr(f.app_id.empty() ? "online.friends.online" : "online.friends.other_game");
}

namespace {
std::mutex g_friend_mu;
std::atomic<bool> g_friend_busy{false};
std::string g_friend_message;  // under g_friend_mu
}  // namespace

void friend_action(std::function<bool(std::string&)> fn, const char* done_key) {
    if (g_friend_busy.exchange(true)) return;
    std::thread([fn = std::move(fn), done_key] {
        std::string message;
        const bool ok = fn(message);
        std::lock_guard lk(g_friend_mu);
        g_friend_message = ok && message.empty() ? tr(done_key) : message;
        g_friend_busy = false;
    }).detach();
}

bool friend_action_busy() { return g_friend_busy; }

std::string friend_action_note() {
    std::lock_guard lk(g_friend_mu);
    return g_friend_busy ? tr("online.friends.sending") : g_friend_message;
}

std::string console_text(const char* key) { return std::string(tr(key)) + " · " + tr("common.console_tag"); }

bool lsfg_available() {
    // lsfg-vk installs an implicit Vulkan layer manifest.
    namespace fs = std::filesystem;
    std::error_code ec;
    std::string home = std::getenv("HOME") ? std::getenv("HOME") : "";
    for (const std::string& d : {std::string("/usr/share/vulkan/implicit_layer.d"),
                                 std::string("/etc/vulkan/implicit_layer.d"),
                                 home + "/.local/share/vulkan/implicit_layer.d"}) {
        if (!fs::is_directory(d, ec)) continue;
        for (auto& e : fs::directory_iterator(d, ec))
            if (e.path().filename().string().find("lsfg") != std::string::npos) return true;
    }
    return false;
}

}  // namespace nx::ui
