// The credits, and Report a problem.
#include "launcher.h"
#include "pages.h"
#include "rows.h"

#include <thread>
#include <atomic>
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

#include "imgui.h"

#include "diag/bug_report.h"

#include "ui/i18n.h"
#include "ui/theme.h"
#include "util/files.h"

namespace launcher {

namespace {

// ---- credits: contributors and libraries -------------------------------------------------------

// A credit as a row (setting_line): the name, what they did under it where it says; with a link, the whole row opens
// it and lights as a row does.
void credit_entry(const char* name, const char* desc, const char* url = nullptr) {
    ImGui::PushID(name);
    const float inset = S(26.67f), pitch = S(kPhone ? 62 : 53.33f), bar = S(49.33f);
    const float w = ImGui::GetContentRegionAvail().x, arrow = url && *url ? S(30) : 0, inner = w - arrow;
    ImFont* f = g_fonts.large ? g_fonts.large : g_body;
    const float nfs = f->FontSize * ImGui::GetIO().FontGlobalScale * (kPhone ? 0.63f : 1.0f), dfs = nfs * (kPhone ? 0.85f : 0.784f);  // the footer explanation's
    const float nh = measure(f, nfs, name, inner).y, dh = desc ? measure(f, dfs, desc, inner).y : 0;
    const float h = std::max(pitch, nh + dh + S(12));
    const ImVec2 at = ImGui::GetCursorScreenPos(), p(at.x - inset, at.y);  // the bar reaches past the text
    bool lit = false;
    if (arrow > 0) {
        ImGui::SetCursorScreenPos(p);
        if (nav_card("##link", ImVec2(w + 2 * inset, h))) SDL_OpenURL(url);
        hover_anim();
        lit = nx::ui::hz_nav_driving() ? nav_focused() : ImGui::IsItemHovered();  // one lit, as a row
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (lit) {
        const float top = h > pitch ? p.y + S(2) : p.y + (pitch - bar) * 0.5f;
        nx::ui::hz_focus_bar(dl, ImVec2(p.x, top), ImVec2(p.x + w + 2 * inset, h > pitch ? p.y + h - S(2) : top + bar),
                             g_scale);
    }
    const float y = std::round(p.y + (h - nh - dh) * 0.5f);
    dl->AddText(f, nfs, ImVec2(at.x, y), kInk, name, nullptr, inner);
    if (desc) dl->AddText(f, dfs, ImVec2(at.x, y + nh), kInkSoft, desc, nullptr, inner);
    if (arrow > 0) draw_icon(dl, nx::ui::kIconPlay, ImVec2(at.x + w - S(8), p.y + h * 0.5f), S(8), lit ? kInk : kInkSoft);
    ImGui::PopID();
    ImGui::SetCursorScreenPos(at);
    row_end(ImVec2(w, h + S(2)));
}

// Report a problem, as F1's About page: the logs of the game's last two runs from here, config.ini and the
// computer's model in a .zip on the desktop (bug_report.h), written on a thread: zipping a long log takes a moment.
void report_rows() {
    static std::atomic<int> state{0};  // 0 none, 1 writing, 2 written, 3 failed
    static std::mutex lock;
    static std::string path;  // the .zip (or folder) written, or the error
    text_small(tr(kPhone ? "launcher.report.desc.phone" : "launcher.report.desc"));
    space(6);
    const int s = state.load();
    if (s == 1) return text_small(tr("report.working"));
    if (button(tr("report.make"), kBlue)) {
        state = 1;
        std::thread([] {
            std::string error, written = nx::write_bug_report(error);
            std::lock_guard lk(lock);
            path = written.empty() ? error : written;
            state = written.empty() ? 3 : 2;
        }).detach();
    }
    std::string shown;
    {
        std::lock_guard lk(lock);
        shown = path;
    }
    if (s == 3) text_small(trf("report.failed", shown).c_str(), kDanger);
    if (s != 2) return;
    text_small(trf("report.done", shown).c_str());
    if (!kPhone) {
        if (button(tr("report.show"), kWhite)) {
            const auto dir = nx::u8_path(shown).parent_path().u8string();
            open_folder(std::string(dir.begin(), dir.end()));
        }
        ImGui::SameLine();
    }
    if (button(tr("report.github"), kWhite)) SDL_OpenURL("https://github.com/ProjectHorizons/Horizons/issues/new");
}

}  // namespace

void page_credits() {
    settings_title("launcher.credits");
    // The people: their GitHub names; only the creators and Project Dodo's say what they are
    credit_entry("SirOMGitsYOU", tr("launcher.credits.contrib.siromgitsyou"), "https://github.com/SirOMGitsYOU");
    credit_entry("Rafacasari", tr("launcher.credits.contrib.rafacasari"), "https://github.com/Rafacasari");
    credit_entry("Nycolazs", tr("launcher.credits.contrib.nycolazs"), "https://github.com/Nycolazs");
    credit_entry("erickgodev", nullptr, "https://github.com/erickgodev");
    credit_entry("vzeol", nullptr, "https://github.com/vzeol");
    credit_entry("YaBoi69er", nullptr, "https://github.com/YaBoi69er");
    credit_entry("RonyNjr", nullptr, "https://github.com/RonyNjr");
    credit_entry("cashcon57", nullptr, "https://github.com/cashcon57");

    // What the packages link or carry, on any system; docs/CREDITS.md has what the project learned from
    section_line(tr("launcher.credits.libraries"));
    space(4);
    credit_entry("AMD FidelityFX", nullptr, "https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK");
    credit_entry("Capstone", nullptr, "https://www.capstone-engine.org");
    credit_entry("Dear ImGui", nullptr, "https://github.com/ocornut/imgui");
    credit_entry("ENet", nullptr, "https://github.com/lsalzman/enet");
    credit_entry("libadrenotools", nullptr, "https://github.com/bylaws/libadrenotools");
    credit_entry("libvorbis", nullptr, "https://xiph.org/vorbis");
    credit_entry("libvpx", nullptr, "https://chromium.googlesource.com/webm/libvpx");
    credit_entry("Luau", nullptr, "https://github.com/luau-lang/luau");
    credit_entry("Mbed TLS", nullptr, "https://github.com/Mbed-TLS/mbedtls");
    credit_entry("Mesa", nullptr, "https://mesa3d.org");
    credit_entry("MoltenVK", nullptr, "https://github.com/KhronosGroup/MoltenVK");
    credit_entry("NVIDIA DLSS", nullptr, "https://github.com/NVIDIA/DLSS");
    credit_entry("Ryubing", nullptr, "https://codeberg.org/Software_arch/Ryubing");
    credit_entry("SDL", nullptr, "https://github.com/libsdl-org/SDL");
    credit_entry("SPIRV-Cross", nullptr, "https://github.com/KhronosGroup/SPIRV-Cross");
    credit_entry("Vulkan Loader", nullptr, "https://github.com/KhronosGroup/Vulkan-Loader");
    credit_entry("zlib", nullptr, "https://zlib.net");
    credit_entry("Zstandard", nullptr, "https://github.com/facebook/zstd");
}

void page_report() {
    page_title(tr("report.title"));
    report_rows();
}

}  // namespace launcher
