#include "nvn_ultrawide.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "config.h"
#include "nvn.h"
#include "nvn_pipeline.h"
#include "nvn_vk.h"
#include <nx/module.h>
#include <nx/runtime.h>

#include "acnh_types.h"
#include "kernel.h"
#include "mods.h"
#include "platform.h"

namespace nx::nvn {

namespace {

constexpr double k169 = 16.0 / 9.0;

struct Scale {
    float s = 1, k = 1;
    float r = 1;  // the 3D scene's share when temporal AA upscales
    bool operator==(const Scale&) const = default;
};
std::mutex g_scale_lock;
Scale g_wanted, g_current;                // under g_scale_lock; g_current written by uw_apply (GPU lock)
uint32_t g_wanted_gen = 0;                // under g_scale_lock
std::map<uint32_t, Scale> g_history;      // wanted generation -> its scale, until applied (under g_scale_lock)
std::atomic<uint32_t> g_allowed{1};       // the newest wanted generation the submit being replayed may apply
std::atomic<uint32_t> g_gen{0};           // the generation of g_current
std::atomic<float> g_k{1.0f}, g_s{1.0f};  // g_current, read without the lock (draws)
std::atomic<float> g_r{1.0f};
std::atomic<float> g_wanted_k{1.0f};      // g_wanted.k: the frames the game records from now on
std::atomic<uint32_t> g_display_rows{0};  // the screen's rows when the scale was taken (0: unknown)

bool env_is(const char* name, char value) {
    const char* e = std::getenv(name);
    return e && e[0] == value;
}

float f32_of(uint32_t u) { return std::bit_cast<float>(u); }
uint32_t bits_of(float f) { return std::bit_cast<uint32_t>(f); }

// The environment (scripts, presets) wins over config.ini, which the settings screen changes while the game runs.
std::string setting(const char* env, const char* key, const char* fallback) {
    if (const char* e = config_env_override(env)) return e;
    return config_get(key, fallback);
}

// Never more rows than the screen has (NX_UW_CAP=0: no cap).
bool row_cap() {
    static const bool cap = !env_is("NX_UW_CAP", '0');
    return cap;
}

// The window's size. NX_WINDOW_SCRIPT=<present>:<w>x<h>,... (headless runs) or a window_size file holding "<w>x<h>"
// in the data folder (checked once a second) stand in for it.
void window_px(uint64_t present, uint32_t& w, uint32_t& h) {
    plat::window_size(w, h);
    static uint32_t live_w = 0, live_h = 0;
    static uint64_t next_live = 0;
    if (uint64_t now = plat::monotonic_ns(); now >= next_live && plat::live_files()) {
        next_live = now + 1'000'000'000;
        unsigned lw = 0, lh = 0;
        if (FILE* f = plat::fopen_utf8(plat::data_root() + "/window_size", "rb")) {
            if (std::fscanf(f, "%ux%u", &lw, &lh) != 2) lw = lh = 0;
            std::fclose(f);
        }
        if (lw != live_w || lh != live_h) log("nvn: window size file: %ux%u", lw, lh);
        live_w = lw, live_h = lh;
    }
    if (live_w && live_h) w = live_w, h = live_h;
    static const char* e = std::getenv("NX_WINDOW_SCRIPT");
    for (const char* p = e; p && *p;) {
        unsigned long long at = 0;
        unsigned sw = 0, sh = 0;
        int used = 0;
        if (std::sscanf(p, "%llu:%ux%u%n", &at, &sw, &sh, &used) < 3) break;
        if (present >= at) w = sw, h = sh;
        p += used;
        if (*p == ',') p++;
    }
    if (!w || !h) {  // no window yet (the first targets are made before it shows): its configured size
        unsigned rw = 1280, rh = 720;
        std::string r = setting("NX_RESOLUTION", "video.window", "");
        std::sscanf(r.c_str(), "%ux%u", &rw, &rh);
        w = rw, h = rh;
    }
}

Scale wanted(uint64_t present) {
    uint32_t ww = 0, wh = 0;
    plat::screen_size(ww, wh);  // the display's own rows (Android's window size is the render-scaled one)
    g_display_rows.store(ww && wh ? std::min(ww, wh) : 0, std::memory_order_relaxed);
    window_px(present, ww, wh);
    // video.aspect / NX_ULTRAWIDE: "16:9" (the game's), "auto" / "window" / "1" (the window's), "21:9", "2560x1080", ...
    std::string a = setting("NX_ULTRAWIDE", "video.aspect", plat::kDefaultAspect);
    double aspect = k169, n = 0, d = 0;
    if (a == "auto" || a == "window" || a == "1")
        aspect = double(ww) / double(wh);
    else if ((std::sscanf(a.c_str(), "%lf:%lf", &n, &d) == 2 || std::sscanf(a.c_str(), "%lfx%lf", &n, &d) == 2) && n > 0 && d > 0)
        aspect = n / d;
    double k = std::clamp(aspect / k169, 0.5, 3.0);
    if (std::fabs(k - 1.0) < 0.02) k = 1.0;
    k = std::round(k * 256.0) / 256.0;  // a few distinct values: each makes its own UI pipelines
    // video.resolution / NX_RENDER_HEIGHT: "native", "auto" (what this GPU keeps at 30 fps), "window" (the rows the
    // picture takes in the window) or the 16:9 part's rows.
    const double native = config_is_handheld() ? 720.0 : 1080.0;
    std::string r = setting("NX_RENDER_HEIGHT", "video.resolution", plat::kDefaultResolution);
    double s = 1.0;
    if (r == "auto") {
        s = std::round(1080.0 * plat::default_render_scale()) / native;
    } else if (r == "window") {
        double rows = std::min(double(wh), double(ww) / (k169 * k));
        s = rows / (native * std::max(1.0, 1.0 / k));
    } else if (int rows = std::atoi(r.c_str()); rows > 0) {
        s = rows / native;
    }
    s *= plat::dynamic_render_scale();  // fewer rows while the GPU cannot keep up
    s = std::clamp(s, 0.25, 2.0);
    // Capped in the scale itself, which the shaders reading targets by pixel position use too: capping the targets
    // alone would zoom the 3D picture into its top left corner.
    if (const uint32_t rows = g_display_rows.load(std::memory_order_relaxed); row_cap() && rows >= 240)
        s = std::min(s, double(rows) / (native * std::max(1.0, 1.0 / k)));
    // Supersampling after the cap, which is what it goes past.
    std::string aa = setting("NX_AA", "video.antialiasing", "off");
    if (aa == "ssaa15") s *= 1.5;
    else if (aa == "ssaa2") s *= 2.0;
    s = std::min(s, 3.0);
    s = std::round(s * native) / native;
    return {float(s), float(k), temporal_wanted_ratio()};
}

}  // namespace

float uw_factor() { return g_k.load(std::memory_order_relaxed); }
float uw_render_ratio() { return g_r.load(std::memory_order_relaxed); }
float uw_resolution() { return g_s.load(std::memory_order_relaxed); }
uint32_t uw_generation() { return g_gen.load(std::memory_order_acquire); }
bool uw_scaling() {
    return g_k.load(std::memory_order_relaxed) != 1.0f || g_s.load(std::memory_order_relaxed) != 1.0f ||
           g_r.load(std::memory_order_relaxed) != 1.0f;
}

namespace {
// The scale the first targets are made with (they are made before the first present).
void init_scale() {
    static std::once_flag once;
    std::call_once(once, [] {
        Scale w = wanted(0);
        std::lock_guard lk(g_scale_lock);
        g_wanted = g_current = w;
        g_wanted_gen = 1;
        g_k = g_wanted_k = w.k, g_s = w.s, g_r = w.r;
        g_gen = 1;
        log("nvn: screen scale: resolution x%.3f, aspect x%.4f, 3D scene x%.3f", double(w.s), double(w.k), double(w.r));
    });
}
}  // namespace

void uw_update(uint64_t present) {
    init_scale();
    // A new size is taken once it has held for a quarter of a second: dragging a window's edge makes one change.
    static Scale last;
    static uint64_t since = 0;
    static uint64_t next_check = 0;
    uint64_t now = plat::monotonic_ns();
    if (now < next_check) return;
    next_check = now + 50'000'000;
    Scale w = wanted(present);
    if (w != last) {
        last = w, since = now;
        return;
    }
    if (now - since < 250'000'000) return;
    std::lock_guard lk(g_scale_lock);
    if (w == g_wanted) return;
    g_wanted = w;
    g_history[++g_wanted_gen] = w;
    g_wanted_k = w.k;
}

uint32_t uw_wanted_generation() {
    init_scale();
    std::lock_guard lk(g_scale_lock);
    return g_wanted_gen;
}
void uw_allow(uint32_t wanted_gen) { g_allowed.store(wanted_gen, std::memory_order_release); }

void uw_apply() {
    init_scale();
    static uint32_t applied = 1;
    const uint32_t allowed = g_allowed.load(std::memory_order_acquire);
    std::lock_guard lk(g_scale_lock);
    if (allowed <= applied) return;
    auto it = g_history.find(allowed);
    if (it == g_history.end()) return;
    const Scale next = it->second;
    g_history.erase(g_history.begin(), std::next(it));
    applied = allowed;
    if (next == g_current) return;
    log("nvn: screen scale: resolution x%.3f -> x%.3f, aspect x%.4f -> x%.4f, 3D scene x%.3f -> x%.3f (screen targets "
        "made again)", double(g_current.s), double(next.s), double(g_current.k), double(next.k), double(g_current.r),
        double(next.r));
    g_current = next;
    g_k = g_current.k, g_s = g_current.s, g_r = g_current.r;
    g_gen.fetch_add(1, std::memory_order_acq_rel);
}

bool uw_widen_texture(Texture& t) {
    // Render targets, window textures and the scene colour, 2D or 2D arrays; not packaged assets (flags 4).
    static const bool off = env_is("NX_SCREEN_SCALE", '0');
    if (off || (t.target != 1 && t.target != 4) || (t.flags & 4) || t.width < 16 || t.height < 9) return false;
    // A pitch-linear one smaller than the screen is a picture the CPU reads or writes at the game's size (Happy Home
    // Paradise's photos); the screen-sized one (the camera's photo) is scaled for the album.
    if (t.stride && t.width != 1920 && t.width != 1280) return false;
    double r = double(t.width) / double(t.height);
    if (std::fabs(r - k169) / k169 > 0.03) return false;
    // The 1920x1080 and 1280x720 chains halved down to the bloom's, not a UI layer that happens to be about 16:9.
    bool chain = false;
    for (uint32_t w : {1920u, 1280u})
        for (uint32_t n = 0; n < 8; n++) chain |= t.width == w >> n;
    if (!chain) return false;
    init_scale();
    static std::set<std::string> seen;
    static std::mutex seen_lock;
    char key[64];
    std::snprintf(key, sizeof key, "%ux%u f%x fmt%x", t.width, t.height, t.flags, t.format);
    if (std::lock_guard lk(seen_lock); seen.insert(key).second) log("nvn: screen target %s", key);
    t.uw = true;
    t.base_w = t.width, t.base_h = t.height;
    uw_resize(t);
    return true;
}

// A target at the picture's size when the scene is upscaled: the window textures and the tonemap's.
bool uw_picture_target(const Texture& t) {
    return (t.flags & 1) || (t.format == 0x3d && (t.flags & 8) && (t.base_w == 1920 || t.base_w == 1280));
}

Shadows shadows_quality() {
    // The config generation and the quality in one word: a refresh racing another never keeps a stale pair.
    static std::atomic<uint64_t> cached{~0ull};
    const uint64_t now = config_generation() & (~0ull >> 2);
    uint64_t c = cached.load(std::memory_order_relaxed);
    if (c == ~0ull || c >> 2 != now) {
        const char* e = config_env_override("NX_SHADOWS");
        std::string v = e ? e : config_get("video.shadows", "on");
        for (char& ch : v) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        const Shadows q = v == "low" ? Shadows::Low
                          : v == "0" || v == "off" || v == "false" || v == "no" ? Shadows::Off
                                                                               : Shadows::On;
        c = now << 2 | uint64_t(q);
        cached.store(c, std::memory_order_relaxed);
    }
    return Shadows(c & 3);
}

namespace {
std::mutex g_shadow_lock;
// Square depth targets drawn with colour targets, by the game's size and format (the structs over one storage differ
// in their flags): not shadow maps, from then on neither skipped nor halved (under the lock).
std::set<std::string> g_not_shadow;
std::string shadow_shape(const Texture& t) {
    char key[48];
    std::snprintf(key, sizeof key, "%ux%u fmt%x", t.uw ? t.base_w : t.width, t.uw ? t.base_h : t.height, t.format);
    return key;
}
// A shadow map's shape: a square depth render target of 1024 texels or more, not a screen target.
bool square_depth(const Texture& t) {
    const uint32_t w = t.uw ? t.base_w : t.width, h = t.uw ? t.base_h : t.height;
    return (!t.uw || t.shadow) && (t.target == 1 || t.target == 4) && (format_aspect(t.format) & 1) && w == h &&
           w >= 1024 && !t.stride && t.samples <= 1;
}
bool not_shadow(const Texture& t) {
    std::lock_guard lk(g_shadow_lock);
    return g_not_shadow.count(shadow_shape(t)) != 0;
}
}  // namespace

bool uw_shadow_map(const Texture& t) { return t.shadow || (square_depth(t) && !not_shadow(t)); }

void uw_shadow_not_a_map(const Texture& t) {
    if (!square_depth(t)) return;
    const std::string key = shadow_shape(t);
    if (std::lock_guard lk(g_shadow_lock); g_not_shadow.insert(key).second)
        log("nvn: depth target %s is drawn with colour targets: not a shadow map (never skipped nor halved)", key.c_str());
}

void uw_shadow_full_size(Texture& t) {
    t.shadow = false;
    keep_game_size(t);
}

bool uw_shadow_texture(Texture& t) {
    if (t.uw || shadows_quality() != Shadows::Low || !square_depth(t) || not_shadow(t)) return false;
    static std::set<std::string> seen;
    if (std::lock_guard lk(g_shadow_lock); seen.insert(shadow_shape(t)).second)
        log("nvn: shadow map %s t%u f%x drawn at half size", shadow_shape(t).c_str(), t.target, t.flags);
    init_scale();
    t.uw = t.shadow = true;
    t.base_w = t.width, t.base_h = t.height;
    uw_resize(t);
    return true;
}

void uw_resize(Texture& t) {
    if (!t.uw) return;
    if (t.shadow) {  // half the game's size whatever the screen scale
        t.width = std::max(1u, t.base_w / 2), t.height = std::max(1u, t.base_h / 2);
        t.uw_gen = g_gen.load();
        return;
    }
    Scale c;
    uint32_t gen;
    {
        std::lock_guard lk(g_scale_lock);
        c = g_current, gen = g_gen.load();
    }
    double sx = double(c.s) * std::max(1.0, double(c.k)), sy = double(c.s) * std::max(1.0, 1.0 / double(c.k));
    // The scene's targets are capped by the scale itself (wanted()). Only targets taller than the scene (handheld
    // mode's 1080-row window textures over a 720-row scene) are capped here: the present crops them by their own scale.
    // The mode is asked last: it reads the environment and the settings, too slow for each target.
    if (const uint32_t rows = g_display_rows.load(std::memory_order_relaxed);
        row_cap() && rows >= 240 && t.base_h > 720 && t.base_h * sy > rows &&
        (t.base_h > 1080 || config_is_handheld())) {
        const double f = double(rows) / (double(t.base_h) * sy);
        sx *= f, sy *= f;
    }
    if (c.r < 1.0f && !uw_picture_target(t)) sx *= c.r, sy *= c.r;  // upscaled: the 3D scene's targets smaller
    t.width = std::max(1u, uint32_t(std::lround(t.base_w * sx)));
    t.height = std::max(1u, uint32_t(std::lround(t.base_h * sy)));
    t.uw_gen = gen;
}

void uw_crop(const GpuImage& img, const int32_t in[4], int32_t out[4]) {
    std::memcpy(out, in, 4 * sizeof(int32_t));
    if (!img.uw || in[2] <= 0 || in[3] <= 0) return;
    int32_t x = in[0], w = in[2], y = in[1], h = in[3];
    uw_span(x, w, img.width, img.sx);
    uw_span(y, h, img.height, img.sy);
    out[0] = x, out[1] = y, out[2] = w, out[3] = h;
}

// ---- camera aspect -----------------------------------------------------------------------------------------------
// doUpdateMatrix's hook gives each sead::PerspectiveProjection the wanted aspect before its matrix is made: the same
// vertical field of view, wider (Hor+). The fields themselves are rewritten, so the game's culling agrees. The objects
// seen are kept and rewritten at each change of k, so a view the game does not update every frame follows too.
namespace {
constexpr uint64_t kProjectionVtable = 0x4a65608;
constexpr uint64_t kLayerRenderer = 0x59e9268;  // agl::lyr::Renderer::sInstance
constexpr uint64_t kMinimapCameraCalls[] = {0x376d214, 0x376d224};  // the HUD minimap's own camera: left as it is
struct Camera {
    bool skip = false;
    uint32_t aspect_set = 0, fov_set = 0;  // what was written last
    uint32_t fov_base = 0;                 // the game's own field of view
    uint32_t offset_set[2] = {};           // the offset written last (temporal AA's jitter)
    float offset_base[2] = {};             // the game's own
};
std::mutex g_cam_lock;
std::unordered_map<uint64_t, Camera> g_cams;

// A remembered object's memory can be unmapped since: read it only while it is still mapped.
bool has_vtable(uint64_t object, uint64_t size, uint64_t vtable) {
    return vm_readable(object, size) && uint64_t(as<sead::Projection>(object)->vtable) == kModuleBase + vtable;
}
bool is_projection(uint64_t object) {
    return has_vtable(object, sizeof(sead::PerspectiveProjection), kProjectionVtable);
}

// The 3D UI layer's projection (the design editor's easel), or a copy the game made of it.
bool is_ui_projection(const sead::PerspectiveProjection* p) {
    const auto* renderer = *as<agl::lyr::Renderer*>(kModuleBase + kLayerRenderer);
    if (!vm_readable(uint64_t(renderer), sizeof *renderer) || renderer->layer_capacity < 3) return false;
    if (!vm_readable(uint64_t(renderer->layers), 3 * sizeof renderer->layers[0])) return false;
    const agl::lyr::Layer* layer = renderer->layers[2];
    if (!vm_readable(uint64_t(layer), sizeof *layer) || !is_projection(uint64_t(layer->projection))) return false;
    const sead::PerspectiveProjection& ui = *layer->projection;
    return p->near_z == ui.near_z && p->far_z == ui.far_z && p->fovy == ui.fovy;
}

// One projection for the wanted k (under g_cam_lock). `dirty`: marked for sead to make the matrix again.
void rewrite(uint64_t object, Camera& c, float k, bool dirty) {
    if (c.skip) return;
    const uint32_t wide_bits = bits_of(float(k169) * k);
    auto* p = as<sead::PerspectiveProjection>(object);
    uint32_t a = bits_of(p->aspect), f = bits_of(p->fovy);
    if (std::fabs(p->aspect - float(k169)) < 0.01f) c.fov_base = f;  // the game's 16:9 view (new, or set again)
    else if (!c.aspect_set || a != c.aspect_set) return;             // an aspect of the game's own (shadows, cubes)
    else if (f != c.fov_set) c.fov_base = f;                         // the game changed the field of view
    uint32_t fov = c.fov_base;
    // The world's cameras are narrow (0.384 rad): a taller screen sees less at the sides (Hor-), as a taller field
    // would show ground the game culled. The UI's 3D screens (the map app, the NookPhone) get a taller field (Vert+),
    // or their sides would be cut off.
    const bool world = f32_of(c.fov_base) < 0.5f;
    if (k < 1.0f && !world) fov = bits_of(2.0f * std::atan(std::tan(f32_of(c.fov_base) * 0.5f) / k));
    if (a != wide_bits || f != fov) {
        float half = f32_of(fov) * 0.5f;
        p->fovy = f32_of(fov);
        p->aspect = f32_of(wide_bits);
        p->sin_half_fovy = std::sin(half);
        p->cos_half_fovy = std::cos(half);
        p->tan_half_fovy = std::tan(half);
        if (dirty) p->base.dirty = p->base.device_dirty = true;
    }
    c.aspect_set = wide_bits, c.fov_set = fov;
    // Temporal AA: the world's cameras get this frame's jitter on top of the game's offset. The game copies
    // projections it has seen jittered: an offset under a pixel's width is ours, its own is 0 then. Not the 3D UI
    // layer's, which DLSS / FSR never see.
    if (world && temporal_on() && !is_ui_projection(p)) {
        const uint32_t ox = bits_of(p->offset[0]), oy = bits_of(p->offset[1]);
        auto own = [](uint32_t b) { return std::fabs(f32_of(b)) < 0.002f ? 0.0f : f32_of(b); };
        if (ox != c.offset_set[0] || oy != c.offset_set[1]) c.offset_base[0] = own(ox), c.offset_base[1] = own(oy);
        float out[2];
        temporal_projection(object, c.offset_base[0], c.offset_base[1], out);
        c.offset_set[0] = bits_of(out[0]), c.offset_set[1] = bits_of(out[1]);
        if (ox != c.offset_set[0] || oy != c.offset_set[1]) {
            p->offset[0] = out[0];
            p->offset[1] = out[1];
            if (dirty) p->base.dirty = p->base.device_dirty = true;
        }
    }
}

bool camera_off() {
    static const bool off = env_is("NX_UW_CAMERA", '0');
    return off;
}

// sead::PerspectiveProjection::doUpdateMatrix(this, Matrix44f* dst), before its first load.
void projection_update(CPU& c) {
    const uint64_t object = c.x[0];
    if (camera_off() || !is_projection(object)) return;
    const float k = g_wanted_k.load(std::memory_order_relaxed);
    std::lock_guard lk(g_cam_lock);
    auto it = g_cams.find(object);
    if (it == g_cams.end()) {
        it = g_cams.emplace(object, Camera{}).first;
        it->second.skip = std::ranges::find(kMinimapCameraCalls, c.x[30] - kModuleBase) != std::end(kMinimapCameraCalls);
        static size_t most = 0;  // the game makes some cameras anew each frame
        if (g_cams.size() > most && (g_cams.size() & (g_cams.size() - 1)) == 0) {
            most = g_cams.size();
            log("nvn: screen scale: %zu camera projections seen", g_cams.size());
        }
    }
    rewrite(object, it->second, k, false);  // made right after this
}

// sead::Projection::project(this = x20, Vector3f* dst = x19, view_pos) once dst holds the point on screen. The game
// places 2D things over the world with it (the tool ring): temporal AA's jitter is taken back out, or they would
// shake. An offset o moves a point by -2 * o on screen.
void projection_project(CPU& c) {
    const uint64_t object = c.x[20];
    std::lock_guard lk(g_cam_lock);
    const auto it = g_cams.find(object);
    if (it == g_cams.end() || !is_projection(object)) return;
    const Camera& cam = it->second;
    const auto* p = as<sead::PerspectiveProjection>(object);
    if (bits_of(p->offset[0]) != cam.offset_set[0] || bits_of(p->offset[1]) != cam.offset_set[1]) return;  // not ours
    float* dst = as<float>(c.x[19]);
    dst[0] += 2.0f * (p->offset[0] - cam.offset_base[0]);
    dst[1] += 2.0f * (p->offset[1] - cam.offset_base[1]);
}
}  // namespace
NX_HOOK(0x37e5968, projection_update);
NX_HOOK(0x37e573c, projection_project);

// ---- depth of field: the detect pass's texel grid -----------------------------------------------------------------
// The DepthOfField draw gives the detect shader the scene colour's size, to which it snaps its UV. On a screen
// target of another size the grid misses the texel centres and the sharp foreground leaks into the blur as specks.
// Hooked where the size is stored (s0 w, s1 h, s2 1/w, s3 1/h; x27 the draw's input): the target's own size.
namespace {
void dof_detect_texel_size(CPU& c) {
    if (!vm_readable(c.x[27], sizeof(agl::DepthOfFieldInput))) return;
    const agl::TextureData* td = as<agl::DepthOfFieldInput>(c.x[27])->color;
    if (!vm_readable(uint64_t(td), sizeof(agl::TextureData))) return;
    auto* pool = get<DescriptorPool>(recorded_texture_pool());
    if (!pool) return;
    uint64_t guest = 0;
    {
        std::shared_lock lk(objects_lock());
        if (auto it = pool->textures.find(td->texture_id); it != pool->textures.end()) guest = it->second;
    }
    const Texture* t = guest ? get<Texture>(guest) : nullptr;
    if (!t || !t->uw || c.v[0].f32[0] != float(t->base_w) || c.v[1].f32[0] != float(t->base_h)) return;
    const float w = float(t->width), h = float(t->height);
    c.v[0].f32[0] = w, c.v[1].f32[0] = h, c.v[2].f32[0] = 1.0f / w, c.v[3].f32[0] = 1.0f / h;
}
}  // namespace
NX_HOOK(0x38365a8, dof_detect_texel_size);

// ---- UI projection -------------------------------------------------------------------------------------------------
// NX_UW_ORTHO=1: the 16:9 sead::OrthoProjections widened at the source instead of the UI squeeze (nvn_draw.cpp). Off:
// it leaves ghosts of the 3D scene in the Nook Inc. scenes at 21:9.
namespace {
constexpr uint64_t kOrthoVtable = 0x4a65688;
struct Ortho {
    uint32_t set[4] = {};  // top, bottom, left, right written last
    float base[4] = {};    // the game's own
    bool screen = false;   // 16:9: ours to widen
};
std::unordered_map<uint64_t, Ortho> g_orthos;  // under g_cam_lock

bool is_ortho(uint64_t object) { return has_vtable(object, sizeof(sead::OrthoProjection), kOrthoVtable); }

// One ortho projection for the wanted k (under g_cam_lock).
void rewrite_ortho(uint64_t object, Ortho& o, float k, bool dirty) {
    auto* p = as<sead::OrthoProjection>(object);
    float* w = p->bounds;
    uint32_t cur[4] = {bits_of(w[0]), bits_of(w[1]), bits_of(w[2]), bits_of(w[3])};
    if (std::memcmp(cur, o.set, sizeof cur) != 0) {  // new, or set again by the game
        for (int i = 0; i < 4; i++) o.base[i] = f32_of(cur[i]);
        const float wd = std::fabs(o.base[3] - o.base[2]), ht = std::fabs(o.base[0] - o.base[1]);
        o.screen = ht > 1e-6f && std::fabs(wd / ht - 16.0f / 9.0f) < 0.02f;
    }
    if (!o.screen) {
        std::memcpy(o.set, cur, sizeof cur);
        return;
    }
    const float kx = std::max(1.0f, k), ky = std::max(1.0f, 1.0f / k);
    const float cy = (o.base[0] + o.base[1]) * 0.5f, cx = (o.base[2] + o.base[3]) * 0.5f;
    const float v[4] = {cy + (o.base[0] - cy) * ky, cy + (o.base[1] - cy) * ky, cx + (o.base[2] - cx) * kx,
                        cx + (o.base[3] - cx) * kx};
    bool changed = false;
    for (int i = 0; i < 4; i++) {
        const uint32_t b = bits_of(v[i]);
        changed |= b != cur[i];
        w[i] = f32_of(b), o.set[i] = b;
    }
    if (changed && dirty) p->base.dirty = p->base.device_dirty = true;
}

bool ortho_off() {
    static const bool off = !env_is("NX_UW_ORTHO", '1');
    return off;
}

// sead::OrthoProjection::doUpdateMatrix(this, Matrix44f* dst), before its first load.
void ortho_update(CPU& c) {
    const uint64_t object = c.x[0];
    if (ortho_off() || !is_ortho(object)) return;
    const float k = g_wanted_k.load(std::memory_order_relaxed);
    std::lock_guard lk(g_cam_lock);
    rewrite_ortho(object, g_orthos[object], k, false);  // made right after this
}
}  // namespace
NX_HOOK(0x37e5b6c, ortho_update);

bool uw_ortho_on() { return !ortho_off(); }

void uw_cameras(uint64_t present) {
    uw_update(present);
    static float last_k = 1.0f;
    const float k = g_wanted_k.load(std::memory_order_relaxed);  // the frames the game records from now on
    const bool jitter = temporal_present(present) && !camera_off();  // a new jitter: the world's cameras made again
    if (k == last_k && !jitter) return;  // the hooks keep every projection the game updates in step
    std::lock_guard lk(g_cam_lock);
    auto refresh = [k](auto& objects, bool (*valid)(uint64_t), auto rewrite_one) {
        for (auto it = objects.begin(); it != objects.end();)
            if (!valid(it->first)) it = objects.erase(it);  // freed or reused memory
            else rewrite_one(it->first, it->second, k, true), ++it;
    };
    if (k != last_k && !ortho_off()) refresh(g_orthos, is_ortho, rewrite_ortho);
    last_k = k;
    if (!camera_off()) refresh(g_cams, is_projection, rewrite);
}

// ---- UI layouts ----------------------------------------------------------------------------------------------------
// The UI is squeezed into the 16:9 middle of a wider target (nvn_draw.cpp). Pane::Calculate's hook also widens each
// screen layout's root to the target, moves what sits at its edges out to the target's, and scales what covers it
// (backgrounds, wipes) to cover the target. Values the game or an animation sets again are followed.
namespace {
using nn::ui2d::Pane;
constexpr uint64_t kPictureVtable = 0x474d418, kWindowVtable = 0x474de58, kPartsVtable = 0x474d310;
constexpr uint64_t kNullVtable = 0x474d1f8, kGameNullVtable = 0x4a85590, kGamePictureVtable = 0x4a87220;
constexpr uint64_t kAlignVtable = 0x4a860d8;

struct AlignPane {  // lays its children out in a row again while `dirty`: centred, or from its left or right edge
    uint8_t head[0xdc];
    uint8_t mode;
    uint8_t dirty;
};
static_assert(offsetof(AlignPane, dirty) == 0xdd);

struct PaneFix {
    uint32_t set[2] = {};   // the size or scale written last
    float base[2] = {};     // the game's own
    uint32_t tset[2] = {};  // the translate written last
    float tbase[2] = {};    // the game's own
    float applied[2] = {1.0f, 1.0f};  // the scale written last, in the global matrix of the next Calculate
};
std::mutex g_pane_lock;
std::unordered_map<uint64_t, PaneFix> g_panes;

// A pair of the pane's floats: a value the game set again (not the one written last) becomes the base, each on its
// own (an animation may set one). With `want`, written as base * want (or base + want).
void follow(Pane* p, float* v, uint32_t set[2], float base[2], const float* want, bool add = false) {
    for (int i = 0; i < 2; i++)
        if (bits_of(v[i]) != set[i]) base[i] = v[i];
    if (!want) return;
    bool changed = false;
    for (int i = 0; i < 2; i++) {
        const uint32_t b = bits_of(add ? base[i] + want[i] : base[i] * want[i]);
        changed |= b != bits_of(v[i]);
        v[i] = f32_of(b), set[i] = b;
    }
    if (changed) p->flags |= 0x10;  // the global matrix made again, as SetTranslate / SetScale / SetSize do
}

bool named(const Pane* p, const char* name) { return p && std::strncmp(p->name, name, 24) == 0; }
bool prefixed(const Pane* p, const char* prefix) { return p && std::strncmp(p->name, prefix, std::strlen(prefix)) == 0; }
std::string name_of(const Pane* p) { return {p->name, strnlen(p->name, 24)}; }

// The first child for which `f` is true (at most 64 looked at: a broken list never loops).
template <class F>
const Pane* find_child(const Pane* p, F&& f) {
    if (!p) return nullptr;
    const nn::util::IntrusiveListNode* head = &p->children;
    int n = 0;
    for (const auto* node = head->next; node && node != head && n < 64; node = node->next, n++)
        if (const auto* c = reinterpret_cast<const Pane*>(uintptr_t(node) - offsetof(Pane, link)); f(c)) return c;
    return nullptr;
}
const Pane* child(const Pane* p, const char* name) {
    return find_child(p, [&](const Pane* c) { return named(c, name); });
}

// NX_UW_LAYOUT_TRACE: what is done to a pane, once per kind.
bool traced(const char* kind, const Pane* p) {
    static const bool on = std::getenv("NX_UW_LAYOUT_TRACE") != nullptr;
    if (!on) return false;
    static std::mutex lock;
    static std::set<std::pair<const char*, const Pane*>> seen;
    std::lock_guard lk(lock);
    return seen.emplace(kind, p).second;
}
void trace_tree(const Pane* p, int depth) {
    log("uwtree %*s%-24s vt +%llx base %02x flags %02x pos %.0f,%.0f size %.0fx%.0f scale %.2f,%.2f global %.0f,%.0f "
        "x%.2f,%.2f", depth * 2, "", name_of(p).c_str(), (unsigned long long)(uint64_t(p->vtable) - kModuleBase),
        p->base_position, p->flags, double(p->translate[0]), double(p->translate[1]), double(p->size[0]),
        double(p->size[1]), double(p->scale[0]), double(p->scale[1]), double(p->global_matrix[0][3]),
        double(p->global_matrix[1][3]), double(p->global_matrix[0][0]), double(p->global_matrix[1][1]));
    if (depth < 4) find_child(p, [&](const Pane* c) { return trace_tree(c, depth + 1), false; });
}

// The fixes above a pane (under g_pane_lock).
struct Above {
    const PaneFix* root = nullptr;  // its screen layout's root, widened
    bool moved = false;             // a pane between them moved
    bool fixed = false;             // a pane between them moved or scaled
};
Above above(const Pane* p) {
    Above a;
    int depth = 0;
    for (const Pane* q = p->parent; q && depth < 32; q = q->parent, depth++) {
        const auto it = g_panes.find(uint64_t(q));
        if (it == g_panes.end()) continue;
        if (!q->parent) {
            a.root = &it->second;
        } else {
            a.moved |= (it->second.tset[0] | it->second.tset[1]) != 0;
            a.fixed |= a.moved || it->second.set[0];
        }
    }
    return a;
}

// Groups the edge test misses, moved by name: to the left, the right, or their own side's edge.
enum Edge { kNoEdge = 0, kLeft = -1, kRight = 1, kOwnSide = 2 };
Edge edge_by_name(const Pane* p) {
    static const char* const kCorners[] = {"L_GuideRoom_00", "L_Album_00", "L_AlbumHotel_00", "L_Road_00",
                                           "L_EffectCloth_00", "L_EffectClothGuide_00", "L_NpcOnOffGuide_00"};
    const Pane* up = p->parent;
    if (named(p, "N_InSaveDataSetting_00") || prefixed(p, "N_InOutLeft_")) return kLeft;  // title hint, decorating
    if (prefixed(p, "N_InOutRight_")) return kRight;
    // The storage menus' panel, as one: the groups beside the tab bar (N_InOutCategory_00, in the middle).
    if (!up->parent && p->translate[0] >= 540.0f && !named(p, "N_InOutCategory_00") && child(up, "N_InOutCategory_00"))
        return kRight;
    if (named(up, "N_All_00") && std::ranges::any_of(kCorners, [&](const char* n) { return named(p, n); }))
        return kOwnSide;  // the field HUD's corner parts
    if ((named(p, "N_Pos_00") && named(up, "L_Clock_00")) || (named(p, "N_InOut_00") && child(p, "L_MapMini_00")) ||
        (named(up, "N_Icon_00") && child(up, "L_Tips_00") && p->translate[0] > 0.0f))
        return kOwnSide;  // the clock, the minimap, the loading screen's corner icon
    return kNoEdge;
}

// The software keyboard's key hint, kept on its key in the right column.
bool key_hint(const Pane* p) { return named(p, "N_Key") && named(p->parent, "N_BtnCnt"); }

// The screen layout's root, given the target's width. False: not a screen layout.
bool fix_root(Pane* p, PaneFix& fix, float kx) {
    follow(p, p->size, fix.set, fix.base, nullptr);
    if (traced("root", p))
        log("uwlayout root %llx: %s vt +%llx %.0fx%.0f", (unsigned long long)p, name_of(p).c_str(),
            (unsigned long long)(uint64_t(p->vtable) - kModuleBase), double(fix.base[0]), double(fix.base[1]));
    if (!(fix.base[0] >= 1279.0f && std::fabs(fix.base[0] / fix.base[1] - 16.0f / 9.0f) < 0.02f)) return false;
    const float want[2] = {kx, 1.0f};
    follow(p, p->size, fix.set, fix.base, want);
    static const bool trace = std::getenv("NX_UW_LAYOUT_TRACE") != nullptr;
    if (trace) {  // its tree after its first animations
        static std::mutex lock;
        static std::map<const Pane*, int> calls;
        std::lock_guard lk(lock);
        if (++calls[p] == 60) trace_tree(p, 0);
    }
    return true;
}

// A button-guide row (about as wide as the layout; no other alignment pane is half as wide), widened by what the target
// adds and laid out again, so a row laid out from an edge stays at it.
bool fix_align(Pane* p, PaneFix& fix, const float* layout, float kx) {
    follow(p, p->size, fix.set, fix.base, nullptr);
    const float pm00 = std::fabs(p->parent->global_matrix[0][0]);
    const bool row = layout && pm00 > 1e-3f && fix.base[0] * pm00 > layout[0] * 0.75f;
    const float add[2] = {row ? layout[0] * (kx - 1.0f) / pm00 : 0.0f, 0.0f};
    const uint32_t before = bits_of(p->size[0]);
    if (add[0] != 0.0f || (fix.set[0] | fix.set[1])) follow(p, p->size, fix.set, fix.base, add, true);
    if (bits_of(p->size[0]) != before) reinterpret_cast<AlignPane*>(p)->dirty = 1;
    return add[0] != 0.0f;
}

// A group at an edge of the layout (in its outer eighth and not itself as wide: the footer's button hints, a clock),
// or placed by name, moved out by the width the target adds on its side. False: not at an edge (back in its place).
bool fix_edge(Pane* p, PaneFix& fix, const float* layout, float kx, Edge edge) {
    follow(p, p->translate, fix.tset, fix.tbase, nullptr);
    const auto& pm = p->parent->global_matrix;
    const float gx = pm[0][3] + pm[0][0] * fix.tbase[0];
    float shift[2] = {0.0f, 0.0f};
    if (layout && std::fabs(pm[0][0]) > 1e-3f && std::fabs(pm[1][1]) > 1e-3f) {
        const float W = layout[0] * 0.5f;
        if (edge || (std::fabs(gx) >= W * 0.88f && std::fabs(p->size[0] * pm[0][0]) < W * 0.6f))
            shift[0] = std::copysign(W * (kx - 1.0f), edge == kLeft || edge == kRight ? float(edge) : gx) / pm[0][0];
    }
    if (shift[0] != 0.0f || (fix.tset[0] | fix.tset[1])) follow(p, p->translate, fix.tset, fix.tbase, shift, true);
    if (shift[0] != 0.0f && traced("edge", p))
        log("uwlayout edge %llx: %s at %.0f moved %.0f", (unsigned long long)p, name_of(p).c_str(), double(gx),
            double(shift[0]));
    return shift[0] != 0.0f;
}

// The wipes that cover the 16:9 layout, scaled as a whole every frame (the cover test would drop a closing one
// halfway): the circle wipes' hole (its bands are its children), the decorating wipes' columns and their icon.
enum class Wipe { None, Circle, Column, Icon };
bool wipe_columns(const Pane* p) { return p && child(p, "P_Base_00") && child(p, "P_Base_07"); }
Wipe wipe_of(const Pane* p) {
    if (prefixed(p, "P_Circle_") && (child(p, "P_L_00") || child(p, "P_L_01"))) return Wipe::Circle;
    if (prefixed(p, "P_Base_0") && wipe_columns(p->parent)) return Wipe::Column;
    if (named(p, "P_Icon_00") && (wipe_columns(p->parent) || wipe_columns(child(p->parent, "N_Type_00"))))
        return Wipe::Icon;
    return Wipe::None;
}
void fix_wipe(Wipe wipe, Pane* p, PaneFix& fix, const float* layout, float kx, float ty) {
    if (wipe == Wipe::Circle) {
        const float cover = std::max(kx, ty), want[2] = {cover, cover};
        follow(p, p->scale, fix.set, fix.base, want);
        fix.applied[0] = fix.applied[1] = cover;
    } else if (wipe == Wipe::Column) {  // across, and out from the middle
        const float want[2] = {kx, 1.0f};
        follow(p, p->scale, fix.set, fix.base, want);
        follow(p, p->translate, fix.tset, fix.tbase, want);
        fix.applied[0] = kx, fix.applied[1] = 1.0f;
    } else {  // to the right edge
        const float pm00 = p->parent->global_matrix[0][0];
        const float add[2] = {std::fabs(pm00) > 1e-3f ? layout[0] * 0.5f * (kx - 1.0f) / pm00 : 0.0f, 0.0f};
        follow(p, p->translate, fix.tset, fix.tbase, add, true);
    }
}

// A picture or window that covered the layout last frame, scaled about its middle to cover the target: evenly, or
// along a thin band at an edge (the cutscene bars). A band as tall as the layout from its edge to the middle at most
// is stretched out from its inner edge. False: not one (the game's values back).
bool fix_cover(Pane* p, PaneFix& fix, const float* layout, float kx, float ty) {
    follow(p, p->scale, fix.set, fix.base, nullptr);
    follow(p, p->translate, fix.tset, fix.tbase, nullptr);
    const float w = p->size[0], h = p->size[1];
    const int bx = p->base_position & 3, by = p->base_position >> 2 & 3;
    const float cx = bx == 1 ? w * 0.5f : bx == 2 ? -w * 0.5f : 0.0f;  // its middle, from its base point
    const float cy = by == 1 ? -h * 0.5f : by == 2 ? h * 0.5f : 0.0f;
    const auto& m = p->global_matrix;
    const float hw = std::fabs(m[0][0]) * w * 0.5f, hh = std::fabs(m[1][1]) * h * 0.5f;
    const float mx = m[0][3] + m[0][0] * cx, my = m[1][3] + m[1][1] * cy;
    bool full = false, wide = false, tall = false, side = false;
    float side_f = 1.0f;
    if (layout) {
        const float W = layout[0] * 0.45f, H = layout[1] * 0.45f;  // 90%: under a pane an animation scales to 0.94
        // Its own size, without the scale written last: with it, one would pass the tests every other frame (a flicker)
        const float hw1 = hw / fix.applied[0], hh1 = hh / fix.applied[1];
        const bool spans_y = my - hh <= -H && my + hh >= H && hh1 < H * 4;
        wide = mx - hw <= -W && mx + hw >= W && hw1 < W * 4;
        tall = spans_y;
        if (wide && !tall && hh > H * 0.7f) wide = false;  // a band only when thin, not a panel
        if (tall && !wide && hw > W * 0.7f) tall = false;
        full = (wide && kx > 1.0f) || (tall && ty > 1.0f) || (wide && tall);
        // Already covering the target where it grew (the NookPhone's frame): scaled, its cut-out would leave the phone.
        const float TW = layout[0] * 0.5f * kx, TH = layout[1] * 0.5f * ty;
        if (full && (kx <= 1.0f || (mx - hw1 <= -TW && mx + hw1 >= TW)) &&
            (ty <= 1.0f || (my - hh1 <= -TH && my + hh1 >= TH)))
            full = false;
        const float cur = fix.base[0] != 0.0f ? p->scale[0] / fix.base[0] : 1.0f;
        const float hw0 = cur > 0.0f ? hw / cur : hw, half = layout[0] * 0.5f;
        if (!full && kx > 1.0f && !wide && spans_y && m[0][0] > 0.0f && hw0 > 1.0f &&
            (mx < 0.0f ? hw - mx : mx + hw) >= half && (mx < 0.0f ? mx + hw : hw - mx) <= half * 0.05f) {
            side = full = true;
            side_f = 1.0f + half * (kx - 1.0f) / (2.0f * hw0);
        }
        if (!full && w >= 1000.0f && traced("large", p))
            log("uwlayout large %llx: %s vt +%llx %.0fx%.0f mid %.0f,%.0f half %.0fx%.0f", (unsigned long long)p,
                name_of(p).c_str(), (unsigned long long)(uint64_t(p->vtable) - kModuleBase), double(w), double(h),
                double(mx), double(my), double(hw), double(hh));
    }
    if (!full) {
        if (fix.set[0]) {
            const float one[2] = {1.0f, 1.0f}, zero[2] = {0.0f, 0.0f};
            follow(p, p->scale, fix.set, fix.base, one);
            follow(p, p->translate, fix.tset, fix.tbase, zero, true);
        }
        return false;
    }
    const float cover = std::max(kx, ty);
    float want[2] = {wide && tall ? cover : wide ? kx : 1.0f, wide && tall ? cover : tall ? ty : 1.0f};
    float shift[2] = {-(want[0] - 1.0f) * fix.base[0] * cx, -(want[1] - 1.0f) * fix.base[1] * cy};  // middle kept
    if (side) {  // the inner edge kept
        const float inner = cx + (mx < 0.0f ? w : -w) * 0.5f;
        want[0] = side_f, want[1] = 1.0f;
        shift[0] = (1.0f - side_f) * fix.base[0] * inner, shift[1] = 0.0f;
    }
    follow(p, p->scale, fix.set, fix.base, want);
    follow(p, p->translate, fix.tset, fix.tbase, shift, true);
    fix.applied[0] = side ? 1.0f : want[0], fix.applied[1] = side ? 1.0f : want[1];
    if (traced("cover", p))
        log("uwlayout cover %llx: %s %.0fx%.0f base %02x x%.2f", (unsigned long long)p, name_of(p).c_str(), double(w),
            double(h), p->base_position, double(cover));
    return true;
}

// nn::ui2d::Pane::Calculate(this, DrawInfo&, CalculateContext&, bool), at its entry. NX_UW_LAYOUT=0: off.
void pane_calculate(CPU& c) {
    static const bool off = env_is("NX_UW_LAYOUT", '0');
    auto* p = as<Pane>(c.x[0]);
    if (off || !c.x[0]) return;
    const uint64_t vt = uint64_t(p->vtable) - kModuleBase;
    const float k = g_wanted_k.load(std::memory_order_relaxed);
    static std::atomic<bool> touched{false};  // 16:9 since the start: nothing to undo
    if (k == 1.0f && !touched.load(std::memory_order_relaxed)) return;
    const Pane* up = p->parent;
    const Edge edge = up ? edge_by_name(p) : kNoEdge;
    const bool picture = vt == kPictureVtable || vt == kWindowVtable || vt == kGamePictureVtable ||
                         (vt == kPartsVtable && prefixed(p, "L_Mask"));  // a screen mask
    const bool group = up && !key_hint(p) && !key_hint(up) && (vt == kNullVtable || vt == kGameNullVtable || edge);
    const bool align = up && vt == kAlignVtable;
    if (up && !picture && !group && !align) return;
    if (!touched.load(std::memory_order_relaxed)) touched = true;
    // The game calculates several layouts at once, a thread each: the lock is held for the map alone, and a copy of
    // the pane's fix worked on (only the thread calculating the pane touches it).
    PaneFix fix;
    bool had, in_layout = false;
    float layout_size[2];
    {
        std::lock_guard lk(g_pane_lock);
        const auto it = g_panes.find(c.x[0]);
        had = it != g_panes.end();
        if (k == 1.0f && !had) return;
        if (had) fix = it->second;
        if (const Above a = up ? above(p) : Above{}; a.root && !a.fixed)
            in_layout = true, std::copy_n(a.root->base, 2, layout_size);
    }
    const float kx = std::max(1.0f, k), ty = std::max(1.0f, 1.0f / k);
    bool keep;
    if (!up) {
        keep = fix_root(p, fix, kx);
    } else {
        const float* layout = in_layout ? layout_size : nullptr;  // null: left to the pane above
        const Wipe wipe = layout && !group && !align ? wipe_of(p) : Wipe::None;
        if (align) keep = fix_align(p, fix, layout, kx);
        else if (group) keep = fix_edge(p, fix, layout, kx, edge);
        else if (wipe != Wipe::None) fix_wipe(wipe, p, fix, layout, kx, ty), keep = k != 1.0f;
        else keep = fix_cover(p, fix, layout, kx, ty);
    }
    if (!keep && !had) return;
    std::lock_guard lk(g_pane_lock);
    if (keep) g_panes[c.x[0]] = fix;
    else g_panes.erase(c.x[0]);
}
}  // namespace
NX_HOOK(0x27d4c0, pane_calculate);

// ---- drawing past the 16:9 picture ---------------------------------------------------------------------------------
namespace {
constexpr uint64_t kScissorDraw = 0x3a30844, kPaneDraw = 0x27e140, kSetScissor = 0x37e7c94;
constexpr uint64_t kScissorRectVtable = 0x4a65888, kScissorRotation = 0x59e77d0;
constexpr uint64_t kCaptureDraw = 0x3a2e5d0;
constexpr uint64_t kNameWindowUpdate = 0x3012438, kScreenSizes[] = {0x4099340, 0x4099348};  // {1920, 1080}, {960, 540}

struct ScissorTarget {
    uint8_t head[0x8];
    float w, h;  // pixels
};
struct ScissorRect {  // pixels from the target's top left
    uint64_t vtable;
    float x0, y0, x1, y1;
    int32_t rotation;
    float z[2];
};
static_assert(offsetof(ScissorRect, x0) == 0x8 && offsetof(ScissorRect, rotation) == 0x18 && offsetof(ScissorRect, z) == 0x1c);
struct ScissorState {
    uint64_t target;    // ScissorTarget*
    uint64_t _08;
    uint64_t full;      // ScissorRect*: the whole target
    uint64_t current;   // ScissorRect*: the clip drawn in, null for none
    uint64_t commands;  // the command buffer at its +0xb8
    uint8_t pixels;     // the pane's units are the target's pixels
    uint8_t _29[7];
};
static_assert(offsetof(ScissorState, pixels) == 0x28 && sizeof(ScissorState) == 0x30);
struct LayoutInfo {
    uint8_t head[0x28];
    float size[2];  // 1920x1080
};
static_assert(offsetof(LayoutInfo, size) == 0x28);
struct DrawInfo {
    uint8_t head[0xc0];
    LayoutInfo* layout;
    uint8_t mid[0x1a0 - 0xc8];
    uint64_t scissor;  // ScissorState*
};
static_assert(offsetof(DrawInfo, layout) == 0xc0 && offsetof(DrawInfo, scissor) == 0x1a0);

// Guest code on a copy of the context, its stack 0x200 below the caller's.
void guest_call(CPU& c, uint64_t target, uint64_t a0, uint64_t a1, uint64_t a2) {
    CPU saved = c;
    c.x[0] = a0, c.x[1] = a1, c.x[2] = a2;
    c.x[31] = (saved.x[31] - 0x200) & ~0xfull;
    call(c, kModuleBase + target);
    c = saved;
}

// The original run with each value times k, the game's values back after: for the values it reads from memory there.
// The caller locks the values against another call scaling them at once.
void call_scaled(CPU& c, uint64_t address, Fn original, std::span<float* const> values, float k) {
    float game[8];
    for (size_t i = 0; i < values.size(); i++) game[i] = *values[i], *values[i] *= k;
    call_past_detour(c, address, original);
    for (size_t i = 0; i < values.size(); i++) *values[i] = game[i];
}

// The layout's width while a capture copies the frame, and the game's.
thread_local struct {
    float* width;
    float game;
} g_capture{};

// ScissorPane clamps its clip to the guest's 16:9 target, so a clip moved out with its group (the minimap's, a storage
// list's) lost what is past the edge. Such a clip is drawn as the game draws it, unclamped across: the renderer takes
// sides past the guest's target as they are (draw_viewport).
void scissor_draw(CPU& c, uint64_t address, Fn original, int) {
    if (float* w = g_capture.width) {  // in a capture's copy (a map dialog's clip): the game's width
        const float wide = *w;
        *w = g_capture.game, g_capture.width = nullptr;
        scissor_draw(c, address, original, 0);
        *w = wide, g_capture.width = w;
        return;
    }
    const auto* p = as<Pane>(c.x[0]);
    bool moved = false;
    if (g_wanted_k.load(std::memory_order_relaxed) != 1.0f) {
        std::lock_guard lk(g_pane_lock);
        moved = above(p).moved;
    }
    auto* info = as<DrawInfo>(c.x[1]);
    if (!moved || !(p->flags & 1) || !info->scissor || !p->global_alpha) return call_past_detour(c, address, original);
    const auto& state = *as<ScissorState>(info->scissor);
    const auto& target = *as<ScissorTarget>(state.target);
    const float* layout = info->layout->size;
    const float fx = state.pixels ? 1.0f : target.w / layout[0], fy = state.pixels ? 1.0f : target.h / layout[1];
    const float hw = fx * std::fabs(p->size[0] * p->global_matrix[0][0]) * 0.5f;
    const float hh = fy * std::fabs(p->size[1] * p->global_matrix[1][1]) * 0.5f;
    const int bx = p->base_position & 3, by = p->base_position >> 2 & 3;
    float mx = fx * p->global_matrix[0][3] + (bx == 2 ? -hw : bx == 1 ? hw : 0.0f) + target.w * 0.5f;
    float my = fy * p->global_matrix[1][3] + (by == 2 ? hh : by == 1 ? -hh : 0.0f) + target.h * 0.5f;
    float x0 = mx - hw, x1 = mx + hw;
    float y0 = std::max(0.0f, my - hh), y1 = std::min(my + hh, target.h);
    if (target.w <= x1 - x0) x0 = 0.0f, x1 = target.w;
    if (target.h <= y1 - y0) y0 = 0.0f, y1 = target.h;
    if (state.current) {
        const auto& outer = *as<ScissorRect>(state.current);
        x0 = std::max(outer.x0, x0), y0 = std::max(outer.y0, y0), x1 = std::min(outer.x1, x1), y1 = std::min(outer.y1, y1);
    }
    auto px = [](float v) { return float(int32_t(std::floor(v + 0.5f))); };
    x0 = px(x0), x1 = px(x1), y0 = px(y0), y1 = px(y1);
    if (!(x0 < x1 && y0 < y1)) return;
    // The clip and the state drawn in, where the game keeps them: below the caller's stack, above the calls'.
    const uint64_t rect_at = (c.x[31] - 0x100) & ~0xfull, state_at = rect_at + 0x30;
    *as<ScissorRect>(rect_at) = {kModuleBase + kScissorRectVtable, x0, y0, x1, y1,
                                 *as<int32_t>(kModuleBase + kScissorRotation), {0.0f, 1.0f}};
    ScissorState inner = state;
    inner.current = rect_at;
    *as<ScissorState>(state_at) = inner;
    const uint64_t outer_state = info->scissor, draw_arg = c.x[2];
    guest_call(c, kSetScissor, rect_at, state.commands, state.target);
    info->scissor = state_at;
    guest_call(c, kPaneDraw, c.x[0], c.x[1], draw_arg);
    info->scissor = outer_state;
    const auto& back = *as<ScissorState>(outer_state);
    guest_call(c, kSetScissor, back.current ? back.current : back.full, back.commands, back.target);
}

// A capture pane with no texture of its own (x6 null: the menus' frosted glass) copies the frame behind it, sampled by
// its size and place over the layout's. The frame holds kx layouts' widths: the layout is as wide while it copies.
// Its children are drawn in it: a capture inside one finds the layout widened already.
void capture_draw(CPU& c, uint64_t address, Fn original, int) {
    const float k = g_wanted_k.load(std::memory_order_relaxed);
    if (k <= 1.0f || c.x[6] || g_capture.width) return call_past_detour(c, address, original);
    float* width = &as<DrawInfo>(c.x[1])->layout->size[0];
    g_capture = {width, *width};
    call_scaled(c, address, original, {&width, 1}, k);
    g_capture.width = nullptr;
}

// NameWindowCtrlSeq keeps an item's name balloon inside the screen's size, its tail moved by what that took: over an
// item past the 16:9 picture (the storage panel at the right edge) it stopped at the picture's edge.
void name_window_update(CPU& c, uint64_t address, Fn original, int) {
    const float k = g_wanted_k.load(std::memory_order_relaxed);
    if (k <= 1.0f) return call_past_detour(c, address, original);
    static std::mutex lock;
    std::lock_guard lk(lock);
    float* widths[] = {as<float>(kModuleBase + kScreenSizes[0]), as<float>(kModuleBase + kScreenSizes[1])};
    call_scaled(c, address, original, widths, k);
}

// ---- create ranges ------------------------------------------------------------------------------------------------
// The game creates the field's objects only inside ranges around the player, sized for 16:9: past them, objects at the
// sides of a wider picture are missing until the player walks closer. A view k times wider sees k times as far to the
// sides at every depth, so each range's Left, Right and Tilt (how much narrower its near edge is) are scaled by k.
struct FloatParam {
    uint8_t head[0x24];
    float value;
    uint8_t tail[0x8];
};
static_assert(sizeof(FloatParam) == 0x30);
struct RangeParams {
    FloatParam left, right, near_z, far_z, tilt;
};

struct FtrRangeParams {
    uint8_t head[0x60];
    RangeParams create;
};
static_assert(offsetof(FtrRangeParams, create) == 0x60);
struct FtrActorMgrModeOutdoor {
    uint8_t head[0x16f50];
    uint32_t param_count;
    uint32_t pad;
    uint64_t params;  // FtrRangeParams*[param_count]
    uint8_t pad2[0x17dc0 - 0x16f60];
    uint32_t param_index;  // the map in use
};
static_assert(offsetof(FtrActorMgrModeOutdoor, params) == 0x16f58);
static_assert(offsetof(FtrActorMgrModeOutdoor, param_index) == 0x17dc0);

struct FieldItemParams {
    uint8_t head[0x8450];
    RangeParams tree, item;
    uint8_t pad[0x86c0 - 0x8630];
    FloatParam landing_left, landing_right;  // on two maps; no Tilt
};
static_assert(offsetof(FieldItemParams, tree) == 0x8450 && offsetof(FieldItemParams, item) == 0x8540);
static_assert(offsetof(FieldItemParams, landing_left) == 0x86c0);

struct Sides {  // tilt null for a range without one; left null: no range
    FloatParam *left, *right, *tilt;
};
Sides sides(RangeParams* p) { return {&p->left, &p->right, &p->tilt}; }
struct CreateRange {
    uint64_t function;
    const char* what;
    int count;
    Sides (*ranges)(const CPU&, int);  // the function's ranges, by index below count
};
const CreateRange kCreateRanges[] = {
    {0x13a2864, "outdoor furniture create range", 1,
     [](const CPU& c, int) -> Sides {
         const auto* mgr = as<FtrActorMgrModeOutdoor>(c.x[0]);
         if (mgr->param_index >= mgr->param_count) return {};
         return sides(&as<FtrRangeParams>(*as<uint64_t>(mgr->params + mgr->param_index * 8ull))->create);
     }},
    {0x1125ddc, "field items and trees create range", 2,
     [](const CPU& c, int i) -> Sides {
         auto* p = as<FieldItemParams>(c.x[0]);
         return sides(i ? &p->item : &p->tree);
     }},
    {0x112622c, "field items (two maps) create range", 1,
     [](const CPU& c, int) -> Sides {
         auto* p = as<FieldItemParams>(c.x[0]);
         return {&p->landing_left, &p->landing_right, nullptr};
     }},
};

void create_range(CPU& c, uint64_t address, Fn original, int slot) {
    const float k = g_wanted_k.load(std::memory_order_relaxed);
    const CreateRange& r = kCreateRanges[slot];
    if (k <= 1.0f || camera_off()) return call_past_detour(c, address, original);
    static std::mutex lock;
    std::lock_guard lk(lock);
    float* values[6];  // taken before the call: x0 is its result after
    size_t n = 0;
    for (int i = 0; i < r.count; i++)
        if (const Sides s = r.ranges(c, i); s.left)
            for (FloatParam* f : {s.left, s.right, s.tilt})
                if (f) values[n++] = &f->value;
    call_scaled(c, address, original, {values, n}, k);
}
}  // namespace

void uw_install(uint64_t main) {
    auto install = [main](uint64_t at, DetourFn fn, int slot, const char* what) {
        if (!set_detour(main + at, fn, slot)) log("ultrawide: no %s at main+%llx", what, (unsigned long long)at);
    };
    install(kCaptureDraw, capture_draw, 0, "capture pane draw");
    install(kNameWindowUpdate, name_window_update, 0, "name balloon update");
    install(kScissorDraw, scissor_draw, 0, "ScissorPane draw");
    for (int i = 0; i < int(std::size(kCreateRanges)); i++)
        install(kCreateRanges[i].function, create_range, i, kCreateRanges[i].what);
}

PerThread<UwTarget> g_uw;

void uw_span(int32_t& x, int32_t& w, uint32_t extent, float f) {
    int64_t x0 = std::llround(double(x) * f);
    int64_t ww = std::llround(double(std::max(0, w)) * f);
    if (std::llabs(int64_t(extent) - ww) <= 2 && x == 0) ww = extent;  // the whole target
    if (x0 + ww > int64_t(extent)) ww = std::max<int64_t>(0, int64_t(extent) - x0);
    x = int32_t(x0), w = int32_t(ww);
}

namespace {
std::mutex g_ui_lock;
std::set<const ShaderInfo*> g_ui_vs;
}  // namespace
void uw_ui_vertex_shader(const ShaderInfo* vs) {
    std::lock_guard lk(g_ui_lock);
    if (g_ui_vs.insert(vs).second) log("nvn: screen scale: UI vertex shader %s", vs->hash.c_str());
}
bool uw_is_ui_vertex_shader(const ShaderInfo* vs) {
    std::lock_guard lk(g_ui_lock);
    return g_ui_vs.count(vs) != 0;
}

bool uw_vs_scaled(const ShaderInfo* vs) {
    static std::map<const ShaderInfo*, bool> cache;
    static PerThread<std::unordered_map<const ShaderInfo*, bool>*> front_pt;  // the thread's own answers, no lock
    auto*& front = *front_pt;
    if (!front) front = new std::unordered_map<const ShaderInfo*, bool>();
    if (auto f = front->find(vs); f != front->end()) return f->second;
    std::lock_guard lk(cache_mutex());  // the parallel replay's workers too
    auto it = cache.find(vs);
    if (it != cache.end()) return (*front)[vs] = it->second;
    // agl's dof_vignetting is a scene effect drawn like UI: squeezed, its rings ended inside a wide picture.
    const bool scaled = vs->hash != "9b35e64bb337eace" &&
                        std::ranges::any_of(vs->refl.bindings, [](const DescriptorBinding& b) {
                            return b.type == DescriptorType::UniformBuffer && b.name != "support_buffer";
                        });
    return cache[vs] = (*front)[vs] = scaled;
}


// ---- gl_Position.xy * spec constants (as patch_clip_z, nvn_spirv_clip.cpp) -----------------------------------------
namespace {
enum : uint32_t {
    OpEntryPoint = 15, OpTypeInt = 21, OpTypeFloat = 22, OpTypeVector = 23, OpTypePointer = 32, OpSpecConstant = 50,
    OpFunction = 54, OpFunctionEnd = 56, OpVariable = 59, OpLoad = 61, OpStore = 62, OpAccessChain = 65,
    OpDecorate = 71, OpMemberDecorate = 72, OpCompositeExtract = 81, OpCompositeInsert = 82, OpConstant = 43,
    OpFMul = 133, OpReturn = 253, OpStructType = 30,
    DecorationBuiltIn = 11, DecorationSpecId = 1, BuiltInPosition = 0, StorageOutput = 3, ModelVertex = 0,
};
bool is_header_op(uint32_t op) {  // before the types: capabilities .. annotations
    switch (op) {
        case 17: case 10: case 11: case 14: case 15: case 16: case 330: case 3: case 4: case 5: case 6: case 7: case 8:
        case 71: case 72: case 73: case 74: case 75: return true;
        default: return false;
    }
}
struct Inst { size_t at; uint32_t op, len; };
bool split(const std::vector<uint32_t>& in, std::vector<Inst>& insts) {
    if (in.size() < 5) return false;
    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16;
        if (!len || i + len > in.size()) return false;
        insts.push_back({i, in[i] & 0xffff, len});
        i += len;
    }
    return true;
}
}  // namespace

