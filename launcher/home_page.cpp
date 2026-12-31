// Home: the island in play and Play, the rows beside it, the notices over it, and the game starting.
#include "launcher.h"
#include "pages.h"
#include "rows.h"
#include "prepare_job.h"
#include "phone.h"
#if defined(__ANDROID__)
#include "android.h"
#endif

#include <SDL3/SDL.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>

#include "imgui.h"

#include "saves/save_profiles.h"
#include "saves/save_log.h"
#include "saves/save_storage.h"

#include "ui/i18n.h"
#include "ui/theme.h"
#include "util/files.h"

namespace launcher {

// ---- done and home --------------------------------------------------------------------------------------------

// Set by play(): the launcher stays up, saying so, until the game's window is there to take its place.
double g_opening_since = -1;
bool g_shader_open = false;    // the shader cache builder runs (shader_popup)
bool g_shaders_ready = false;  // it has finished: the next play() starts the game

void play() {
    if (g_opening_since >= 0 || update_pending()) return;  // already starting, or the launcher about to restart
    if (needs_preparing()) return;                         // Home offers that in Play's place (a Discord join comes here too)
    if (const char* missing = cpu_missing_feature()) {  // the game would stop at once
        g_banner = kPhone ? std::string(tr("launcher.cpu_phone")) : trf("launcher.cpu_unsupported", missing);
        return;
    }
    std::string err;
    // The island in play, whatever profile is shown: Play never changes it. Only what a switch cut short left is
    // settled here. The player reads what happened, and presses Play again.
    static std::string told;
    std::string unsettled, own;
    const bool settled = nx::save_profiles::ensure_migrated(g_build.data, &unsettled, &own);
    if (!own.empty()) {
        refresh_save_profiles();
        g_banner = trf("launcher.profiles.own", own), g_profiles_notice = true;
        return;
    }
    if (!settled) {
        nx::log("save_profiles: %s", unsettled.c_str());
    }
    // Without its folder, the game would start a new island there. When it isn't known which island is in play (a
    // switch was cut short), it would save over one that the player may not mean.
    namespace st = nx::save_storage;
    const st::InPlay now = st::in_play(g_build.data);
    const bool never = now == st::InPlay::Aside || now == st::InPlay::Unreadable ||
                       (now == st::InPlay::Present && st::holds(st::device_dir(g_build.data)) == st::Holds::Unknown) ||
                       (!settled && nx::save_profiles::switch_pending(g_build.data));
    if (never && unsettled.empty())  // it changed since ensure_migrated
        unsettled = st::path_utf8(st::device_dir(g_build.data)) + " can't be read or isn't there";
    if (never || (!settled && unsettled != told)) {
        told = unsettled;
        g_banner = trf("launcher.profiles.unsettled", unsettled), g_profiles_notice = true;
        return;
    }
    if (settled) told.clear();
    // The shader cache first when the player asked for it (Settings); shader_popup plays when it has finished.
    if (!kPhone && !g_shaders_ready) {
        Ini ini;
        ini.load(g_build.data + "/config.ini");
        if (ini.get("video.precompile_shaders", "1") != "0") {
            if (shader_build_start(g_build, err))
                g_shader_open = true;
            else
                g_banner = trf("launcher.launch_failed", err);
            return;
        }
    }
    g_shaders_ready = false;
    if (launch_game(g_build, err, g_window))
        g_opening_since = ImGui::GetTime(), start_sound_play();
    else
        g_banner = trf("launcher.launch_failed", err);
}

// The window of the game that play() started opens over this one when its first picture is ready (it is made hidden
// till then, platform_sdl.cpp), and the launcher goes. Its boot screen is black with a small mark at the bottom right,
// so this screen fades to the same black and waits with its own mark there: the game's takes its place. Where the
// game's window cannot be seen (not Windows), after a few seconds.
// Why the game did not start (Android): its code is another version of the app's, and Home offers to prepare it again,
// or the reason itself.
[[maybe_unused]] void launch_refused(const std::string& why) {
    const bool stale = why.rfind("abi", 0) == 0 || why.find("cannot locate symbol") != std::string::npos;
    g_build_stale |= stale;
    if (!needs_preparing())
        g_banner = stale ? std::string(tr("launcher.home.prepare_again.stale")) : trf("launcher.launch_failed", why);
}

void opening_overlay() {
    if (g_opening_since < 0) return;
    double t = ImGui::GetTime() - g_opening_since;
#if defined(__ANDROID__)
    if (std::string why; launch_failed(why)) {
        g_opening_since = -1;
        return launch_refused(why);
    }
#endif
#if defined(_WIN32)
    const double kGiveUp = 90;  // the game shows its window after a minute at most
#else
    const double kGiveUp = 3;
#endif
    // Once the game's window is there the launcher's hides, and goes when its sound logo has played out.
    static bool hidden = false;
    if (!kPhone && !hidden && (game_window_shown() || t > kGiveUp)) SDL_HideWindow(g_window), hidden = true;
    // Play hides the launcher and then quits it: an update being installed finishes first (closing the window is
    // still possible until its files are being swapped, pages_close_requested)
    if (hidden && !start_sound_playing() && !update_busy()) g_exit = true;
    auto out_quart = [](double x) { return float(1 - std::pow(1 - std::clamp(x, 0.0, 1.0), 4.0)); };
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec2 size = ImGui::GetIO().DisplaySize;
    // The page dims to black (0.55 s, decelerating): the card's colours sink first, as a lamp turned down.
    float dim = out_quart(t / 0.55);
    dl->AddRectFilled(ImVec2(0, 0), size, IM_COL32(0, 0, 0, int(255 * dim)));
    // The mark: a ring turning, where the game's own will be (its centre at 92 % x 87.5 % of a 16:9 picture).
    float a = out_quart((t - 0.35) / 0.4);
    if (a <= 0) return;
    float pw = std::min(size.x, size.y * 16.0f / 9.0f), ph = pw * 9.0f / 16.0f;
    ImVec2 c((size.x - pw) * 0.5f + pw * 0.92f, (size.y - ph) * 0.5f + ph * 0.875f + (1 - a) * S(6));
    float r = ph * 0.03f, th = std::max(2.0f, r * 0.22f);
    dl->AddCircle(c, r, IM_COL32(255, 249, 232, int(40 * a)), 48, th);
    float spin = float(t * 4.2);  // radians per second: quick, so the wait feels short
    dl->PathArcTo(c, r, spin, spin + 1.9f, 32);
    dl->PathStroke(IM_COL32(118, 200, 170, int(255 * a)), 0, th);
    const char* text = tr("launcher.opening");
    float fs = font_size(g_body);
    ImVec2 ts = g_body->CalcTextSizeA(fs, FLT_MAX, 0, text);
    dl->AddText(g_body, fs, ImVec2(c.x - r - S(14) - ts.x, c.y - ts.y * 0.5f), IM_COL32(255, 249, 232, int(170 * a)), text);
}

namespace {

// Home's main button, w x h: an icon and the label in the title's font.
bool big_button(const char* label, int icon, float w, float h, bool enabled) {
    const float lip = S(5);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!enabled);
    const bool clicked = nav_card("##play", ImVec2(w, h + lip), true);
    ImGui::EndDisabled();
    if (enabled) hover_anim();  // the pointing hand
    const bool selected = enabled && (pointed_at() || nav_focused() || ImGui::IsItemActive());
    if (selected) g_animating = true;  // the stripes move
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 ink = nx::ui::hz_button_face(dl, p, ImVec2(p.x + w, p.y + h + lip),
                                             !enabled   ? nx::ui::kHzButtonDisabled
                                             : selected ? nx::ui::kHzButtonSelected : nx::ui::kHzButtonNormal, g_scale);
    const float ir = std::min(h * 0.2f, S(16)), pad = S(12), room = w - ir * 2 - pad - S(48), cy = p.y + (h + lip) * 0.5f;
    float fs = font_size(g_title) * 0.9f;
    ImVec2 ts = measure(g_title, fs, label, -1);
    if (ts.x > room) fs *= room / ts.x, ts = measure(g_title, fs, label, -1);
    const float x = p.x + (w - ts.x - ir * 2 - pad) * 0.5f;
    draw_icon(dl, icon, ImVec2(x + ir, cy), ir, ink);
    dl->AddText(g_title, fs, ImVec2(x + ir * 2 + pad, cy - text_middle(g_title, fs)), ink, label);
    return clicked && enabled;
}

// A centred paper pill above the page: warning mark, msg and a button; true when it is pressed.
bool notice_pill(const std::string& msg, const char* label, bool enabled = true) {
    const float r = S(11), pad = S(12), vpad = S(6), gap = ImGui::GetStyle().ItemSpacing.x;
    const float h = button_height() + 2 * vpad;
    const float w = pad + 2 * r + gap + ImGui::CalcTextSize(msg.c_str()).x + gap + button_width(label) + pad;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const ImVec2 p(at.x + std::max(0.0f, (ImGui::GetContentRegionAvail().x - w) * 0.5f), at.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), kSand, h * 0.5f);
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), kSandDeep, h * 0.5f, 0, S(1.5f));
    status_mark(dl, ImVec2(p.x + pad + r, p.y + h * 0.5f), r, Status::Warning);
    dl->AddText(ImVec2(p.x + pad + 2 * r + gap, p.y + h * 0.5f - text_middle(ImGui::GetFont(), ImGui::GetFontSize())), kInk, msg.c_str());
    ImGui::SetCursorScreenPos(ImVec2(p.x + w - pad - button_width(label), p.y + vpad));
    const bool pressed = button(label, kOk, enabled);
    ImGui::SetCursorScreenPos(ImVec2(at.x, p.y + h));
    ImGui::Dummy(ImVec2(0, S(6)));
    return pressed;
}

}  // namespace

