// The first run: what the game is prepared from, and in a checkout the setup that builds the game (pipeline.cpp).
#include "pages.h"
#include "prepare_job.h"
#include "rows.h"

#include "ui/i18n.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <thread>

namespace launcher {

namespace {

// The games found in the player's folders, looked for once, on a thread: a full Downloads folder takes a while.
struct Search {
    std::mutex lock;
    std::vector<Found> found;
    bool done = false;
};

std::shared_ptr<Search> search;

std::vector<Found> games_found() {
    if (!search) {
        search = std::make_shared<Search>();
        const std::vector<std::string> near = {settings().get("files.last_dir")};
        const bool prepare = prepare_built();
        std::thread([s = search, near, prepare] {
            std::vector<Found> all = search_files(Kind::Game, near), found;
            if (prepare)
                for (Found& f : search_files(Kind::Extract, near)) all.push_back(std::move(f));
            for (Found& f : all) {
                const bool usable = f.check.status != Status::Error || (prepare && f.check.unprepared);
                const bool known = std::any_of(found.begin(), found.end(), [&](const Found& o) { return same_path(o.path, f.path); });
                if (usable && !known && found.size() < 3) found.push_back(std::move(f));
            }
            std::lock_guard lk(s->lock);
            s->found = std::move(found), s->done = true;
        }).detach();
    }
    std::lock_guard lk(search->lock);
    if (!search->done) g_animating = true;  // shown when it is there
    return search->found;
}

void use_found(const Found& f) {
    if (!player_beside().empty()) return use_build_folder(f.path);
    if (f.kind == Kind::Extract) return prep_open({f.path}, "", false, Page::Welcome);
    use_game_folder(f.path);
    g_page = Page::Files;
}

bool files_ready() { return !g_game.path.empty() && g_game.check.status != Status::Error; }

bool prereqs_block() {
    return std::any_of(g_prereqs.begin(), g_prereqs.end(), [](const Prereq& p) { return p.status == Status::Error; });
}

const char* stage_label(int s) {
    static const char* keys[] = {"launcher.stage.tools",   "launcher.stage.game",   "launcher.stage.mods",
                                 "launcher.stage.recompile", "launcher.stage.shaders", "launcher.stage.fonts",
                                 "launcher.stage.build"};
    return s >= 0 && s < kStageCount ? tr(keys[s]) : tr("launcher.stage.prepare");
}

std::vector<std::string> g_log;
bool g_rebuild = false;  // started from Home: no files page to go back to

// The job's output, following the end unless scrolled up.
void log_view(float height, const std::vector<std::string>& lines) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, col4(kInk));
    // Corners no rounder than the scrollbars are thick: a rounder one leaves their ends outside it (ImGui insets the
    // grab 3 px at most, not by the window's rounding).
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, ImGui::GetStyle().ScrollbarSize * 0.5f);
    ImGui::BeginChild("##log", ImVec2(0, height), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::PopStyleVar();
    ImGui::PushStyleColor(ImGuiCol_Text, col4(kSand));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(8), S(2)));
    ImGui::SetWindowFontScale(0.78f);
    // At the end of the last frame's: a box that got lower (the phone turned) is still followed.
    float* end = ImGui::GetStateStorage()->GetFloatRef(ImGui::GetID("end"));
    const bool follow = ImGui::GetScrollY() >= std::min(*end, ImGui::GetScrollMaxY()) - 4;
    *end = ImGui::GetScrollMaxY();
    ImGuiListClipper clip;
    clip.Begin(int(lines.size()));
    while (clip.Step())
        for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) ImGui::TextUnformatted(lines[size_t(i)].c_str());
    if (follow) ImGui::SetScrollHereY(1.0f);
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

}  // namespace

void search_again() { search.reset(); }

void source_rows() {
    const bool release = !player_beside().empty();
    const char* why = !prepare_built()                    ? release ? tr("launcher.prep.not_built") : nullptr
                      : !prepare_tools().problem.empty() ? tr("launcher.prep.tools_missing_short") : nullptr;
    if (prepare_built() || release) {
        ImGui::BeginDisabled(why != nullptr);
        if (row(tr("launcher.source.files"))) pick(kPickGameFiles);
        if (row(tr("launcher.source.extract"))) pick(kPickGameFolder);
        ImGui::EndDisabled();
    }
    if (why) words(why, kDanger);
}

