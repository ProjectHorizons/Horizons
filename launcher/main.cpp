// The launcher's window and frame loop (launcher.h): SDL3 + Dear ImGui with the SDL_Renderer backend.
//
// The look is the settings screen's (ui/theme.h), laid out in design pixels for 1280x720 times the window's scale.
// On high-density displays the fonts are rasterized at the real pixel size and drawn scaled down, so text stays
// sharp. The loop sleeps in SDL_WaitEventTimeout while nothing happens.
//
// Tests: NX_LAUNCHER_SIZE=WxH (window size), NX_LAUNCHER_LANG=<code>, NX_LAUNCHER_PAGE=<page> (pages.cpp),
// NX_LAUNCHER_SHOT=<file.bmp> (saves the window after NX_LAUNCHER_SHOT_AFTER seconds, default 1, and exits),
// NX_LAUNCHER_MOUSE=x,y (the pointer held there, window pixels), NX_LAUNCHER_KEYS=<ImGui key names, a space between>,
// NX_LAUNCHER_INI=<file> (another launcher.ini), NX_LAUNCHER_SCRIPT=<script> (runs in place of setup_acnh.py),
// NX_LAUNCHER_SCROLL=<0..1> (the page scrolled that far),
// NX_LAUNCHER_PAGE=prepare|preparing with NX_LAUNCHER_PREPARE_IN / _DLC / _OUT (the
// picks; "preparing" starts at once), NX_LAUNCHER_PICK=<path> (the answer of every file dialog;
// NX_LAUNCHER_PAGE=choose: chosen as the game folder), NX_LAUNCHER_ZIG and NX_LAUNCHER_SHADER_TOOL (the tools), NX_PREPARE_SKIP_RECOMP=1
// (prepare.h: no recompile, synthetic modules).
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "imgui.h"
#include "backends/imgui_impl_sdl3.h"
#include "backends/imgui_impl_sdlrenderer3.h"

#include "util/brand.h"
#include "net/discord_join.h"
#include "discord_url.h"
#include "launcher.h"
#include "prepare_job.h"
#include "touch.h"
#if defined(__ANDROID__)
#include "android.h"
#endif
#include "ui/i18n.h"
#include "ui/theme.h"

#include "Fredoka-600.inc"  // launcher.cmake: assets/fonts compiled in
#include "Nunito-700.inc"
#include "Lucide-launcher.inc"

using namespace launcher;

// NX_LAUNCHER_KEYS: a key every 12 frames.
static void test_keys(ImGuiIO& io) {
    static const char* next = std::getenv("NX_LAUNCHER_KEYS");
    static int frame = 0;
    static ImGuiKey down = ImGuiKey_None;
    if (!next || ++frame % 6) return;
    if (down != ImGuiKey_None) return io.AddKeyEvent(std::exchange(down, ImGuiKey_None), false);
    const std::string name(next, std::strcspn(next, " "));
    next += name.size() + (next[name.size()] == ' ');
    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; k++)
        if (name == ImGui::GetKeyName(ImGuiKey(k))) io.AddKeyEvent(down = ImGuiKey(k), true);
}

#if defined(__ANDROID__)
struct AndroidRun {  // whichever way main ends
    AndroidRun() { android_start(); }
    ~AndroidRun() { android_end(); }
};
#endif