// What page_home's Rebuild row does, for the rebuild notice: in a release the game folder prepared again with this
// launcher's version, in a checkout the setup run again. `start` false: only whether it can.
bool rebuild_from_home(bool start) {
    const std::string folder = g_build_folder;
    if (!player_beside().empty()) {
        if (!prepare_built() || !is_prepared_folder(folder)) return false;
        if (start) prep_open({folder}, folder, false, Page::Home), prep_start();
        return true;
    }
    if (*g_build_problem != 0 || !setup_supported() || g_build.exe.rfind(g_build.data, 0) != 0 ||
        g_build.exe.find("build") == std::string::npos)
        return false;
    if (start) start_setup(true);
    return true;
}

// The launcher was updated and the game folder not rebuilt since (g_rebuild_notice), once its popup is answered.
void rebuild_notice() {
    if (!g_rebuild_notice || g_rebuild_popup || needs_preparing() || !rebuild_from_home(false)) return;
    if (notice_pill(tr("launcher.rebuild.notice"), tr("launcher.home.prepare_yes"), !update_pending()))
        rebuild_from_home(true);
}

// A newer release on GitHub (desktop.cpp): "New update detected" and a button that installs it, or opens its page.
void update_notice() {
    const UpdateInfo u = update_info();
    if (!u.available) return;
    // In place when it can be (update_can_install), else the release page; then the restart into it.
    const UpdateProgress pr = update_progress();
    const bool busy = pr.stage != UpdateStage::Idle && pr.stage != UpdateStage::Done && pr.stage != UpdateStage::Failed;
    const bool in_place = update_can_install() || pr.stage != UpdateStage::Idle;
    std::string msg = trf("launcher.update.available", u.version);
    const char* get = tr(in_place ? "launcher.update.install" : "launcher.update.get");
    switch (pr.stage) {
        case UpdateStage::Downloading: msg = tr("launcher.update.downloading"); break;
        case UpdateStage::Checking: msg = tr("launcher.update.checking"); break;
        case UpdateStage::Unpacking:
        case UpdateStage::Installing: msg = tr("launcher.update.installing"); break;
        case UpdateStage::Done: msg = trf("launcher.update.installed", u.version), get = tr("launcher.update.restart"); break;
        case UpdateStage::Failed: msg = trf("launcher.update.failed", pr.error), get = tr("launcher.update.get"); break;
        default: break;
    }
    if (notice_pill(msg, get, !busy)) {
        if (pr.stage == UpdateStage::Done) update_restart();
        else if (pr.stage != UpdateStage::Failed && in_place) update_install_start();
        else SDL_OpenURL(u.url.c_str());
    }
}