void page_welcome(const char* title, const char* text) {
    const bool release = !player_beside().empty();
    const float w = ImGui::GetContentRegionAvail().x, r = S(34);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    nx::ui::theme_emblem(ImGui::GetWindowDrawList(), ImVec2(p.x + w * 0.5f, p.y + r + S(8)), r * 16 / 7);
    ImGui::Dummy(ImVec2(w, 2 * r));
    section_line(title ? title : tr("launcher.welcome.title"));
    if (text || !g_banner.empty()) heading("", nullptr);
    if (text) words(text);
    const std::vector<Found> found = games_found();
    for (const Found& f : found) {
        ImGui::PushID(f.path.c_str());
        const bool ready = f.kind == Kind::Game && !f.check.unprepared;
        if (row(file_name(f.path).c_str(), tr(ready ? "launcher.found.ready" : "launcher.found.unprepared"), true, kInk,
                f.path.c_str()))
            use_found(f);
        ImGui::PopID();
    }
    if (!found.empty()) space(14);
    source_rows();
    if (release) {
        if (row(tr("launcher.source.prepared"))) pick(kPickBuild);
    } else {  // a checkout builds the game here from a prepared folder, or plays what was built before
        ImGui::BeginDisabled(!setup_supported());
        if (row(tr("launcher.source.prepared"))) g_banner.clear(), g_page = Page::Files;
        ImGui::EndDisabled();
        if (row(tr("launcher.welcome.existing"))) pick(kPickBuild);
        if (!setup_supported()) words(tr("launcher.welcome.windows"));
    }
    space(6);
    words(tr("launcher.welcome.legal"));
    space(20);
    language_row();
    space(12);
    const char* help = tr("launcher.help.discord");
    if (button(help, kWhite, true, std::max(S(270), button_width(help)))) SDL_OpenURL(kDiscordUrl);
}

// ---- a checkout's setup ---------------------------------------------------------------------------------------

void page_files() {
    page_title(tr("launcher.files.title"));
    words(tr("launcher.files.text"));
    if (row(tr("launcher.item.game"), g_game.path.empty() ? tr("launcher.choose") : short_path(g_game.path).c_str(), false,
            kInk, g_game.check.text.c_str()))
        pick(kPickGame);
    if (g_game.check.status == Status::Error) words(g_game.check.text.c_str(), kDanger);
    space(18);
    if (g_game.check.unprepared && prepare_built()) {
        if (button(tr("launcher.prep.this_folder"), kOk)) prep_open({g_game.path}, "", true, Page::Files);
        ImGui::SameLine();
    }
    if (button(tr("launcher.next"), kOk, files_ready())) {
        g_banner.clear();
        g_prereqs = check_prerequisites(g_install);
        g_page = Page::Install;
    }
}

void page_install() {
    page_title(tr("launcher.install.title"));
    words(tr("launcher.install.text"));
    const std::string free = trf("launcher.install.free", human_size(free_space(g_install)));
    if (row(tr("launcher.install.folder"), short_path(g_install).c_str(), false, kInk, free.c_str())) pick(kPickInstall);
    section_line(tr("launcher.checks.title"));
    bool missing_tools = false;
    for (const Prereq& p : g_prereqs) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 c = ImGui::GetCursorScreenPos();
        const float r = S(11), lh = ImGui::GetTextLineHeight() * 1.3f;
        status_mark(dl, ImVec2(c.x + r, c.y + lh * 0.5f), r, p.status);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 2 * r + S(10));
        words((tr(p.label) + std::string(": ") + p.detail).c_str(), p.status == Status::Error ? kDanger : kInk);
        const std::string l = p.label;
        if (p.status != Status::Ok && l != "launcher.check.disk" && l != "launcher.check.ram" && l != "launcher.check.scripts")
            missing_tools = true;
    }
    if (const std::string cmd = install_command(); missing_tools && !cmd.empty()) {
        space(6);
        words(tr("launcher.install.hint"));
        words(cmd.c_str(), nx::ui::kHzTabSel);
        if (button(tr("launcher.copy"), kWhite)) SDL_SetClipboardText(cmd.c_str()), toast(tr("launcher.copied"));
        words(tr("launcher.install.other_distro"));
    }
    space(6);
    words(tr("launcher.install.download"));
    space(18);
    if (button(tr("launcher.start"), kOk, !prereqs_block())) save_files(), start_setup(false);
    ImGui::SameLine();
    if (button(tr("launcher.recheck"), kWhite)) g_prereqs = check_prerequisites(g_install);
}