int main(int argc, char** argv) {
#if defined(__ANDROID__)
    AndroidRun android;
#endif
    launcher::update_cleanup();  // the files the last update renamed aside, now that they no longer run
    bool discord_join = false;
    for (int i = 1; i < argc; i++) discord_join |= std::strcmp(argv[i], "--discord-join") == 0;
    SDL_SetAppMetadata(NX_PRODUCT_NAME, NX_VERSION_STRING, "io.github.projecthorizons");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    // ImGui's SDL backend discovers and polls gamepads once this subsystem is available.
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        std::fprintf(stderr, "SDL gamepad: %s\n", SDL_GetError());
    settings().load(launcher_ini_path());
    const char* lang_env = std::getenv("NX_LAUNCHER_LANG");
    nx::ui::ui_set_language(lang_env ? lang_env : settings().get("launcher.language", "auto"));

    const char* shot = std::getenv("NX_LAUNCHER_SHOT");
    double shot_after = std::getenv("NX_LAUNCHER_SHOT_AFTER") ? std::atof(std::getenv("NX_LAUNCHER_SHOT_AFTER")) : 1.0;
    int w = 1180, h = 760;
    if (const char* s = std::getenv("NX_LAUNCHER_SIZE")) {
        std::sscanf(s, "%dx%d", &w, &h);
    } else if (const SDL_DisplayMode* m = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay())) {
        // Most of a small screen, never more than the design size on a big one.
        float fit = std::min(1.0f, std::min(m->w * 0.85f / w, m->h * 0.85f / h));
        w = int(w * fit), h = int(h * fit);
    }
    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (shot ? SDL_WINDOW_HIDDEN : 0);
    SDL_Window* window = SDL_CreateWindow(NX_PRODUCT_NAME, w, h, flags);
    if (!window) {
        std::fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        return 1;
    }
    nx::plat::set_window_icon(window);
    SDL_SetWindowMinimumSize(window, 360, 480);
    if (settings().get("launcher.fullscreen", "0") == "1" && !SDL_SetWindowFullscreen(window, true))
        std::fprintf(stderr, "SDL fullscreen: %s\n", SDL_GetError());
    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) {
        std::fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetRenderVSync(renderer, 1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;  // launcher.ini keeps what matters
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.ConfigNavMoveSetMousePos = false;
    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);
    register_discord_url(nx::discord::kClientId);
    pages_init(window, discord_join);
    nx::ui::theme_set_embedded_fonts(kNunito_700, int(sizeof kNunito_700), kFredoka_600, int(sizeof kFredoka_600));
    nx::ui::theme_set_embedded_icons(kLucide_launcher, int(sizeof kLucide_launcher));

    float font_scale = 0;
    std::string font_lang;
    nx::ui::ThemeFonts fonts;
    const auto t0 = std::chrono::steady_clock::now();
    bool run = true;
#if defined(__ANDROID__)
    int frames = 0;
#endif
    int settle = 0;  // frames still drawn at full rate after an event (hover, popups opening)
    while (run) {
        SDL_Event e;
        if (SDL_WaitEventTimeout(&e, pages_busy() || shot || settle > 0 ||
                                         (io.BackendFlags & ImGuiBackendFlags_HasGamepad) ? 16 : 250)) {
            settle = 8;
            do {
                if ((e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP) && e.key.key == SDLK_AC_BACK)
                    e.key.key = SDLK_ESCAPE, e.key.scancode = SDL_SCANCODE_ESCAPE;  // the phone's Back
#if defined(__ANDROID__)
                // Left and back within one long frame (the first, with the fonts), SDL keeps drawing on the surface the
                // window had before, now gone, and sends no other event of it: the new one is bound.
                if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED)
                    if (SDL_GLContext gl = SDL_GL_GetCurrentContext())
                        SDL_GL_MakeCurrent(window, nullptr), SDL_GL_MakeCurrent(window, gl);
#endif
                ImGui_ImplSDL3_ProcessEvent(&e);
                if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) pages_close_requested();
                if (e.type == SDL_EVENT_DROP_FILE && e.drop.data) pages_drop(e.drop.data);
                if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) pages_key(int(e.key.scancode));
            } while (SDL_PollEvent(&e));
        } else if (settle > 0) {
            settle--;
        }
        if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
            run = !pages_closing();  // closed while hidden: nothing is drawn to end it
            continue;
        }
        int ww = 0, wh = 0;
        SDL_GetWindowSize(window, &ww, &wh);
        float density = std::max(1.0f, SDL_GetWindowPixelDensity(window));
        // A phone held upright is 480 design px across, and as many high when held sideways.
        float scale = (kPhone ? float(std::min(ww, wh)) / 480.0f : nx::ui::theme_scale(float(ww), float(wh))) * pages_user_scale();
        const float text = kPhone ? 1.18f : 1.0f;
        if (std::fabs(scale * density - font_scale) > 0.04f || font_lang != nx::ui::ui_language()) {
            ImGui_ImplSDLRenderer3_DestroyFontsTexture();  // recreated by the next NewFrame
            fonts = nx::ui::theme_build_fonts(scale * density, "");
            io.FontGlobalScale = text / density;
            nx::ui::theme_apply_style(scale);
            if (kPhone) ImGui::GetStyle().ScrollbarSize = 7 * scale;
            font_scale = scale * density, font_lang = nx::ui::ui_language();
        }
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        if (static const char* m = std::getenv("NX_LAUNCHER_MOUSE"); m && std::strchr(m, ','))  // tests: the pointer there
            io.AddMousePosEvent(float(std::atof(m)), float(std::atof(std::strchr(m, ',') + 1)));
        test_keys(io);
        ImGui::NewFrame();
        ImGui::PushFont(fonts.body);
        run = pages_draw(scale, fonts);
        ImGui::PopFont();
        ImGui::Render();
        if (kPhone && ImGui::IsMouseReleased(0)) io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);  // a finger lifted is nowhere
        SDL_SetRenderScale(renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
        const ImVec4 page = ImGui::ColorConvertU32ToFloat4(nx::ui::kHzPage);
        SDL_SetRenderDrawColorFloat(renderer, page.x, page.y, page.z, 1);  // under the card, which covers the window
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        if (shot && std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() > shot_after) {
            if (SDL_Surface* s = SDL_RenderReadPixels(renderer, nullptr)) {
                if (!SDL_SaveBMP(s, shot)) std::fprintf(stderr, "SDL_SaveBMP: %s\n", SDL_GetError());
                SDL_DestroySurface(s);
            }
            run = false;
        }
        SDL_RenderPresent(renderer);
#if defined(__ANDROID__)
        if (frames++ == 1) android_first_frame();
#endif
    }

    setup_cancel();      // never leave the setup running without its window
    prepare_shutdown();  // nor the preparation: stopped, its files left as they are for the next run
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