// The game folder's code is another Project Horizons', or not this computer's: it has to be prepared again to be played.
bool needs_preparing() {
    return !player_beside().empty() && prepare_built() && is_prepared_folder(g_build_folder) &&
           (g_build_stale || std::strcmp(g_build_problem, "launcher.reason.no_game_lib") == 0 ||
            std::strcmp(g_build_problem, "launcher.reason.cpu_game_lib") == 0);
}

namespace {

void ask_prepare_again() {
    ask({tr("launcher.home.prepare_ask"), tr("launcher.home.prepare_text"), tr("launcher.home.prepare_yes"),
         [] { rebuild_from_home(true); }});
}

// The emblem, whose island is in play (or `why` there is none), and the main button.
void home_hero(const char* name, const char* why, bool again) {
    const float w = ImGui::GetContentRegionAvail().x, x = ImGui::GetCursorPosX(), r = S(kPhone && !phone_upright() ? 44 : 60);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    nx::ui::theme_emblem(ImGui::GetWindowDrawList(), ImVec2(p.x + w * 0.5f, p.y + r), r * 16 / 7);  // its tile is 2r wide (14 of its 16 units)
    ImGui::Dummy(ImVec2(w, 2 * r));
    space(14);
    centered(name, g_title, 1.7f * font_size(g_body) / font_size(g_title), kInk);
    if (why) space(4), centered(why, g_body, 1.2f, kInk);
    space(14);
    const float bw = std::min(w, S(380)), bh = S(kPhone ? 76 : 72);
    ImGui::SetCursorPosX(x + std::floor((w - bw) * 0.5f));
    if (!again) {
        if (big_button(tr("launcher.play"), nx::ui::kIconPlay, bw, bh, !update_pending())) play();
    } else if (big_button(tr("launcher.home.prepare_again"), nx::ui::kIconRefresh, bw, bh, !update_pending())) {
        ask_prepare_again();
    }
}

}  // namespace