bool patch_x_scale(const std::vector<uint32_t>& in, std::vector<uint32_t>& out) {
    std::vector<Inst> insts;
    if (!split(in, insts)) return false;
    uint32_t bound = in[3], entry = 0, f32 = 0, u32 = 0, v4f = 0, ptr_v4f = 0, zero = 0;
    uint32_t block = 0, member = 0, position_var = 0;
    std::map<uint32_t, uint32_t> struct_ptr;
    size_t first_function = in.size(), first_type = in.size();
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (first_type == in.size() && !is_header_op(n.op)) first_type = n.at;
        if (n.op == OpEntryPoint && n.len >= 3 && w[1] == ModelVertex && !entry) entry = w[2];
        else if (n.op == OpMemberDecorate && n.len >= 5 && w[3] == DecorationBuiltIn && w[4] == BuiltInPosition)
            block = w[1], member = w[2];
        else if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationBuiltIn && w[3] == BuiltInPosition)
            position_var = w[1];
        else if (n.op == OpTypeFloat && n.len == 3 && w[2] == 32) f32 = w[1];
        else if (n.op == OpTypeInt && n.len == 4 && w[2] == 32 && w[3] == 0) u32 = w[1];
        else if (n.op == OpTypeVector && n.len == 4 && w[2] == f32 && w[3] == 4) v4f = w[1];
        else if (n.op == OpTypePointer && n.len == 4 && w[2] == StorageOutput) {
            if (w[3] == v4f && v4f) ptr_v4f = w[1];
            struct_ptr[w[1]] = w[3];
        } else if (n.op == OpConstant && n.len == 4 && u32 && w[1] == u32 && w[3] == member) {
            zero = w[2];
        } else if (n.op == OpFunction && first_function == in.size()) {
            first_function = n.at;
        }
    }
    if (!entry || !f32 || !v4f || first_type == in.size()) return false;
    uint32_t var = 0;
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op != OpVariable || n.len < 4 || w[3] != StorageOutput) continue;
        auto p = struct_ptr.find(w[1]);
        if (p == struct_ptr.end()) continue;
        if (block && p->second == block) var = w[2];
        if (!block && w[2] == position_var && p->second == v4f) var = w[2];
    }
    if (!var) return false;
    uint32_t spec_x = bound++, spec_y = bound++;
    std::vector<uint32_t> globals;
    if (!ptr_v4f) ptr_v4f = bound++, globals.insert(globals.end(), {(4u << 16) | OpTypePointer, ptr_v4f, StorageOutput, v4f});
    if (block) {
        if (!u32) u32 = bound++, globals.insert(globals.end(), {(4u << 16) | OpTypeInt, u32, 32, 0});
        if (!zero) zero = bound++, globals.insert(globals.end(), {(4u << 16) | OpConstant, u32, zero, member});
    }
    globals.insert(globals.end(), {(4u << 16) | OpSpecConstant, f32, spec_x, 0x3f800000u});
    globals.insert(globals.end(), {(4u << 16) | OpSpecConstant, f32, spec_y, 0x3f800000u});

    out.assign(in.begin(), in.begin() + 5);
    uint32_t function = 0;
    int returns = 0;
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.at == first_type) {
            out.insert(out.end(), {(4u << 16) | OpDecorate, spec_x, DecorationSpecId, 0u});
            out.insert(out.end(), {(4u << 16) | OpDecorate, spec_y, DecorationSpecId, 1u});
        }
        if (n.at == first_function) out.insert(out.end(), globals.begin(), globals.end());
        if (n.op == OpFunction) function = w[2];
        if (n.op == OpReturn && function == entry) {
            uint32_t p = var;
            if (block) {
                p = bound++;
                out.insert(out.end(), {(5u << 16) | OpAccessChain, ptr_v4f, p, var, zero});
            }
            uint32_t v = bound++, x = bound++, mx = bound++, y = bound++, my = bound++, r1 = bound++, r = bound++;
            out.insert(out.end(), {(4u << 16) | OpLoad, v4f, v, p});
            out.insert(out.end(), {(5u << 16) | OpCompositeExtract, f32, x, v, 0});
            out.insert(out.end(), {(5u << 16) | OpFMul, f32, mx, x, spec_x});
            out.insert(out.end(), {(5u << 16) | OpCompositeExtract, f32, y, v, 1});
            out.insert(out.end(), {(5u << 16) | OpFMul, f32, my, y, spec_y});
            out.insert(out.end(), {(6u << 16) | OpCompositeInsert, v4f, r1, mx, v, 0});
            out.insert(out.end(), {(6u << 16) | OpCompositeInsert, v4f, r, my, r1, 1});
            out.insert(out.end(), {(3u << 16) | OpStore, p, r});
            returns++;
        }
        if (n.op == OpFunctionEnd) function = 0;
        out.insert(out.end(), w, w + n.len);
    }
    if (!returns) return false;
    out[3] = bound;
    return true;
}

}  // namespace nx::nvn
