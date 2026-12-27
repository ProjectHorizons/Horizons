// The preparation of the game folder (prepare_job.h): the page with the player's files, and the one it runs on.
#include "pages.h"
#include "prep_picks.h"
#include "prepare_job.h"
#include "rows.h"
#if defined(__ANDROID__)
#include "android.h"
#endif

#include "archive.h"
#include "ui/i18n.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>

namespace launcher {

namespace {

namespace np = nx::prepare;

PrepPicks g_picks;
std::vector<std::string> g_extra;  // platforms besides this computer's
int g_serial = 0;                  // the probe's answer shown
bool g_probed = false;             // `g_probe` is the answer to the picks as they are
np::ProbeResult g_probe;
Page g_prep_from = Page::Welcome;  // where Back leads
bool g_resumed = false;            // the picks of a preparation that did not finish (prep_resume)
std::vector<std::string> g_prep_log;

std::string lower_text(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trn(const char* key, const std::vector<std::string>& args) { return translate(key, args, key); }
std::string message_text(const np::Message& m) { return translate(m.key, m.args, m.text); }

bool from_packages() { return !g_picks.inputs.empty() && np::is_package(g_picks.inputs[0]); }
bool from_archive() { return !g_picks.inputs.empty() && np::is_archive(g_picks.inputs[0]); }

void probe() {
    g_probed = false;
    if (g_picks.inputs.empty()) return;
    if (from_packages()) probe_start(g_picks.inputs, g_picks.dlc, g_picks.prod_keys, g_picks.title_keys);
    else probe_start(g_picks.inputs, g_picks.dlc);
}

// The folder holding the RomFS found (as romfs/, extract/romfs/, or a game folder's romfs.pak): the game folder when
// it is prepared where it is. "" when the RomFS is no such folder's (two picks named otherwise, one folder holding all).
std::string romfs_home() {
    if (!g_probed || g_probe.romfs.path.empty()) return "";
    std::string r = g_probe.romfs.path;
    while (r.size() > 1 && (r.back() == '/' || r.back() == '\\')) r.pop_back();
    const std::string name = lower_text(file_name(r));
    if (name != "romfs" && name != "romfs.pak") return "";
    std::string d = parent_dir(r);
    if (name == "romfs" && lower_text(file_name(d)) == "extract") d = parent_dir(d);
    if (same_path(d, g_probe.exefs)) return "";  // the ExeFS folder itself is no game folder
    return d;
}

// Where the game folder is written, and whether that is where the RomFS already is (nothing copied).
std::string out_dir(bool* here = nullptr) {
    const std::string home = romfs_home();
    const bool in_place = g_picks.in_place && !home.empty();
    const std::string out = in_place ? home : g_picks.out;
    if (here) *here = !home.empty() && (in_place || same_path(out, home));
    return out;
}

std::vector<std::string> platforms_chosen() {
    std::vector<std::string> out;
    const std::string host = prepare_host_platform();
    for (const std::string& p : prepare_platforms())
        if (p == host || std::find(g_extra.begin(), g_extra.end(), p) != g_extra.end()) out.push_back(p);
    return out;
}

const char* platform_label(const std::string& p) {
    if (p == "windows-x64") return "Windows";
    if (p == "linux-x64") return "Linux";
    if (p == "macos-arm64") return "macOS";
    if (p == "android-arm64") return "Android";
    if (p == "ios-arm64") return "iOS";
    return p.c_str();
}

// The game folder's check: usable or why not, the free space against what the preparation needs.
FileCheck out_check() {
    bool here = false;
    const std::string out = out_dir(&here);
    if (out.empty()) return {};
    if (is_file(out)) return {Status::Error, tr("launcher.prep.out.file")};
    if (!here && dir_has_other_things(out)) return {Status::Error, tr("launcher.prep.out.busy")};
    if (g_probed && !here && path_within(out, g_probe.romfs.path))
        return {Status::Error, tr("launcher.prep.out.in_romfs")};
    const uint64_t free = free_space(out);
    if (!g_probed || !g_probe.ok) return {Status::Ok, trf("launcher.install.free", human_size(free))};
    const PrepareSpace sp = prepare_space(g_probe, std::max<size_t>(1, platforms_chosen().size()), here);
    if (free < sp.need)
        return {Status::Error, trn("launcher.prep.out.space_low", {human_size(sp.need), human_size(free)})};
    return {Status::Ok, trn("launcher.prep.out.space", {human_size(free), human_size(sp.need), human_size(sp.result)})};
}

// What is missing before Prepare can start; nullptr when it can. What is in red above needs no more words.
const char* not_ready(const FileCheck& out) {
    if (!prepare_tools().problem.empty()) return "";
    if (from_packages() && g_picks.prod_keys.empty()) return tr("launcher.prep.why.keys");
    if (!g_probed) return tr("launcher.prep.checking");
    if (!g_probe.ok || out.status == Status::Error) return "";
    return out.status == Status::Empty ? tr("launcher.prep.why.out") : nullptr;
}

// What a picked file or folder was found to be.
std::string role_of(const std::string& in) {
    if (!g_probed) return tr("launcher.prep.checking");
    if (from_archive()) return tr("launcher.prep.role.archive");
    for (const np::Message& m : g_probe.messages)  // an NSP or XCI file: what it holds (English, as the reader says)
        if (m.key == "prepare.input.package" && m.path == in && m.args.size() == 2) return m.args[1];
    if (from_packages()) return "";
    const bool ex = !g_probe.exefs.empty() && path_within(g_probe.exefs, in);
    const bool ro = !g_probe.romfs.path.empty() && path_within(g_probe.romfs.path, in);
    return tr(ex && ro ? "launcher.prep.role.both" : ex ? "launcher.prep.role.exefs"
              : ro ? "launcher.prep.role.romfs" : "launcher.prep.role.none");
}

std::string addon_of(const std::string& in) {
    if (!g_probed) return tr("launcher.prep.checking");
    for (const np::DlcInfo& d : g_probe.dlc)
        if (path_within(d.path, in))
            if (const char* name = np::dlc_name(d.index)) return name;
    return tr("launcher.prep.dlc.ok");
}

// One picked file or folder. True when pressed: it goes from the list.
bool picked_row(const std::string& path, const std::string& role) {
    ImGui::PushID(path.c_str());
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const bool pressed = row(file_name(path).c_str(), role.empty() ? nullptr : role.c_str(), false, kInk,
                             trf("launcher.prep.remove", path).c_str(), S(40));
    const float h = ImGui::GetItemRectSize().y;
    draw_icon(ImGui::GetWindowDrawList(), nx::ui::kIconCross, ImVec2(at.x + w - S(12), at.y + h * 0.5f), S(9), kInkSoft);
    ImGui::PopID();
    return pressed;
}

// The probe's errors, then its warnings.
void findings() {
    for (const np::Severity s : {np::Severity::Error, np::Severity::Warning})
        for (const np::Message& m : g_probe.messages)
            if (m.severity == s && m.key != "prepare.input.keys_missing")  // the keys' row says it
                words(message_text(m).c_str(), s == np::Severity::Error ? kDanger : kInk);
}

void take_key(const std::string& path) {
    // prod.keys names header_key; title.keys holds rights ids only
    std::string head(1 << 16, '\0');
    size_t got = 0;
    if (SDL_IOStream* io = SDL_IOFromFile(path.c_str(), "rb")) got = SDL_ReadIO(io, head.data(), head.size()), SDL_CloseIO(io);
    head.resize(got);
    const bool prod = lower_text(head).find("header_key") != std::string::npos;
    (prod ? g_picks.prod_keys : g_picks.title_keys) = path;
    settings().set(prod ? "prepare.prod_keys" : "prepare.title_keys", path);
}

// A second folder joins the first when the first is one half only (an ExeFS, or a RomFS); else it replaces it.
void take_folder(const std::string& path) {
    bool join = false;
    if (g_picks.inputs.size() == 1 && g_picks.inputs[0] != path && !from_archive() && !from_packages()) {
        np::ProbeOptions po;
        po.verify_nso = false, po.walk_romfs = false;
        const np::ProbeResult r = np::probe({g_picks.inputs[0]}, po);
        join = r.has("prepare.input.no_exefs") || r.has("prepare.input.no_romfs");
    }
    if (!join) g_picks.inputs.clear();
    g_picks.inputs.push_back(path);
}

void add_unique(std::vector<std::string>& to, const std::string& path) {
    if (std::find(to.begin(), to.end(), path) == to.end()) to.push_back(path);
}

const char* stage_label(int s) {
    static const char* keys[] = {"launcher.prep.stage.check",  "launcher.prep.stage.exefs",   "launcher.prep.stage.recompile",
                                 "launcher.prep.stage.shaders", "launcher.prep.stage.packs",  "launcher.prep.stage.compile",
                                 "launcher.prep.stage.finish"};
    return s >= kPrepCheck && s <= kPrepFinish ? tr(keys[s - kPrepCheck]) : tr("launcher.stage.prepare");
}

// "Project Horizons Game" beside the game's files, or "... 2" when that one holds something else.
std::string folder_beside(const std::string& files) {
    const std::string beside = parent_dir(files);
    const std::string name = path_join(can_write(beside) || !is_dir(files) ? beside : files, "Project Horizons Game");
    std::string out = name;
    for (int n = 2; dir_has_other_things(out) || is_file(out); n++) out = name + " " + std::to_string(n);
    return out;
}

// What to do about a preparation that stopped on an error.
std::string failure_text(const PrepareState& s) {
    if (s.rc == 2) return tr("launcher.prep.refused");
    // not the RomFS's fault, nor an antivirus's for sure: the error says what it is
    const char* hint = kPhone || prepare_blocked(s.error) ? tr("launcher.prep.hint.other")
                       : s.stage == kPrepCompile ? tr("launcher.prep.hint.compile")
                       : s.stage == kPrepShaders ? tr("launcher.prep.hint.shaders") : tr("launcher.prep.hint.other");
    return trf("launcher.prep.failed", stage_label(s.stage)) + " " + hint;
}

// The check's findings translated, else the stage's own words
std::vector<std::string> errors_of(const PrepareState& s) {
    std::vector<std::string> out;
    for (const np::Message& m : s.messages)
        if (s.stage == kPrepCheck && m.severity == np::Severity::Error) out.push_back(message_text(m));
    if (out.empty() && !s.error.empty()) out.push_back(s.error);
    return out;
}

}  // namespace

std::string prepare_summary(const PrepareState& s) {
    if (!s.finished) return std::string(stage_label(s.stage)) + " · " + std::to_string(int(s.overall * 100)) + "%";
    if (s.rc == 4) return tr("launcher.prep.cancelled");
    std::string out;
    for (const std::string& e : errors_of(s)) out += (out.empty() ? "" : " ") + e;
    return out;
}

bool is_game_file(const std::string& path) { return is_file(path) && (np::is_archive(path) || np::is_package(path)); }

void prep_open(const std::vector<std::string>& inputs, const std::string& out, bool in_place, Page from) {
    Ini& s = settings();
    g_picks = PrepPicks();
    g_picks.inputs = inputs;
    g_picks.prod_keys = s.get("prepare.prod_keys"), g_picks.title_keys = s.get("prepare.title_keys");
    if (!is_file(g_picks.prod_keys)) g_picks.prod_keys.clear();
    if (!is_file(g_picks.title_keys)) g_picks.title_keys.clear();
    g_picks.in_place = in_place;
    g_picks.out = !out.empty() ? out : s.get("prepare.out", kPhone ? "" : default_game_dir());
    g_extra.clear();
    const std::string extra = s.get("prepare.platforms");
    for (size_t a = 0; a < extra.size();) {
        size_t b = extra.find(',', a);
        if (b == std::string::npos) b = extra.size();
        if (b > a) g_extra.push_back(extra.substr(a, b - a));
        a = b + 1;
    }
    g_resumed = false;
    g_prep_from = from;
    g_banner.clear();
    if (g_picks.out.empty() && !inputs.empty()) g_picks.out = folder_beside(inputs[0]);
    prepare_tools(true);  // again: the player may have put them back
    probe();
    g_page = Page::Prepare;
}

void prep_take(const std::vector<std::string>& paths) {
    if (paths.empty()) return;
    if (g_page != Page::Prepare) prep_open({}, "", false, g_page);
    g_banner.clear();
    settings().set("files.last_dir", parent_dir(paths[0]));
    for (const std::string& path : paths) {
        const std::string name = lower_text(file_name(path));
        if (name.ends_with(".keys") || name.ends_with(".txt")) {
            take_key(path);
        } else if (np::is_archive(path)) {
            g_picks.inputs = {path};
        } else if (np::is_package(path)) {  // the base game, its update, its add-ons: together
            if (!from_packages()) g_picks.inputs.clear(), g_picks.dlc.clear();
            add_unique(g_picks.inputs, path);
        } else if (from_packages() && is_file(path)) {
            add_unique(g_picks.inputs, path);  // not one of them: the check says so
        } else if (np::dlc_index_from_path(path) >= 0 && !g_picks.inputs.empty()) {
            add_unique(g_picks.dlc, path);
        } else {
            take_folder(path);
        }
    }
    settings().save();
    if (g_picks.out.empty() && !g_picks.inputs.empty()) g_picks.out = folder_beside(g_picks.inputs[0]);
    probe();
}

void prep_take_addon(const std::string& folder) {
    add_unique(g_picks.dlc, folder);
    probe();
}

void prep_take_out(const std::string& folder) {
    // A folder holding other things (Documents, a games folder): the game folder goes inside it.
    g_picks.out = dir_has_other_things(folder) ? path_join(folder, "Project Horizons Game") : folder;
    g_picks.in_place = false;
}

bool prep_offer(const std::string& folder) {
    if (!prepare_built() || !is_dir(folder)) return false;
    const Page from = g_page == Page::Prepare || g_page == Page::Preparing ? Page::Welcome : g_page;
    if (is_prepared_folder(folder)) {
        prep_open({folder}, folder, false, from);
        return true;
    }
    np::ProbeOptions po;
    po.verify_nso = false, po.walk_romfs = false;
    const np::ProbeResult r = np::probe({folder}, po);
    if (r.exefs.empty() && r.romfs.path.empty()) return false;
    prep_open({folder}, "", true, from);
    return true;
}

bool prep_resume() {
    PrepPicks kept;
    if (const PrepareState s = prepare_state(); s.running || (s.finished && s.rc != 4 && load_picks(settings(), kept))) {
        kept = PrepPicks();  // Android: it went on with the app closed
        if (load_picks(settings(), kept)) g_picks = kept;
        g_page = Page::Preparing;
        return true;
    }
    if (const std::string folder = prepare_unseen(); !folder.empty()) {
        clear_picks(settings());
        settings().save();
        game_prepared(folder);
        return true;
    }
    if (!prepare_built() || !load_picks(settings(), kept)) return false;
    prep_open(kept.inputs, kept.out, kept.in_place, *g_build_problem ? Page::Welcome : Page::Home);
    g_picks = kept;
    g_resumed = true;
    probe();
    return true;
}

void prep_back() {
    if (g_page == Page::Preparing) {
#if defined(__ANDROID__)
        if (prepare_running()) return to_background();
#endif
        if (prepare_running()) return ask_stop();
        g_page = Page::Prepare;
        return probe();
    }
    clear_picks(settings());  // given up
    settings().save();
    g_page = g_prep_from;
}

void prep_start() {
    PrepareArgs a;
    a.inputs = g_picks.inputs;
    a.dlc = g_picks.dlc;
    if (from_packages()) a.prod_keys = g_picks.prod_keys, a.title_keys = g_picks.title_keys;
    bool here = false;
    a.out = out_dir(&here);
    a.in_place = g_picks.in_place && here;
    a.platforms = platforms_chosen();
    std::string err;
    g_prep_log.clear();
    if (!prepare_start(a, err)) {
        g_banner = trf("launcher.prep.start_failed", err);
        return;
    }
    Ini& s = settings();
    if (!here) s.set("prepare.out", a.out);
    std::string extra;
    for (const std::string& p : g_extra) extra += (extra.empty() ? "" : ",") + p;
    s.set("prepare.platforms", extra);
    save_picks(s, g_picks);
    s.save();
    g_banner.clear();
    g_resumed = false;
    g_page = Page::Preparing;
}

void page_prepare() {
    if (probe_poll(g_serial, g_probe)) g_probed = true;
    page_title(tr("launcher.prep.title"));
    if (const PrepareTools& t = prepare_tools(); !t.problem.empty())
        words((kPhone ? std::string(tr("launcher.prep.tools_phone")) : trf("launcher.prep.tools_missing", t.problem)).c_str(), kDanger);
    if (g_picks.inputs.empty()) return source_rows();
    if (g_resumed) words(tr("launcher.prep.resumed"));
    if (!g_probed) g_animating = true;  // the answer shows when it comes

    for (size_t k = 0; k < g_picks.inputs.size(); k++)
        if (picked_row(g_picks.inputs[k], role_of(g_picks.inputs[k]))) {
            g_picks.inputs.erase(g_picks.inputs.begin() + long(k));
            if (g_picks.inputs.empty()) g_picks.dlc.clear();
            return probe();
        }
    for (size_t k = 0; k < g_picks.dlc.size(); k++)
        if (picked_row(g_picks.dlc[k], addon_of(g_picks.dlc[k]))) {
            g_picks.dlc.erase(g_picks.dlc.begin() + long(k));
            return probe();
        }
    if (g_probed) findings();
    if (from_packages()) {
        if (row(tr("launcher.prep.add_files"), nullptr, false)) pick(kPickGameFiles);
        std::string keys = g_picks.prod_keys.empty() ? "" : file_name(g_picks.prod_keys);
        if (!g_picks.title_keys.empty()) keys += (keys.empty() ? "" : ", ") + file_name(g_picks.title_keys);
        if (row(tr("launcher.prep.keys"), keys.empty() ? tr("launcher.choose") : keys.c_str(), false, kInk,
                tr("launcher.prep.keys.desc")))
            pick(kPickPrepKeys);
    } else {
        const bool half = g_probed && g_picks.inputs.size() == 1 &&
                          (g_probe.has("prepare.input.no_exefs") || g_probe.has("prepare.input.no_romfs"));
        if (half && row(tr("launcher.prep.other_folder"), nullptr, false)) pick(kPickGameFolder);
        if (!half && row(tr("launcher.addons.add"), nullptr, false, kInk, tr("launcher.prep.dlc.desc"))) pick(kPickPrepDlc);
    }

    const FileCheck out = out_check();
    if (row(tr("launcher.prep.out"), short_path(out_dir()).c_str(), false, kInk, out.text.c_str())) pick(kPickPrepOut);
    if (out.status == Status::Error) words(out.text.c_str(), kDanger);
    else if (kPhone) text_small(out.text.c_str());
    if (const std::string home = romfs_home(); !home.empty() && !same_path(g_picks.out, home))
        on_off_row(tr("launcher.prep.in_place"), trf("launcher.prep.in_place.desc", home).c_str(), &g_picks.in_place);

    space(10);
    const char* why = not_ready(out);
    const char* go = tr("launcher.prep.start");
    if (button(go, kOk, !why, main_button_width(go))) return prep_start();
    if (why && *why && kPhone) {
        words(why);
    } else if (why && *why) {
        ImGui::SameLine(0, S(16));
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (button_height() - ImGui::GetTextLineHeight() * 1.3f) * 0.5f);
        words(why);
    }