void home_rows(bool valid, bool again) {
    const bool player = !player_beside().empty();  // a release; else a checkout, which has the setup's own ways
    if (valid && !kPhone) {  // the phone has tabs for them
        if (row(tr("launcher.mods.title"))) open_page(Page::Mods);
        ImGui::BeginDisabled(update_pending());
        if (row(tr("launcher.home.saves"))) open_page(Page::Saves);
        ImGui::EndDisabled();
        space(14);
    }
    if (valid && row(tr("launcher.addons.title"))) open_page(Page::AddOns);
    if (row(tr(player ? "launcher.home.change_game" : "launcher.home.change"), nullptr, false)) pick(kPickBuild);
    ImGui::BeginDisabled(update_pending());
    if (player && !again && rebuild_from_home(false) && row(tr("launcher.home.prepare_again"), nullptr, false)) ask_prepare_again();
    if (!player && rebuild_from_home(false) && row(tr("launcher.home.rebuild"), nullptr, false, kInk, tr("launcher.home.rebuild.desc")))
        rebuild_from_home(true);
    ImGui::EndDisabled();
    if (!player && row(tr("launcher.home.start_over"))) g_page = Page::Welcome;
    if (kPhone) return;
#if defined(__APPLE__)
    const bool desktop = row(tr("launcher.home.install_app"), nullptr, false, kInk, tr("launcher.home.install_app.desc"));
#else
    const bool desktop = row(tr("launcher.home.desktop"), nullptr, false, kInk, tr("launcher.home.desktop.desc"));
#endif
    if (row(tr("report.title"))) open_page(Page::Report);
    if (!desktop) return;
    const DesktopResult r = add_to_desktop();
    toast(r.ok ? trf("launcher.desktop.done", r.where)
          : !r.kept.empty() ? trf("launcher.desktop.taken", r.kept) : std::string(tr("launcher.desktop.failed")));
}