void start_setup(bool rebuild) {
    SetupArgs a;
    a.install_dir = rebuild ? g_build.data : g_install;
    // A rebuild keeps the game folder the install folder links to; a new setup links the chosen one.
    if (!rebuild && is_dir(g_game.path)) a.game = g_game.path;
    std::string err;
    g_log.clear();
    g_rebuild = rebuild;
    if (!setup_start(a, err)) {
        g_banner = trf("launcher.build.start_failed", err);
        return;
    }
    g_banner.clear();
    g_page = Page::Build;
}

void setup_back() {
    if (g_page == Page::Files) g_page = Page::Welcome;
    else if (g_page == Page::Install) g_page = Page::Files;
    else if (setup_state().running) ask_stop();
    else g_page = g_rebuild ? Page::Home : Page::Install;
}

void page_build() {
    const SetupState s = setup_state();
    setup_lines(g_log.size(), g_log);
    if (s.finished && s.exit_code == 0 && !s.cancelled) return game_built(g_rebuild ? g_build.data : g_install);
    JobView v;
    v.failed = s.finished && !s.cancelled, v.running = !s.finished;
    v.title = tr(v.failed ? "launcher.build.failed_title" : v.running ? "launcher.build.title" : "launcher.build.stopped_title");
    v.text = v.failed ? trf("launcher.build.failed", stage_label(s.stage)) + " " + tr("launcher.build.failed_hint")
                      : std::string(tr(v.running ? "launcher.build.text" : "launcher.build.cancelled"));
    if (v.failed && !s.last_line.empty()) v.errors.push_back(s.last_line);
    v.what = stage_label(s.stage);
    v.fraction = setup_progress(s);
    v.time = trf("launcher.build.elapsed", clock_text(s.elapsed));
    if (s.running && s.eta >= 0) v.time += "   ·   " + trf("launcher.build.eta", clock_text(s.eta));
    v.lines = &g_log;
    v.log_path = setup_log_path();
    if (job_page(v)) start_setup(g_rebuild);
}

bool job_page(const JobView& v) {
    static bool details = false;
    page_title(v.title.c_str());
    words(v.text.c_str());
    for (const std::string& e : v.errors) words(e.c_str(), kDanger);
    space(18);
    if (!v.failed || v.fraction > 0) progress_bar(v.what.c_str(), v.fraction, v.failed), space(14);
    if (v.failed && v.fraction > 0) {  // its end says more than the error alone; a refused file is said in full above
        const size_t n = v.lines->size();
        for (size_t i = n > 6 ? n - 6 : 0; i < n && !details; i++) text_small((*v.lines)[i].c_str());
        text_small(v.log_path.c_str());
        space(6);
    }
    bool retry = false;
    const char* show = tr(details ? "launcher.build.hide_details" : "launcher.build.show_details");
    if (v.running) {
        const char* stop = tr("launcher.stop");
        if (button(stop, kWhite, true, std::max(S(180), button_width(stop)))) ask_stop();
    } else {
        retry = button(tr("launcher.retry"), kOk);
        ImGui::SameLine();
        if (!kPhone && button(tr("launcher.open_logs"), kWhite)) open_folder(parent_dir(v.log_path));
    }
    ImGui::SameLine();
    if (button(show, kWhite, true, std::max(S(180), button_width(show)))) details = !details;
    if (!details) return retry;
    space(6);
    text_small(v.time.c_str());
    log_view(std::max(S(200), ImGui::GetContentRegionAvail().y - S(4)), *v.lines);
    if (button(tr("launcher.copy_log"), kWhite)) {
        std::string all;
        for (const std::string& l : *v.lines) all += l + "\n";
        SDL_SetClipboardText(all.c_str());
        toast(tr("launcher.copied"));
    }
    return retry;
}

}  // namespace launcher