    if (kPhone) return;  // its game is built for itself only
    section_line(tr("launcher.prep.options"));
    for (const std::string& p : prepare_platforms()) {
        if (p == prepare_host_platform()) continue;  // always built: Play needs it
        const auto at = std::find(g_extra.begin(), g_extra.end(), p);
        bool on = at != g_extra.end();
        if (!on_off_row(trf("launcher.prep.also", platform_label(p)).c_str(), tr("launcher.prep.platforms"), &on)) continue;
        if (on) g_extra.push_back(p);
        else g_extra.erase(at);
    }
}

void page_preparing() {
    const PrepareState s = prepare_state();
    prepare_lines(g_prep_log.size(), g_prep_log);
    if (s.finished && s.rc == 0) {
        prepare_unseen();
        clear_picks(settings());
        settings().save();
        return game_prepared(s.out);
    }
    JobView v;
    v.failed = s.finished && s.rc != 4;
    v.running = !s.finished;
    v.title = tr(v.failed ? "launcher.prep.failed_title" : v.running ? "launcher.prep.running_title" : "launcher.prep.stopped_title");
    v.text = v.failed ? failure_text(s) : tr(v.running ? kPhone ? "launcher.prep.running_phone" : "launcher.prep.running_text" : "launcher.prep.cancelled");
    if (v.failed) v.errors = errors_of(s);
    v.what = stage_label(s.stage);
    if (s.stage == kPrepCompile && s.platforms > 1)
        v.what += "  " + trn("launcher.prep.platform_n", {std::to_string(s.platform), std::to_string(s.platforms)});
    v.fraction = float(s.overall);
    v.time = trf("launcher.build.elapsed", clock_text(s.elapsed));
    v.lines = &g_prep_log;
    v.log_path = prepare_log_path();
    if (job_page(v)) prep_start();
}

}  // namespace launcher