// The island and Play at the left, the rest as rows at the right; one under the other in a narrow window.
void page_home() {
    const bool valid = *g_build_problem == 0, again = needs_preparing();
    const std::string why = valid ? "" : trf("launcher.home.missing", tr(g_build_problem));
    // Nothing to play: the first run's choices, unless preparing the same folder again mends it
    if (!valid && !again) return page_welcome(tr("launcher.home.title_missing"), why.c_str());
    if (!g_banner.empty()) heading("", "");
    const std::string name = valid ? island_in_play() : tr("launcher.home.title_missing");
    const char* text = valid ? (again ? tr("launcher.home.prepare_again.stale") : nullptr) : why.c_str();
    if (kPhone) {
        static float hero_h = 0;  // the last frame's
        const float room = ImGui::GetContentRegionAvail().y, top = ImGui::GetCursorPosY();
        ImGui::SetCursorPosY(top + std::floor(std::max(0.0f, (room - hero_h) * 0.42f)));
        const float from = ImGui::GetCursorPosY();
        home_hero(name.c_str(), text, again);
        hero_h = ImGui::GetCursorPosY() - from;
        return;
    }
    const float w = ImGui::GetContentRegionAvail().x, inset = S(26.67f);
    if (g_portrait || w < S(820)) {
        space(8);
        home_hero(name.c_str(), text, again);
        space(14);
        ImGui::Indent(inset), home_rows(valid, again), ImGui::Unindent(inset);
        return;
    }
    static float hero_h = 0, rows_h = 0;  // the last frame's: the shorter one is centred beside the other
    const float left = std::floor(w * 0.46f), gap = S(90) - inset, y = ImGui::GetCursorPosY();
    const float room = std::max({std::min(ImGui::GetContentRegionAvail().y, S(560)), hero_h, rows_h});
    const auto side = [&](const char* id, float x, float width, float& h, auto&& draw) {
        ImGui::SetCursorPos(ImVec2(x, y + std::floor((room - h) * 0.5f)));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(inset, 0));
        ImGui::BeginChild(id, ImVec2(width, 0),
                          ImGuiChildFlags_NavFlattened | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_AutoResizeY,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        draw();
        ImGui::EndChild();
        h = ImGui::GetItemRectSize().y;
    };
    const float x = ImGui::GetCursorPosX();
    side("##hero", x, left, hero_h, [&] { home_hero(name.c_str(), text, again); });
    side("##rows", x + left + gap, w - left - gap, rows_h, [&] { home_rows(valid, again); });
}
// The shader cache builder that Play started (play()): its progress, then Play again. Stop keeps what it compiled
// (saved every minute); Play now stops it and starts the game.
void shader_popup() {
    if (!g_shader_open) return;
    static bool stopping = false, play_after = false;
    const ShaderBuild s = shader_build_state();
    if (s.finished && (s.exit_code == 0 || stopping)) {
        g_shader_open = false;
        const bool go = s.exit_code == 0 || play_after;
        stopping = play_after = false;
        if (go) g_shaders_ready = true, play();
        return;
    }
    ImGui::OpenPopup("shaders");
    ImGui::SetNextWindowSize(ImVec2(std::min(ImGui::GetIO().DisplaySize.x * 0.9f, S(560)), 0));
    if (!ImGui::BeginPopupModal("shaders", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) return;
    g_animating = true;  // the count moves
    ImGui::PushFont(g_title);
    ImGui::SetWindowFontScale(0.72f * g_title_em);
    ImGui::TextWrapped("%s", tr("launcher.shaders.title"));
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopFont();
    ImGui::TextWrapped("%s", tr("launcher.shaders.text"));
    ImGui::Dummy(ImVec2(0, S(6)));
    // Preparing is quick next to compiling: a tenth of the bar.
    const float part = s.total ? float(double(s.done) / double(s.total)) : 0.0f;
    const bool failed = s.finished;
    const std::string what = !s.total ? std::string(tr("launcher.shaders.starting"))
                                      : translate(s.phase == 0 ? "launcher.shaders.preparing" : "launcher.shaders.compiling",
                                                  {std::to_string(s.done), std::to_string(s.total)}, "");
    progress_bar(what.c_str(), s.phase >= 2 ? 1.0f : s.phase == 1 ? 0.1f + 0.9f * part : 0.1f * part, failed);
    if (failed) words(translate("launcher.shaders.failed", {std::to_string(s.exit_code)}, "").c_str(), kDanger);
    ImGui::Dummy(ImVec2(0, S(6)));
    if (failed) {
        if (button(tr("launcher.shaders.skip"), kOk)) g_shader_open = false, g_shaders_ready = true, play();
        ImGui::SameLine();
        if (button(tr("common.close"), kWhite)) g_shader_open = false;
    } else if (!stopping) {
        if (button(tr("launcher.stop"), kDanger)) stopping = true, shader_build_cancel();
        ImGui::SameLine();
        if (button(tr("launcher.shaders.skip"), kWhite)) stopping = play_after = true, shader_build_cancel();
    }
    if (!g_shader_open) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

}  // namespace launcher
