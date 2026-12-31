// The shared Animal Crossing look (theme.h): style, fonts and icons.
#include "ui/theme.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

#if defined(NX_HAVE_ZLIB)
#include <zlib.h>
#endif

// stb_truetype, the rasterizer Dear ImGui already uses. A second static copy so a system font can be rejected
// before it is merged: a face ImGui cannot parse fails the whole atlas.
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "imstb_truetype.h"

#if __has_include(<nx/runtime.h>) && !defined(NX_LAUNCHER_UI)
#include <nx/runtime.h>
#define THEME_LOG(...) nx::log(__VA_ARGS__)
#else  // the launcher: no runtime, stderr
#include <cstdio>
#define THEME_LOG(fmt, ...) std::fprintf(stderr, fmt "\n", __VA_ARGS__)
#endif

#include "ui/i18n.h"
#include "imgui_internal.h"  // the last item's flags and focus (theme_button, theme_nav_focused)
#include "ui/IconsLucide.h"  // IconFontCppHeaders: the codepoints of assets/fonts/Lucide-launcher.ttf
#include "util/files.h"

namespace nx::ui {

// Subset of Noto Sans (SIL OFL 1.1): the menu's CJK glyphs when the system face is missing or unreadable.
extern const unsigned char kUiCjkTtf[];
extern const int kUiCjkTtfSize;
extern const unsigned char kUiHangulTtf[];
extern const int kUiHangulTtfSize;

namespace {

#if defined(NX_HAVE_ZLIB)
#include "ui_icon_pngs.inc"  // the build's (nx_ui_icons, CMakeLists.txt): assets/ui_icons/<name>.png as bytes

// The picture of each ThemeIcon drawn solid: assets/ui_icons/<name>.png, the icon's coverage in its alpha.
#define UI_ICON(e, name) {e, #name, kUiIconPng_##name, sizeof kUiIconPng_##name}
const struct {
    int icon;
    const char* name;
    const unsigned char* png;
    size_t size;
} kUiIcons[] = {
    UI_ICON(kIconLeaf, leaf),         UI_ICON(kIconScreen, screen),       UI_ICON(kIconNote, note),
    UI_ICON(kIconController, controller), UI_ICON(kIconSignal, signal),   UI_ICON(kIconHammer, hammer),
    UI_ICON(kIconInfo, info),         UI_ICON(kIconHouse, house),         UI_ICON(kIconGear, gear),
    UI_ICON(kIconFolder, folder),     UI_ICON(kIconBox, box),             UI_ICON(kIconPlay, play),
    UI_ICON(kIconArrow, arrow),       UI_ICON(kIconKey, key),             UI_ICON(kIconCheck, check),
    UI_ICON(kIconCross, cross),       UI_ICON(kIconPlus, plus),           UI_ICON(kIconWarning, warning),
    UI_ICON(kIconText, text),         UI_ICON(kIconTrash, trash),         UI_ICON(kIconGlobe, globe),
    UI_ICON(kIconMonitorDown, monitor_down), UI_ICON(kIconRefresh, refresh), UI_ICON(kIconHeart, heart),
    UI_ICON(kIconPuzzle, puzzle),     UI_ICON(kIconDownload, download),
};
#undef UI_ICON

// A PNG's alpha, as the icons are saved: 8-bit grey and alpha or RGBA, not interlaced. Empty for anything else.
std::vector<unsigned char> png_alpha(const unsigned char* d, size_t n, int& w, int& h) {
    static const unsigned char kSig[8] = {137, 'P', 'N', 'G', 13, 10, 26, 10};
    if (n < 8 || std::memcmp(d, kSig, 8) != 0) return {};
    auto be32 = [](const unsigned char* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | p[2] << 8 | p[3]; };
    std::vector<unsigned char> z;  // the IDAT chunks' zlib stream
    int ch = 0;
    w = h = 0;
    for (size_t o = 8; o + 12 <= n;) {
        const size_t len = be32(d + o);
        const unsigned char *type = d + o + 4, *data = d + o + 8;
        if (len > n - o - 12) return {};
        if (!std::memcmp(type, "IHDR", 4) && len >= 13) {
            w = int(be32(data)), h = int(be32(data + 4));
            ch = data[8] != 8 || data[12] != 0 ? 0 : data[9] == 6 ? 4 : data[9] == 4 ? 2 : 0;
        } else if (!std::memcmp(type, "IDAT", 4)) {
            z.insert(z.end(), data, data + len);
        } else if (!std::memcmp(type, "IEND", 4)) {
            break;
        }
        o += 12 + len;
    }
    if (!ch || w <= 0 || h <= 0 || w > 4096 || h > 4096) return {};
    const size_t stride = size_t(w) * ch;
    std::vector<unsigned char> raw((stride + 1) * size_t(h));
    uLongf got = uLongf(raw.size());
    if (uncompress(raw.data(), &got, z.data(), uLong(z.size())) != Z_OK || got != raw.size()) return {};
    std::vector<unsigned char> alpha(size_t(w) * size_t(h));
    for (int y = 0; y < h; y++) {  // each row's filter undone (PNG, 7.3 and 9)
        unsigned char* r = raw.data() + size_t(y) * (stride + 1) + 1;
        const unsigned char* up = y ? r - (stride + 1) : nullptr;
        const int filter = r[-1];
        for (size_t x = 0; x < stride; x++) {
            const int a = x >= size_t(ch) ? r[x - ch] : 0, b = up ? up[x] : 0, c = up && x >= size_t(ch) ? up[x - ch] : 0;
            int p = 0;
            if (filter == 1) p = a;
            else if (filter == 2) p = b;
            else if (filter == 3) p = (a + b) / 2;
            else if (filter == 4) {
                const int pa = std::abs(b - c), pb = std::abs(a - c), pc = std::abs(a + b - 2 * c);
                p = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
            } else if (filter != 0) {
                return {};
            }
            r[x] = (unsigned char)(r[x] + p);
        }
        for (int x = 0; x < w; x++) alpha[size_t(y) * w + x] = r[size_t(x) * ch + ch - 1];
    }
    return alpha;
}
#endif

// The solid icons' pictures, decoded once. None without zlib: theme_icon draws line icons instead.
struct IconPicture {
    int icon, side;
    std::vector<unsigned char> alpha;
};
const std::vector<IconPicture>& icon_pictures() {
    static const std::vector<IconPicture> pictures = [] {
        std::vector<IconPicture> v;
#if defined(NX_HAVE_ZLIB)
        for (const auto& ui : kUiIcons) {
            int w = 0, h = 0;
            std::vector<unsigned char> a = png_alpha(ui.png, ui.size, w, h);
            if (a.empty() || w != h) THEME_LOG("ui: assets/ui_icons/%s.png is not a square 8-bit PNG with alpha", ui.name);
            else v.push_back({ui.icon, w, std::move(a)});
        }
#endif
        return v;
    }();
    return pictures;
}

// The solid icons in the font atlas, each at the sizes the menus draw (times the scale the fonts are built at): both
// renderers draw them with the atlas, no texture of their own.
struct BakedIcon {
    int icon, rect, px;
};
std::vector<BakedIcon> g_baked_icons;

// The emblem (theme_emblem): assets/icons/roundedIcon.png as RGBA, baked into the atlas like the icons, in colour.
constexpr int kEmblemIcon = -1, kEmblemSide = 256;
const unsigned char kEmblemRgba[] = {
#include "ui/emblem.inc"
};
static_assert(sizeof kEmblemRgba == size_t(kEmblemSide) * kEmblemSide * 4, "emblem.inc: tools/generate/make_emblem.py");

// Each source pixel under baked pixel (x, y) of a picture n pixels square shrunk by k, with the share it covers.
template <class F> void for_area(int n, float k, int x, int y, F&& f) {
    const float x0 = x * k, x1 = x0 + k, y0 = y * k, y1 = y0 + k;
    for (int sy = int(y0); sy < std::min(n, int(std::ceil(y1))); sy++) {
        const float wy = std::min(y1, sy + 1.0f) - std::max(y0, float(sy));
        for (int sx = int(x0); sx < std::min(n, int(std::ceil(x1))); sx++)
            f(size_t(sy) * n + sx, wy * (std::min(x1, sx + 1.0f) - std::max(x0, float(sx))));
    }
}

void add_icon_rects(float scale) {
    g_baked_icons.clear();
    // The tabs' 64 and 43 px; 16, 24 and 32 for icons in marks and buttons (theme_icon); the arrow also at the
    // capitals' height of F1's 26 px text (Nunito's caps are 0.517 of its line) over the 222 of its 256 px it fills.
    for (const IconPicture& pic : icon_pictures())
        for (float size : {64.0f, 42.67f, 32.0f, 24.0f, 16.0f, pic.icon == kIconArrow ? 15.5f : 0.0f}) {
            if (size == 0) continue;
            const int px = std::max(1, int(std::round(size * scale)));
            g_baked_icons.push_back({pic.icon, ImGui::GetIO().Fonts->AddCustomRectRegular(px, px), px});
        }
    // The emblem's tile: the settings header's 56 px (14/16 of 64), the launcher's 72 and 88 (twice its 36 or 44 px r).
    for (float size : {56.0f, 72.0f, 88.0f}) {
        const int px = std::max(1, int(std::round(size * scale)));
        g_baked_icons.push_back({kEmblemIcon, ImGui::GetIO().Fonts->AddCustomRectRegular(px, px), px});
    }
}

// Each icon's coverage written into its rects of the built atlas, scaled down by area, so an edge pixel gets the
// share of the picture it covers.
void fill_icon_rects() {
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    unsigned char* tex = nullptr;
    int tw = 0, th = 0;
    atlas->GetTexDataAsRGBA32(&tex, &tw, &th);
    if (!tex) return;
    for (const IconPicture& pic : icon_pictures()) {
        const int n = pic.side;
        for (const BakedIcon& b : g_baked_icons) {
            const ImFontAtlasCustomRect* r = b.icon == pic.icon ? atlas->GetCustomRectByIndex(b.rect) : nullptr;
            if (!r || !r->IsPacked()) continue;
            const float k = float(n) / float(b.px);  // source pixels per baked pixel
            for (int y = 0; y < b.px; y++)
                for (int x = 0; x < b.px; x++) {
                    float sum = 0;
                    for_area(n, k, x, y, [&](size_t i, float w) { sum += pic.alpha[i] * w; });
                    unsigned char* d = tex + (size_t(r->Y + y) * tw + r->X + x) * 4;
                    d[0] = d[1] = d[2] = 255;
                    d[3] = (unsigned char)std::clamp(std::round(sum / (k * k)), 0.0f, 255.0f);
                }
        }
    }
    // The emblem in colour: each channel weighted by its alpha, so the transparent corners' black does not bleed in.
    for (const BakedIcon& b : g_baked_icons) {
        const ImFontAtlasCustomRect* r = b.icon == kEmblemIcon ? atlas->GetCustomRectByIndex(b.rect) : nullptr;
        if (!r || !r->IsPacked()) continue;
        const float k = float(kEmblemSide) / float(b.px);
        for (int y = 0; y < b.px; y++)
            for (int x = 0; x < b.px; x++) {
                float s[4] = {};
                for_area(kEmblemSide, k, x, y, [&](size_t i, float w) {
                    const unsigned char* p = kEmblemRgba + i * 4;
                    const float a = p[3] * w;
                    s[0] += p[0] * a, s[1] += p[1] * a, s[2] += p[2] * a, s[3] += a;
                });
                unsigned char* d = tex + (size_t(r->Y + y) * tw + r->X + x) * 4;
                for (int ch = 0; ch < 3; ch++) d[ch] = (unsigned char)(s[3] > 0 ? std::round(s[ch] / s[3]) : 0);
                d[3] = (unsigned char)std::clamp(std::round(s[3] / (k * k)), 0.0f, 255.0f);
            }
    }
}

// A solid icon from the atlas in a `size` square centred at c, turned `turns` quarter turns (hz_icon). False: none.
bool draw_baked(ImDrawList* dl, int icon, ImVec2 c, float size, ImU32 col, int turns) {
    // The baked size nearest the one drawn, in the atlas's pixels (the launcher builds its fonts at the display's density).
    const float want = size / ImGui::GetIO().FontGlobalScale;
    const BakedIcon* best = nullptr;
    for (const BakedIcon& b : g_baked_icons)
        if (b.icon == icon && (!best || std::fabs(float(b.px) - want) < std::fabs(float(best->px) - want))) best = &b;
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    const ImFontAtlasCustomRect* r = best ? atlas->GetCustomRectByIndex(best->rect) : nullptr;
    if (!r || !r->IsPacked()) return false;
    ImVec2 uv0, uv1;
    atlas->CalcCustomRectUV(r, &uv0, &uv1);
    // Drawn pixel for pixel when the baked size is the one asked for (within a pixel): its corner on a whole pixel, so
    // the filter does not blur it again. Else stretched to the size asked for.
    const float unit = ImGui::GetIO().FontGlobalScale;  // a display pixel, in ImGui's units
    ImVec2 a(c.x - size * 0.5f, c.y - size * 0.5f), z(c.x + size * 0.5f, c.y + size * 0.5f);
    if (std::fabs(float(best->px) - want) <= 1.0f) {
        a = ImVec2(std::round(a.x / unit) * unit, std::round(a.y / unit) * unit);
        z = ImVec2(a.x + best->px * unit, a.y + best->px * unit);
    }
    // The picture's corners clockwise from the top left; each screen corner shows the one `turns` before it.
    const ImVec2 uv[4] = {uv0, ImVec2(uv1.x, uv0.y), uv1, ImVec2(uv0.x, uv1.y)};
    auto at = [&](int k) { return uv[(k - turns % 4 + 4) % 4]; };
    dl->AddImageQuad(atlas->TexID, a, ImVec2(z.x, a.y), z, ImVec2(a.x, z.y), at(0), at(1), at(2), at(3), col);
    return true;
}

// A rounded sans font from the system for the menus, plus a CJK one when the menu language needs it. Searched in
// the usual places of each OS; ImGui's built-in font when none is found.
std::string find_font(bool cjk, const std::string& user_font) {
    namespace fs = std::filesystem;
    std::vector<std::string> c;
    if (cjk) {
        c = {"/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc", "/usr/share/fonts/noto-cjk/NotoSansCJK-Bold.ttc",
             "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Bold.ttc",
             "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", "/System/Library/Fonts/PingFang.ttc",
             "/System/Library/Fonts/Hiragino Sans GB.ttc", "C:\\Windows\\Fonts\\msyhbd.ttc",
             "C:\\Windows\\Fonts\\YuGothB.ttc", "C:\\Windows\\Fonts\\malgunbd.ttf",
             "/system/fonts/NotoSansCJK-Regular.ttc"};
    } else {
        if (!user_font.empty()) c.push_back(user_font);  // a font of the player's choice
        for (const char* p :
             {"/usr/share/fonts/truetype/nunito/Nunito-Bold.ttf", "/usr/share/fonts/truetype/quicksand/Quicksand-Bold.ttf",
              "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf", "/usr/share/fonts/noto/NotoSans-Bold.ttf",
              "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
              "/usr/share/fonts/truetype/ubuntu/Ubuntu-B.ttf", "/System/Library/Fonts/Supplemental/Arial Rounded Bold.ttf",
              "/System/Library/Fonts/Helvetica.ttc", "C:\\Windows\\Fonts\\segoeuib.ttf", "C:\\Windows\\Fonts\\arialbd.ttf",
              "/system/fonts/RobotoStatic-Regular.ttf", "/system/fonts/Roboto-Regular.ttf"})
            c.push_back(p);
    }
    std::error_code ec;
    for (const auto& p : c)
        if (fs::is_regular_file(u8_path(p), ec)) return p;
    return "";
}

// True when stb can draw `cp` from face 0. CFF2 variable fonts (some Android Noto Sans builds) fail this and must
// not be merged: one unreadable face fails the whole atlas, and the menu then falls back to "?".
bool file_draws(const std::string& path, int cp) {
    namespace fs = std::filesystem;
    std::ifstream in(u8_path(path), std::ios::binary);
    if (!in) return false;
    in.seekg(0, std::ios::end);
    const std::streamoff n = in.tellg();
    if (n <= 0 || n > 40 * 1024 * 1024) return false;
    in.seekg(0);
    std::vector<unsigned char> data(static_cast<size_t>(n));
    if (!in.read(reinterpret_cast<char*>(data.data()), n)) return false;
    const int off = stbtt_GetFontOffsetForIndex(data.data(), 0);
    if (off < 0) return false;
    stbtt_fontinfo info;
    return stbtt_InitFont(&info, data.data(), off) && stbtt_FindGlyphIndex(&info, cp) != 0;
}

// A font with Cyrillic and the rest of the extended ranges, merged under the menu font: rounded fonts such as
// Quicksand have no Cyrillic. Glyphs the menu font has keep its look.
std::string find_cover_font(const std::string& latin) {
    namespace fs = std::filesystem;
    std::error_code ec;
    for (const char* p :
         {"/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf", "/usr/share/fonts/noto/NotoSans-Bold.ttf",
          "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
          "/usr/share/fonts/truetype/ubuntu/Ubuntu-B.ttf", "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
          "C:\\Windows\\Fonts\\segoeuib.ttf", "C:\\Windows\\Fonts\\arialbd.ttf",
          "/system/fonts/NotoSans-Regular.ttf", "/system/fonts/NotoSans-VF.ttf",
          "/system/fonts/RobotoStatic-Regular.ttf", "/system/fonts/Roboto-Regular.ttf"})
        if (latin != p && fs::is_regular_file(u8_path(p), ec) && file_draws(p, 0x0416)) return p;  // Ж
    return "";
}

// Dear ImGui 1.91 draws with stb_truetype, which reads TrueType and CFF but not CFF2. Android 15+ ships
// /system/fonts/NotoSansCJK-Regular.ttc as a CFF2 variable collection, and merging it fails the whole atlas.
int preferred_cjk_face(const std::string& lang) {
    if (lang == "zh-CN") return 2;  // Noto CJK collection: JP, KR, SC, TC, HK
    if (lang == "zh-TW") return 3;
    if (lang == "ko") return 1;
    return 0;
}

int cjk_face_index(const unsigned char* data, int faces, int prefer) {
    auto draws_han = [&](int i) {
        if (i < 0 || i >= faces) return false;
        const int off = stbtt_GetFontOffsetForIndex(data, i);
        if (off < 0) return false;
        stbtt_fontinfo info;
        if (!stbtt_InitFont(&info, data, off)) return false;
        return stbtt_FindGlyphIndex(&info, 0x4E2D) != 0;  // 中
    };
    if (draws_han(prefer)) return prefer;
    for (int i = 0; i < faces; i++)
        if (draws_han(i)) return i;
    return -1;
}

bool usable_cjk_file(const std::string& path, int prefer, int* index) {
    namespace fs = std::filesystem;
    std::ifstream in(u8_path(path), std::ios::binary);
    if (!in) return false;
    in.seekg(0, std::ios::end);
    const std::streamoff n = in.tellg();
    if (n <= 0 || n > 80 * 1024 * 1024) return false;
    in.seekg(0);
    std::vector<unsigned char> data(static_cast<size_t>(n));
    if (!in.read(reinterpret_cast<char*>(data.data()), n)) return false;
    int faces = stbtt_GetNumberOfFonts(data.data());
    if (faces <= 0) faces = 1;
    const int face = cjk_face_index(data.data(), faces, prefer);
    if (face < 0) return false;
    *index = face;
    return true;
}

#if defined(__ANDROID__)
bool name_looks_cjk(std::string name) {
    for (char& ch : name) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    for (const char* k : {"cjk", "fallback", "misans", "harmony", "sourcehan", "notosanssc", "notosanstc", "notoserif",
                          "droidsans", "hans", "hant", "chinese"})
        if (name.find(k) != std::string::npos) return true;
    return false;
}
#endif

// The first face stb can draw 中 from. `index` is its number inside a collection.
std::string find_cjk_font(const std::string& lang, const std::string& user_font, int* index) {
    namespace fs = std::filesystem;
    const int prefer = preferred_cjk_face(lang);
    std::vector<std::string> c;
    if (!user_font.empty()) c.push_back(user_font);
    for (const char* p : {"/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc",
                          "/usr/share/fonts/noto-cjk/NotoSansCJK-Bold.ttc",
                          "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Bold.ttc",
                          "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
                          "/System/Library/Fonts/PingFang.ttc", "/System/Library/Fonts/Hiragino Sans GB.ttc",
                          "C:\\Windows\\Fonts\\msyhbd.ttc", "C:\\Windows\\Fonts\\YuGothB.ttc",
                          "C:\\Windows\\Fonts\\malgunbd.ttf", "/system/fonts/NotoSansCJK-Regular.ttc",
                          "/system/fonts/NotoSansCJK-Regular.otf", "/product/fonts/NotoSansCJK-Regular.ttc",
                          "/system/fonts/NotoSansSC-Regular.otf", "/system/fonts/NotoSansHans-Regular.otf",
                          "/system/fonts/DroidSansFallbackFull.ttf", "/system/fonts/DroidSansFallback.ttf",
                          "/system/fonts/NotoSerifCJK-Regular.ttc", "/product/fonts/NotoSerifCJK-Regular.ttc"})
        c.push_back(p);
    std::error_code ec;
#if defined(__ANDROID__)
    for (const char* dir : {"/system/fonts", "/product/fonts", "/system_ext/fonts"}) {
        fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
        for (int n = 0; !ec && it != end && n < 400; it.increment(ec), n++) {
            if (!it->is_regular_file(ec)) continue;
            const std::string name = it->path().filename().string();
            if (!name_looks_cjk(name)) continue;
            c.push_back(it->path().string());
        }
        ec.clear();
    }
#endif
    for (const std::string& p : c) {
        if (!fs::is_regular_file(u8_path(p), ec)) continue;
        if (usable_cjk_file(p, prefer, index)) return p;
    }
    return "";
}

struct Embedded {
    const void* data = nullptr;
    int size = 0;
};
Embedded g_embedded_body, g_embedded_title, g_embedded_icons;
ImFont* g_icon_font = nullptr;  // the last theme_build_fonts' ThemeFonts::icons (theme_icon)

}  // namespace

void theme_set_embedded_fonts(const void* body, int body_size, const void* title, int title_size) {
    g_embedded_body = {body, body_size};
    g_embedded_title = {title, title_size};
}

void theme_set_embedded_icons(const void* data, int size) { g_embedded_icons = {data, size}; }

float theme_scale(float width, float height) {
    if (height > width) return std::clamp(width / 720.0f, 0.6f, 4.0f);
    return std::clamp(std::min(width / 1280.0f, height / 720.0f), 0.6f, 4.0f);
}

namespace {
constexpr int kUserScales[] = {50, 60, 70, 80, 90, 100, 110, 125, 150};
}

float theme_user_scale(const std::string& percent) {
    const int p = std::atoi(percent.c_str());
    return std::find(std::begin(kUserScales), std::end(kUserScales), p) != std::end(kUserScales) ? p / 100.0f : 1.0f;
}

std::vector<std::pair<std::string, std::string>> theme_user_scales() {
    std::vector<std::pair<std::string, std::string>> c;
    for (int p : kUserScales) c.push_back({std::to_string(p), std::to_string(p) + " %"});
    return c;
}

ThemeFonts theme_build_fonts(float scale, const std::string& user_font) {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    const std::string& lang = ui_language();
    bool cjk = lang == "ja" || lang == "ko" || lang == "zh-CN" || lang == "zh-TW";
    // The CJK font is merged in every language: in full for ja/ko/zh, else only for the languages' own names in the
    // language lists (日本語, 한국어, 中文).
    int cjk_index = 0;
    std::string latin = find_font(false, user_font), cover = find_cover_font(latin);
#if defined(__ANDROID__)
    // Reading a phone's CJK face (26 MB) takes 0.2 s, and the embedded one has the languages' names.
    std::string extra = cjk ? find_cjk_font(lang, user_font, &cjk_index) : std::string();
#else
    std::string extra = find_cjk_font(lang, user_font, &cjk_index);
#endif
    bool embed = extra.empty();  // no system face stb can draw; the Noto subset compiled into the app
    static ImVector<ImWchar> ranges;  // Latin + Latin-1/Extended + Cyrillic + general punctuation + arrows/dashes
    ranges.clear();
    ImFontGlyphRangesBuilder rb;
    rb.AddRanges(io.Fonts->GetGlyphRangesDefault());
    rb.AddRanges(io.Fonts->GetGlyphRangesCyrillic());
    static const ImWchar more[] = {0x0100, 0x024F, 0x2000, 0x206F, 0x2190, 0x21FF, 0x2212, 0x2212, 0x25A0, 0x25FF, 0};
    rb.AddRanges(more);
    rb.BuildRanges(&ranges);
    static ImVector<ImWchar> cjk_ranges;
    // `whole`: the language's full list too, not only the characters of the menu's own strings.
    auto build_cjk_ranges = [&](bool whole) {
        cjk_ranges.clear();
        ImFontGlyphRangesBuilder cb;
        if (cjk) {
            // ChineseFull is every ideograph and GetGlyphRangesKorean is every Hangul syllable. Either one, from a
            // complete system face, makes an atlas a phone will not build. The menu's own characters are added from
            // its strings below; simplified common and the Japanese list are small enough to fit.
            if (whole) {
#if defined(__ANDROID__)
                if (lang == "ja") cb.AddRanges(io.Fonts->GetGlyphRangesJapanese());
                else if (lang != "ko") cb.AddRanges(io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
#else
                cb.AddRanges(lang == "ja" ? io.Fonts->GetGlyphRangesJapanese()
                             : lang == "ko" ? io.Fonts->GetGlyphRangesKorean()
                             : lang == "zh-TW" ? io.Fonts->GetGlyphRangesChineseFull()
                                               : io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
#endif
            }
            struct Visit {
                static void fn(const char* s, void* p) { static_cast<ImFontGlyphRangesBuilder*>(p)->AddText(s); }
            };
            ui_visit_texts(lang.c_str(), Visit::fn, &cb);
        }
        for (const UiLanguage& l : ui_languages()) cb.AddText(l.native_name);
        cb.AddText("简体中文繁體中文日本語한국어");  // the game's language list (settings.cpp)
        cb.BuildRanges(&cjk_ranges);
    };
    build_cjk_ranges(true);
    auto add = [&](float px, const Embedded& own) -> ImFont* {
        ImFontConfig cfg;
        ImFont* f = nullptr;
        if (own.data) {
            cfg.FontDataOwnedByAtlas = false;  // static data: the atlas only reads it
            f = io.Fonts->AddFontFromMemoryTTF(const_cast<void*>(own.data), own.size, px, &cfg, ranges.Data);
        } else if (!latin.empty()) {
            f = io.Fonts->AddFontFromFileTTF(latin.c_str(), px, &cfg, ranges.Data);
        }
        if (!f) {
            ImFontConfig d;
            d.SizePixels = px;
            f = io.Fonts->AddFontDefault(&d);
        }
        // Fredoka (the embedded title font) has no Cyrillic and little of Latin Extended: the embedded Nunito draws
        // those, so a Russian title or button does not depend on the system having one of the fonts above. Merged
        // glyphs only fill codepoints the font lacks, so the atlas grows by those alone.
        if (f && own.data && g_embedded_body.data && own.data != g_embedded_body.data) {
            ImFontConfig m;
            m.MergeMode = true;
            m.FontDataOwnedByAtlas = false;
            io.Fonts->AddFontFromMemoryTTF(const_cast<void*>(g_embedded_body.data), g_embedded_body.size, px, &m,
                                           ranges.Data);
        }
        // Under an embedded font the system's covers what it still lacks.
        std::string under = own.data && !latin.empty() ? latin : cover;
        if (f && (own.data || !latin.empty()) && !under.empty()) {
            ImFontConfig m;
            m.MergeMode = true;
            io.Fonts->AddFontFromFileTTF(under.c_str(), px, &m, ranges.Data);
        }
        auto merge_embedded = [&] {
            ImFontConfig m;
            m.MergeMode = true;
            m.OversampleH = 1;
            m.FontDataOwnedByAtlas = false;
            io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kUiCjkTtf), kUiCjkTtfSize, px, &m, cjk_ranges.Data);
            if (kUiHangulTtfSize > 0) {
                ImFontConfig h;
                h.MergeMode = true;
                h.OversampleH = 1;
                h.FontDataOwnedByAtlas = false;
                io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kUiHangulTtf), kUiHangulTtfSize, px, &h,
                                               cjk_ranges.Data);
            }
        };
        if (!extra.empty()) {
            ImFontConfig m;
            m.MergeMode = true;
            m.OversampleH = 1;
            m.FontNo = cjk_index;
            io.Fonts->AddFontFromFileTTF(extra.c_str(), px, &m, cjk_ranges.Data);
        }
        // A phone's CJK face is often simplified Chinese only (Noto Sans SC, MiSans, HarmonyOS Sans): it draws 中 but
        // lacks Hangul, kana and traditional characters. The embedded subset fills those holes. MergeMode keeps the
        // system glyph where both have one.
        merge_embedded();
        return f;
    };
    // The icons: their own font, so each is drawn at the size it needs.
    auto add_icons = [&]() -> ImFont* {
        if (!g_embedded_icons.data) return nullptr;
        static const ImWchar pua[] = {0xe000, 0xf8ff, 0};
        ImFontConfig cfg;
        cfg.FontDataOwnedByAtlas = false;
        return io.Fonts->AddFontFromMemoryTTF(const_cast<void*>(g_embedded_icons.data), g_embedded_icons.size,
                                              std::round(56.0f * scale), &cfg, pua);
    };
    // The Horizons rows' size of the body face, and the wordmark's letters (one word costs the atlas little). ImGui
    // sizes a face by its line (Nunito's is 1.364 em, Fredoka's 1.21): 42 gives Nunito the capitals of the reference's
    // 27 px Seurat (0.793 em against Nunito's 0.705), and widths within 2 %; 77 is the reference's 64 px Fredoka.
    auto add_horizons = [&](ThemeFonts& f) {
        f.large = add(std::round(42.0f * scale), g_embedded_body);
        f.wordmark = nullptr;
        add_icon_rects(scale);
        if (!g_embedded_title.data) return;
        static const ImWchar letters[] = {'H', 'H', 'i', 'i', 'n', 'o', 'r', 's', 'z', 'z', 0};
        ImFontConfig cfg;
        cfg.FontDataOwnedByAtlas = false;
        f.wordmark = io.Fonts->AddFontFromMemoryTTF(const_cast<void*>(g_embedded_title.data), g_embedded_title.size,
                                                    std::round(77.0f * scale), &cfg, letters);
    };
    ThemeFonts fonts;
    fonts.body = add(std::round(20.0f * scale), g_embedded_body);
    fonts.title = add(std::round(30.0f * scale), g_embedded_title);
    fonts.icons = add_icons();
    add_horizons(fonts);
    // A font file the atlas cannot use makes the whole build fail and leaves it empty (0x0), and a zero-sized texture
    // crashes the Android driver. Then: the built-in font alone.
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    auto built = [&] { return io.Fonts->Build() && (io.Fonts->GetTexDataAsRGBA32(&px, &w, &h), w > 0 && h > 0); };
    if (!built() && !extra.empty()) {  // the system face parsed and still would not pack: the embedded subset
        THEME_LOG("ui: the fonts did not build with %s: the embedded CJK font", extra.c_str());
        io.Fonts->Clear();
        extra.clear();
        embed = true;
        fonts.body = add(std::round(20.0f * scale), g_embedded_body);
        fonts.title = add(std::round(30.0f * scale), g_embedded_title);
        fonts.icons = add_icons();
        add_horizons(fonts);
    } else if (cjk && embed) {
        THEME_LOG("ui: no system CJK font stb can draw: the embedded Noto subset (%d bytes)", kUiCjkTtfSize);
    }
    if (!built()) {
        THEME_LOG("ui: the fonts did not build (%s, %s, %s): the built-in font instead", latin.c_str(), cover.c_str(),
            extra.c_str());
        io.Fonts->Clear();
        ImFontConfig d;
        d.SizePixels = std::round(20.0f * scale);
        fonts.body = io.Fonts->AddFontDefault(&d);
        ImFontConfig t;
        t.SizePixels = std::round(30.0f * scale);
        fonts.icons = nullptr;
        fonts.title = io.Fonts->AddFontDefault(&t);
        fonts.large = fonts.body, fonts.wordmark = nullptr;
        add_icon_rects(scale);
        io.Fonts->Build();
    }
    // An atlas taller than a texture can be draws every glyph as a solid block: zh-TW's full list at Menu size 150 %
    // packed 4096x32768 against 16384, D3D11's limit (the SDL renderer's on Windows). Then the menu's own characters.
    if (cjk && io.Fonts->TexHeight > 16384) {
        THEME_LOG("ui: the %s font atlas is %dx%d: the menu's own characters only", lang.c_str(), io.Fonts->TexWidth,
                  io.Fonts->TexHeight);
        io.Fonts->Clear();
        build_cjk_ranges(false);
        fonts.body = add(std::round(20.0f * scale), g_embedded_body);
        fonts.title = add(std::round(30.0f * scale), g_embedded_title);
        fonts.icons = add_icons();
        add_horizons(fonts);
        io.Fonts->Build();
    }
    fill_icon_rects();
    g_icon_font = fonts.icons;
    return fonts;
}

namespace {
float g_style_scale = 1;  // theme_apply_style's: the buttons' frame heights are in it
}

void theme_apply_style(float scale) {
    g_style_scale = scale;
    ImGuiStyle& s = ImGui::GetStyle();
    s = ImGuiStyle();
    s.WindowRounding = 28.0f;
    s.ChildRounding = 22.0f;
    s.FrameRounding = 14.0f;
    s.PopupRounding = 16.0f;
    s.GrabRounding = 14.0f;
    s.TabRounding = 14.0f;
    s.ScrollbarRounding = 12.0f;
    s.WindowPadding = ImVec2(26, 22);
    s.FramePadding = ImVec2(14, 8);
    s.ItemSpacing = ImVec2(12, 12);
    s.ItemInnerSpacing = ImVec2(10, 8);
    s.ScrollbarSize = 14.0f;
    s.GrabMinSize = 22.0f;
    s.WindowBorderSize = 0;
    s.ChildBorderSize = 0;
    s.FrameBorderSize = 1.5f;  // dropdowns, sliders and fields: paper edged in deep sand, apart from the sand
    s.PopupBorderSize = 0;
    s.ScaleAllSizes(scale);
    s.FrameRounding *= 2;  // pills (clamped to half the height)
    s.PopupRounding *= 1.4f;
    s.WindowRounding *= 30.0f / 28.0f;
    // The Horizons look (docs/UI_DESIGN.md, Colour): the cream page, its ink, the focus bar's orange for what is
    // chosen, blue for focus and title bars, the button's teal for what is on.
    auto rgb = [](int r, int g, int b, float a = 1.0f) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a); };
    auto u = [](ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); };
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = u(kHzText);
    c[ImGuiCol_TextDisabled] = rgb(176, 158, 136);
    c[ImGuiCol_WindowBg] = u(kHzPage);
    c[ImGuiCol_ChildBg] = u(kHzStrip);
    c[ImGuiCol_PopupBg] = u(kHzPage);
    c[ImGuiCol_Border] = u(kHzDash);
    c[ImGuiCol_FrameBg] = u(kHzPage);  // fields on the strip's cream, edged in the dashes' orange
    c[ImGuiCol_FrameBgHovered] = rgb(255, 250, 230);
    c[ImGuiCol_FrameBgActive] = u(kHzBarA);
    c[ImGuiCol_TitleBg] = u(kHzHeader);
    c[ImGuiCol_TitleBgActive] = u(kHzHeader);
    c[ImGuiCol_ScrollbarBg] = rgb(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = rgb(226, 212, 174);
    c[ImGuiCol_ScrollbarGrabHovered] = rgb(208, 192, 150);
    c[ImGuiCol_ScrollbarGrabActive] = rgb(190, 172, 128);
    c[ImGuiCol_CheckMark] = u(kHzTeal);
    c[ImGuiCol_SliderGrab] = u(kHzTabSel);
    c[ImGuiCol_SliderGrabActive] = u(kHzTabSel);
    c[ImGuiCol_Button] = u(kHzPage);  // also a dropdown's arrow box: the same as its frame
    c[ImGuiCol_ButtonHovered] = rgb(255, 250, 230);
    c[ImGuiCol_ButtonActive] = u(kHzDash);
    c[ImGuiCol_Header] = u(kHzBarB);  // the chosen item of a list, as the focus bar
    c[ImGuiCol_HeaderHovered] = u(kHzBarA);
    c[ImGuiCol_HeaderActive] = u(kHzBarA);
    c[ImGuiCol_Separator] = u(kHzDash);
    c[ImGuiCol_Tab] = u(kHzStrip);
    c[ImGuiCol_TabHovered] = u(kHzBarB);
    c[ImGuiCol_TabSelected] = u(kHzHeader);
    c[ImGuiCol_PlotHistogram] = u(kHzTeal);
    c[ImGuiCol_NavCursor] = u(kHzTabSel);
    c[ImGuiCol_ModalWindowDimBg] = rgb(20, 40, 60, 110 / 255.0f);
}

ImU32 theme_shade(ImU32 c, float k) {
    auto ch = [&](int s) {
        float v = float((c >> s) & 0xFF);
        v = k < 1 ? v * k : v + (255 - v) * (k - 1);
        return int(std::clamp(v, 0.0f, 255.0f));
    };
    return IM_COL32(ch(IM_COL32_R_SHIFT), ch(IM_COL32_G_SHIFT), ch(IM_COL32_B_SHIFT), (c >> IM_COL32_A_SHIFT) & 0xFF);
}

ImU32 theme_mix(ImU32 a, ImU32 b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    ImVec4 x = ImGui::ColorConvertU32ToFloat4(a), y = ImGui::ColorConvertU32ToFloat4(b);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(x.x + (y.x - x.x) * t, x.y + (y.y - x.y) * t, x.z + (y.z - x.z) * t,
                                                 x.w + (y.w - x.w) * t));
}

void theme_emblem(ImDrawList* dl, ImVec2 c, float size) {
    const float tile = size * 14 / 16;
    if (!draw_baked(dl, kEmblemIcon, c, tile, IM_COL32_WHITE, 0))  // the atlas without it: the icon's blue tile
        dl->AddRectFilled(ImVec2(c.x - tile * 0.5f, c.y - tile * 0.5f), ImVec2(c.x + tile * 0.5f, c.y + tile * 0.5f),
                          IM_COL32(0, 143, 212, 255), tile * 0.19f);
}

float theme_hover(bool clickable) {
    bool hov = clickable && ImGui::IsItemHovered();
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    float* v = ImGui::GetStateStorage()->GetFloatRef(ImGui::GetItemID() ^ 0x5eedu, 0.0f);
    float target = hov ? 1.0f : 0.0f;
    *v += (target - *v) * std::min(1.0f, ImGui::GetIO().DeltaTime * 18.0f);
    if (std::fabs(target - *v) < 0.01f) *v = target;
    return *v;
}

bool theme_nav_focused() { return ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible; }

bool theme_button(const char* label, ImVec2 size, bool danger) {
    const float h = ImGui::GetFrameHeight() * 1.1f;
    const char* end = ImGui::FindRenderedTextEnd(label);
    const ImVec2 ts = ImGui::CalcTextSize(label, end);
    float w = size.x > 0 ? size.x : size.x < 0 ? ImGui::GetContentRegionAvail().x : ts.x + ImGui::GetStyle().FramePadding.x * 2;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    const bool pressed = ImGui::InvisibleButton(label, ImVec2(w, h), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    const bool enabled = !(ImGui::GetCurrentContext()->LastItemData.ItemFlags & ImGuiItemFlags_Disabled);
    if (enabled) theme_hover();  // the pointing hand
    const bool selected = enabled && (ImGui::IsItemHovered() || theme_nav_focused() || ImGui::IsItemActive());
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 ink = hz_button_face(dl, p, ImVec2(p.x + w, p.y + h),
                                     !enabled ? kHzButtonDisabled : selected ? kHzButtonSelected : kHzButtonNormal,
                                     g_style_scale, danger);
    dl->AddText(ImVec2(p.x + (w - ts.x) * 0.5f, p.y + (h - ts.y) * 0.5f), ink, label, end);
    return pressed && enabled;
}

void theme_icon(ImDrawList* dl, int icon, ImVec2 c, float r, ImU32 col) {
    // The solid picture: 110 of its 128 px across 1.42 r, as Lucide's 20 of 24 across its 1.7 r line.
    if (icon == kIconUp || icon == kIconDown) {
        if (draw_baked(dl, kIconArrow, c, r * 1.65f, col, icon == kIconDown ? 2 : 0)) return;
    } else if (draw_baked(dl, icon, c, r * 1.65f, col, 0)) {
        return;
    }
    // Lucide's glyph, about the line icons' 1.4 r wide.
    const bool drawn = icon == kIconPlay || icon == kIconUp || icon == kIconDown || icon == kIconTrash ||
                       icon == kIconSpeaker || icon == kIconSpeakerOff;  // not in its subset
    if (g_icon_font && !drawn) {
        const char* g = nullptr;
        switch (icon) {
            case kIconLeaf: g = ICON_LC_LEAF; break;
            case kIconScreen: g = ICON_LC_MONITOR; break;
            case kIconNote: g = ICON_LC_MUSIC; break;
            case kIconController: g = ICON_LC_GAMEPAD_2; break;
            case kIconHouse: g = ICON_LC_HOUSE; break;
            case kIconFolder: g = ICON_LC_FOLDER_OPEN; break;
            case kIconKey: g = ICON_LC_KEY; break;
            case kIconBox: g = ICON_LC_PACKAGE; break;
            case kIconPlus: g = ICON_LC_PLUS; break;
            case kIconCheck: g = ICON_LC_CHECK; break;
            case kIconCross: g = ICON_LC_X; break;
            case kIconGear: g = ICON_LC_SETTINGS; break;
            case kIconGlobe: g = ICON_LC_GLOBE; break;
            case kIconWarning: g = ICON_LC_TRIANGLE_ALERT; break;
            case kIconText: g = ICON_LC_FILE_TEXT; break;
            case kIconHammer: g = ICON_LC_HAMMER; break;
            case kIconMonitorDown: g = ICON_LC_MONITOR_DOWN; break;
            case kIconRefresh: g = ICON_LC_REFRESH_CW; break;
            case kIconHeart: g = ICON_LC_HEART; break;
            case kIconPuzzle: g = ICON_LC_PUZZLE; break;
            case kIconDownload: g = ICON_LC_DOWNLOAD; break;
            default: g = ICON_LC_INFO; break;
        }
        const float fs = r * 1.7f;
        const ImVec2 ts = g_icon_font->CalcTextSizeA(fs, FLT_MAX, 0, g);
        dl->AddText(g_icon_font, fs, ImVec2(std::round(c.x - ts.x * 0.5f), std::round(c.y - ts.y * 0.5f)), col, g);
        return;
    }
    float t = std::max(1.5f, r * 0.14f);
    auto P = [&](float x, float y) { return ImVec2(c.x + r * x, c.y + r * y); };
    switch (icon) {
        case kIconLeaf:
            dl->AddBezierQuadratic(P(-0.6f, 0.6f), P(-0.7f, -0.8f), P(0.6f, -0.6f), col, t);
            dl->AddBezierQuadratic(P(-0.6f, 0.6f), P(0.8f, 0.7f), P(0.6f, -0.6f), col, t);
            dl->AddLine(P(-0.6f, 0.6f), P(0.2f, -0.2f), col, t);
            break;
        case kIconScreen:
            dl->AddRect(P(-0.7f, -0.5f), P(0.7f, 0.35f), col, r * 0.12f, 0, t);
            dl->AddLine(P(-0.3f, 0.65f), P(0.3f, 0.65f), col, t);
            break;
        case kIconNote:
            dl->AddCircleFilled(P(-0.3f, 0.45f), r * 0.25f, col);
            dl->AddLine(P(-0.07f, 0.45f), P(-0.07f, -0.6f), col, t);
            dl->AddLine(P(-0.07f, -0.6f), P(0.5f, -0.35f), col, t);
            break;
        case kIconController:
            dl->AddRect(P(-0.75f, -0.35f), P(0.75f, 0.4f), col, r * 0.35f, 0, t);
            dl->AddLine(P(-0.45f, 0), P(-0.15f, 0), col, t);
            dl->AddLine(P(-0.3f, -0.15f), P(-0.3f, 0.15f), col, t);
            dl->AddCircleFilled(P(0.35f, 0), r * 0.1f, col);
            break;
        case kIconHouse:
            dl->AddTriangle(P(0, -0.7f), P(-0.75f, -0.05f), P(0.75f, -0.05f), col, t);
            dl->AddRect(P(-0.5f, -0.05f), P(0.5f, 0.6f), col, 0, 0, t);
            break;
        case kIconFolder:
            dl->AddRect(P(-0.75f, -0.4f), P(0.75f, 0.55f), col, r * 0.12f, 0, t);
            dl->AddLine(P(-0.75f, -0.4f), P(-0.7f, -0.6f), col, t);
            dl->AddLine(P(-0.7f, -0.6f), P(-0.15f, -0.6f), col, t);
            dl->AddLine(P(-0.15f, -0.6f), P(-0.05f, -0.4f), col, t);
            break;
        case kIconKey:
            dl->AddCircle(P(-0.35f, 0), r * 0.32f, col, 0, t);
            dl->AddLine(P(-0.03f, 0), P(0.75f, 0), col, t);
            dl->AddLine(P(0.55f, 0), P(0.55f, 0.3f), col, t);
            dl->AddLine(P(0.75f, 0), P(0.75f, 0.25f), col, t);
            break;
        case kIconBox:
            dl->AddRect(P(-0.65f, -0.3f), P(0.65f, 0.6f), col, r * 0.08f, 0, t);
            dl->AddLine(P(-0.75f, -0.3f), P(0.75f, -0.3f), col, t);
            dl->AddLine(P(0, -0.3f), P(0, 0.6f), col, t);
            dl->AddBezierQuadratic(P(0, -0.3f), P(-0.5f, -0.9f), P(-0.15f, -0.3f), col, t);
            dl->AddBezierQuadratic(P(0, -0.3f), P(0.5f, -0.9f), P(0.15f, -0.3f), col, t);
            break;
        case kIconPlus:
            dl->AddLine(P(-0.55f, 0), P(0.55f, 0), col, t * 1.3f);
            dl->AddLine(P(0, -0.55f), P(0, 0.55f), col, t * 1.3f);
            break;
        case kIconCheck:
            dl->AddLine(P(-0.5f, 0.02f), P(-0.12f, 0.4f), col, t * 1.4f);
            dl->AddLine(P(-0.12f, 0.4f), P(0.55f, -0.38f), col, t * 1.4f);
            break;
        case kIconCross:
            dl->AddLine(P(-0.4f, -0.4f), P(0.4f, 0.4f), col, t * 1.4f);
            dl->AddLine(P(-0.4f, 0.4f), P(0.4f, -0.4f), col, t * 1.4f);
            break;
        case kIconPlay:
            dl->AddTriangleFilled(P(-0.35f, -0.55f), P(-0.35f, 0.55f), P(0.6f, 0), col);
            break;
        case kIconGear:
            for (int k = 0; k < 8; k++) {
                float a = float(k) * 3.14159265f / 4;
                dl->AddLine(P(std::cos(a) * 0.45f, std::sin(a) * 0.45f), P(std::cos(a) * 0.72f, std::sin(a) * 0.72f),
                            col, t * 1.4f);
            }
            dl->AddCircle(c, r * 0.45f, col, 0, t);
            dl->AddCircle(c, r * 0.16f, col, 0, t);
            break;
        case kIconGlobe:
            dl->AddCircle(c, r * 0.7f, col, 0, t);
            dl->AddEllipse(c, ImVec2(r * 0.3f, r * 0.7f), col, 0, 0, t);
            dl->AddLine(P(-0.7f, 0), P(0.7f, 0), col, t);
            break;
        case kIconWarning:
            dl->AddTriangle(P(0, -0.7f), P(-0.75f, 0.6f), P(0.75f, 0.6f), col, t);
            dl->AddLine(P(0, -0.25f), P(0, 0.2f), col, t);
            dl->AddCircleFilled(P(0, 0.4f), t * 0.7f, col);
            break;
        case kIconText:
            dl->AddRect(P(-0.6f, -0.7f), P(0.6f, 0.7f), col, r * 0.1f, 0, t);
            for (float y : {-0.35f, 0.0f, 0.35f}) dl->AddLine(P(-0.35f, y), P(0.35f, y), col, t);
            break;
        case kIconUp:
        case kIconDown: {
            const float y = icon == kIconUp ? -0.6f : 0.6f;
            dl->AddLine(P(0, -y), P(0, y), col, t * 1.3f);
            dl->AddLine(P(-0.45f, y * 0.25f), P(0, y), col, t * 1.3f);
            dl->AddLine(P(0.45f, y * 0.25f), P(0, y), col, t * 1.3f);
            break;
        }
        case kIconTrash:
            dl->AddLine(P(-0.6f, -0.4f), P(0.6f, -0.4f), col, t);
            dl->AddRect(P(-0.22f, -0.7f), P(0.22f, -0.4f), col, 0, 0, t);
            dl->AddLine(P(-0.45f, -0.4f), P(-0.38f, 0.7f), col, t);
            dl->AddLine(P(0.45f, -0.4f), P(0.38f, 0.7f), col, t);
            dl->AddLine(P(-0.38f, 0.7f), P(0.38f, 0.7f), col, t);
            for (float x : {-0.15f, 0.15f}) dl->AddLine(P(x, -0.1f), P(x, 0.42f), col, t);
            break;
        case kIconSpeaker:
        case kIconSpeakerOff:
            dl->AddRectFilled(P(-0.7f, -0.25f), P(-0.38f, 0.25f), col);
            dl->AddQuadFilled(P(-0.4f, -0.25f), P(0.05f, -0.65f), P(0.05f, 0.65f), P(-0.4f, 0.25f), col);
            if (icon == kIconSpeakerOff) {
                dl->AddLine(P(0.3f, -0.3f), P(0.75f, 0.3f), col, t);
                dl->AddLine(P(0.3f, 0.3f), P(0.75f, -0.3f), col, t);
            } else {
                dl->PathArcTo(P(0.05f, 0), r * 0.35f, -0.9f, 0.9f);
                dl->PathStroke(col, 0, t);
                dl->PathArcTo(P(0.05f, 0), r * 0.65f, -0.9f, 0.9f);
                dl->PathStroke(col, 0, t);
            }
            break;
        default:  // info
            dl->AddCircle(c, r * 0.7f, col, 0, t);
            dl->AddLine(P(0, -0.05f), P(0, 0.4f), col, t);
            dl->AddCircleFilled(P(0, -0.32f), t * 0.8f, col);
            break;
    }
}

// ---- The Horizons look ----------------------------------------------------------------------------------------------
// Sizes in design pixels come from the approved reference, drawn at 1920x1080: its pixels times 2/3.

namespace {

using Poly = std::vector<ImVec2>;

// A rounded rectangle's outline, clockwise from the top left corner's start: corners of radius r, `exp` 2 a circle,
// 3 the squarer curve of the focus bar.
Poly rounded_rect(ImVec2 a, ImVec2 b, float r, float exp = 2, int steps = 10) {
    Poly out;
    const ImVec2 c[4] = {{a.x + r, a.y + r}, {b.x - r, a.y + r}, {b.x - r, b.y - r}, {a.x + r, b.y - r}};
    for (int k = 0; k < 4; k++) {
        for (int i = 0; i <= steps; i++) {
            const float t = IM_PI * (1.0f + 0.5f * float(k)) + IM_PI * 0.5f * float(i) / float(steps);
            const float cs = std::cos(t), sn = std::sin(t);
            const float x = std::copysign(std::pow(std::fabs(cs), 2.0f / exp), cs);
            const float y = std::copysign(std::pow(std::fabs(sn), 2.0f / exp), sn);
            out.push_back(ImVec2(c[k].x + r * x, c[k].y + r * y));
        }
    }
    return out;
}

// The part of convex polygon `poly` inside convex polygon `clip` (both clockwise on screen: y down).
Poly clip_convex(const Poly& poly, const Poly& clip) {
    Poly out = poly;
    for (size_t i = 0; i < clip.size() && !out.empty(); i++) {
        const ImVec2 a = clip[i], b = clip[(i + 1) % clip.size()];
        auto inside = [&](ImVec2 p) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x) >= 0; };
        auto cut = [&](ImVec2 p, ImVec2 q) {
            const float dp = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
            const float dq = (b.x - a.x) * (q.y - a.y) - (b.y - a.y) * (q.x - a.x);
            const float t = dp / (dp - dq);
            return ImVec2(p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t);
        };
        Poly in = std::move(out);
        out.clear();
        for (size_t k = 0; k < in.size(); k++) {
            const ImVec2 p = in[k], q = in[(k + 1) % in.size()];
            if (inside(p)) {
                out.push_back(p);
                if (!inside(q)) out.push_back(cut(p, q));
            } else if (inside(q)) {
                out.push_back(cut(p, q));
            }
        }
    }
    return out;
}

// The rim's colours where its edge faces right, down, left and up; the header's and the page's.
constexpr ImU32 kRimHeader[4] = {IM_COL32(17, 137, 197, 255), IM_COL32(17, 137, 197, 255),
                                 IM_COL32(71, 194, 248, 255), IM_COL32(62, 183, 239, 255)};
constexpr ImU32 kRimPage[4] = {IM_COL32(196, 201, 179, 255), IM_COL32(212, 216, 201, 255),
                               IM_COL32(245, 246, 242, 255), IM_COL32(245, 246, 242, 255)};

// A rim colour for an edge facing `phi` (0 right, pi/2 down): the four sides' colours, cos^2 weights between them.
ImU32 rim_color(float phi, bool header) {
    const ImU32* side = header ? kRimHeader : kRimPage;
    float r = 0, g = 0, b = 0, total = 0;
    for (int k = 0; k < 4; k++) {
        const float w = std::pow(std::max(0.0f, std::cos(phi - IM_PI * 0.5f * float(k))), 2.0f);
        const ImVec4 c = ImGui::ColorConvertU32ToFloat4(side[k]);
        r += c.x * w, g += c.y * w, b += c.z * w, total += w;
    }
    return ImGui::ColorConvertFloat4ToU32(ImVec4(r / total, g / total, b / total, 1));
}

// The header's wave: 3.3 px each way, one period per 853 px.
float wave(float x, float scale) { return 3.33f * scale * std::sin(2 * IM_PI * x / (853.3f * scale)); }

void capsule(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col) { dl->AddRectFilled(a, b, col, (b.y - a.y) * 0.5f); }

}  // namespace

// The header's pale capsules: the reference's, at the same fraction of the card's width, their sizes in design pixels.
// They drift right, the pattern repeating every half width (the reference's right half as it is, again on the left).
void hz_clouds(ImDrawList* dl, ImVec2 a, ImVec2 b, float scale) {
    static const float kCaps[][3] = {{0.4704f, 120.0f, 22.7f}, {0.5860f, 93.3f, 110.7f}, {0.6640f, 100.0f, 53.3f},
                                     {0.8065f, 104.7f, 21.3f}, {0.8978f, 100.0f, 130.7f}, {0.5000f, 66.7f, 137.3f}};
    const float w = b.x - a.x, h = 40.7f * scale, period = w * 0.5f;
    const float drift = std::fmod(float(ImGui::GetTime()) * kHzCloudSpeed * scale, period);
    dl->PushClipRect(a, b, true);
    for (const auto& c : kCaps) {
        const float cy = a.y + c[2] * scale;
        if (cy + h * 0.5f > b.y - 4.0f * scale) continue;  // a short card: only the ones that fit in its header
        const float x0 = std::fmod(c[0] * w + drift, period) + a.x;
        for (float x = x0 - period; x < b.x; x += period)
            capsule(dl, ImVec2(x, cy - h * 0.5f), ImVec2(x + c[1] * scale, cy + h * 0.5f), kHzCapsule);
    }
    dl->PopClipRect();
}

HzRect hz_card(ImDrawList* dl, ImVec2 a, ImVec2 b, float header_h, float scale, bool framed) {
    const float rim = framed ? 8.0f * scale : 0, r_out = framed ? 31.3f * scale : 0, r_in = framed ? r_out - rim : 0;
    const HzRect in{ImVec2(a.x + rim, a.y + rim), ImVec2(b.x - rim, b.y - rim)};
    const float edge = in.min.y + header_h;
    // The page and the header reach halfway under the rim, so its edge lies over them and never shows a seam.
    const float under = rim * 0.5f, r_under = r_in + under;
    const ImVec2 ua(in.min.x - under, in.min.y - under), ub(in.max.x + under, in.max.y + under);
    dl->AddRectFilled(ua, ub, kHzPage, r_under);
    // The header: one shape, rounded at the top, its bottom edge the wave.
    dl->PathArcTo(ImVec2(ua.x + r_under, ua.y + r_under), r_under, IM_PI, IM_PI * 1.5f);
    dl->PathArcTo(ImVec2(ub.x - r_under, ua.y + r_under), r_under, IM_PI * 1.5f, IM_PI * 2);
    for (float x = ub.x;; x -= 6.0f * scale) {
        x = std::max(x, ua.x);
        dl->PathLineTo(ImVec2(x, edge + wave(x - a.x, scale)));
        if (x <= ua.x) break;
    }
    dl->PathFillConcave(kHzHeader);
    hz_clouds(dl, in.min, ImVec2(in.max.x, edge), scale);
    if (!framed) return in;
    // The rim: a ring whose colour follows the direction it faces, its two edges antialiased as ImGui does (the solid
    // part half a pixel in, a fringe fading over one pixel).
    const Poly outer = rounded_rect(a, b, r_out, 2, 12), inner = rounded_rect(in.min, in.max, r_in, 2, 12);
    // The side segments split where the header's wave meets each side: the colour changes there.
    const ImVec2 mid((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    const float split_l = edge + wave(in.min.x - a.x, scale), split_r = edge + wave(in.max.x - a.x, scale);
    auto split = [&](ImVec2 p) { return p.x < mid.x ? split_l : split_r; };
    Poly o2, i2;
    for (size_t k = 0; k < outer.size(); k++) {
        o2.push_back(outer[k]), i2.push_back(inner[k]);
        const ImVec2 p = outer[k], q = outer[(k + 1) % outer.size()];
        const float e = split(p);
        if ((p.y - e) * (q.y - e) < 0) {
            for (float d : {-0.01f, 0.01f}) {
                const float y = e + d * (q.y > p.y ? 1 : -1);
                o2.push_back(ImVec2(p.x, y)), i2.push_back(ImVec2(inner[k].x, y));
            }
        }
    }
    auto color_at = [&](ImVec2 p) {
        const float nx = p.x - std::clamp(p.x, a.x + r_out, b.x - r_out);
        const float ny = p.y - std::clamp(p.y, a.y + r_out, b.y - r_out);
        const float phi = (nx == 0 && ny == 0) ? std::atan2(p.y - mid.y, 0.0f) : std::atan2(ny, nx);
        return rim_color(phi, p.y < split(p));
    };
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const int n = int(o2.size());
    struct Ring {
        ImVec2 p[4];  // outward: the outer fringe, the outer solid edge, the inner solid edge, the inner fringe
        ImU32 col;
    };
    std::vector<Ring> ring(static_cast<size_t>(n));
    for (int k = 0; k < n; k++) {
        const ImVec2 d(o2[k].x - i2[k].x, o2[k].y - i2[k].y);  // corresponding points: the ring's own direction
        const float len = std::max(1e-3f, std::sqrt(d.x * d.x + d.y * d.y)), nx = d.x / len * 0.5f, ny = d.y / len * 0.5f;
        ring[size_t(k)] = {{ImVec2(o2[k].x + nx, o2[k].y + ny), ImVec2(o2[k].x - nx, o2[k].y - ny),
                            ImVec2(i2[k].x + nx, i2[k].y + ny), ImVec2(i2[k].x - nx, i2[k].y - ny)},
                           color_at(o2[k])};
    }
    dl->PrimReserve(n * 18, n * 12);
    for (int k = 0; k < n; k++) {
        const Ring &rk = ring[size_t(k)], &rj = ring[size_t((k + 1) % n)];
        for (int band = 0; band < 3; band++) {  // fringe, solid, fringe
            const ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
            auto col = [&](const Ring& r, int i) { return (i == 0 || i == 3) ? (r.col & ~IM_COL32_A_MASK) : r.col; };
            dl->PrimWriteVtx(rk.p[band], uv, col(rk, band)), dl->PrimWriteVtx(rj.p[band], uv, col(rj, band));
            dl->PrimWriteVtx(rj.p[band + 1], uv, col(rj, band + 1)), dl->PrimWriteVtx(rk.p[band + 1], uv, col(rk, band + 1));
            dl->PrimWriteIdx(base), dl->PrimWriteIdx(ImDrawIdx(base + 1)), dl->PrimWriteIdx(ImDrawIdx(base + 2));
            dl->PrimWriteIdx(base), dl->PrimWriteIdx(ImDrawIdx(base + 2)), dl->PrimWriteIdx(ImDrawIdx(base + 3));
        }
    }
    return in;
}

namespace {

constexpr float kTabPitch = 65.33f, kTabRadius = 41.33f, kTabBand = 28.67f;  // the strip, per tab
constexpr float kShoulderGap = 48.7f, kShoulderDown = 23.3f, kShoulderH = 29.3f;  // L / R beside the end tabs

float shoulder_w(const char* label, float scale) {
    return std::max(kShoulderH * scale, ImGui::CalcTextSize(label).x * 0.9f + 14.0f * scale);
}

// An L / R label: a brown key cap with a cream rim and its letters in cream. Returns whether it was clicked.
bool shoulder(const char* id, ImVec2 c, const char* label, float scale) {
    const float w = shoulder_w(label, scale), h = kShoulderH * scale;
    const ImVec2 a(c.x - w * 0.5f, c.y - h * 0.5f), b(c.x + w * 0.5f, c.y + h * 0.5f);
    ImGui::SetCursorScreenPos(a);
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
    const float t = theme_hover();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float rim = 2.7f * scale, round = 7.0f * scale;
    dl->AddRectFilled(ImVec2(a.x - rim, a.y - rim), ImVec2(b.x + rim, b.y + rim), kHzStrip, round + rim);
    dl->AddRectFilled(a, b, theme_mix(kHzShoulder, kHzTabSel, t * 0.5f), round);
    ImFont* f = ImGui::GetFont();
    const float fs = ImGui::GetFontSize() * 0.9f;
    const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, label);
    dl->AddText(f, fs, ImVec2(std::round(c.x - ts.x * 0.5f), std::round(c.y - ts.y * 0.5f)), kHzStrip, label);
    return clicked;
}

}  // namespace

float hz_tabs_width(int count, const char* l, const char* r, float scale) {
    const float rim = 2.7f * scale;
    if (!l || !r) return kTabRadius * scale * 2 + kTabPitch * scale * float(count - 1);
    return rim + shoulder_w(l, scale) * 0.5f + kShoulderGap * scale * 2 + kTabPitch * scale * float(count - 1) +
           shoulder_w(r, scale) * 0.5f + rim;
}

int hz_tabs(ImVec2 left, int count, int selected, const int* icons, const char* name, const char* l, const char* r,
            float scale, const ThemeFonts& fonts) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float rim = 2.7f * scale, pitch = kTabPitch * scale, rad = kTabRadius * scale, cy = left.y;
    const bool shoulders = l && r;  // without: the launcher's setup steps, shown, not clicked
    const float first = shoulders ? left.x + rim + shoulder_w(l, scale) * 0.5f + kShoulderGap * scale : left.x + rad;
    const float last = first + pitch * float(count - 1);
    // The strip: one bump per tab over a band between the first and the last.
    dl->AddRectFilled(ImVec2(first, cy - kTabBand * scale), ImVec2(last, cy + kTabBand * scale), kHzStrip);
    for (int k = 0; k < count; k++) dl->AddCircleFilled(ImVec2(first + pitch * float(k), cy), rad, kHzStrip, 48);
    int picked = -1;
    for (int k = 0; k < count; k++) {
        const ImVec2 c(first + pitch * float(k), cy);
        float t = 0;
        if (shoulders) {
            ImGui::SetCursorScreenPos(ImVec2(c.x - pitch * 0.5f, cy - rad));
            ImGui::PushID(k);
            if (ImGui::InvisibleButton("##tab", ImVec2(pitch, rad * 2))) picked = k;
            t = theme_hover(k != selected);
            ImGui::PopID();
        }
        if (k == selected) hz_icon(dl, icons[k], c, 49.0f * scale, kHzTabSel);
        else hz_icon(dl, icons[k], c, 42.67f * scale, theme_mix(kHzTabOff, kHzTabSel, 0.45f * t));
    }
    if (selected >= 0 && selected < count && name && *name) {  // the open page's name in a blue pill above its tab
        ImFont* f = fonts.large ? fonts.large : ImGui::GetFont();
        const float fs = f->FontSize * ImGui::GetIO().FontGlobalScale * 0.706f;  // the reference's 28.8 px against the rows' 40.8
        const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, name);
        const float h = 29.7f * scale, w = ts.x + 40.0f * scale;
        // Without L / R nothing keeps a long name off the card's edge: it stays right of the strip's left end.
        const float x = shoulders ? first + pitch * float(selected) : std::max(first + pitch * float(selected), left.x + w * 0.5f);
        const float y = cy - 46.67f * scale;
        dl->AddRectFilled(ImVec2(x - w * 0.5f, y - h * 0.5f), ImVec2(x + w * 0.5f, y + h * 0.5f), kHzTabSel, h * 0.5f);
        dl->AddText(f, fs, ImVec2(std::round(x - ts.x * 0.5f), std::round(y - ts.y * 0.5f)), kHzTabText, name);
    }
    if (!shoulders) return -1;
    if (shoulder("##l", ImVec2(first - kShoulderGap * scale, cy + kShoulderDown * scale), l, scale))
        picked = (selected - 1 + count) % count;
    if (shoulder("##r", ImVec2(last + kShoulderGap * scale, cy + kShoulderDown * scale), r, scale))
        picked = (selected + 1) % count;
    return picked;
}

bool hz_nav_driving() {
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    return g.NavCursorVisible && g.NavHighlightItemUnderNav;
}

static int g_drag_taken = -1;  // the frame
void hz_take_drag() { g_drag_taken = ImGui::GetFrameCount(); }

// As on any phone (ImGui alone scrolls with a wheel or the bar, so on a touch screen the rows below the first screenful
// could not be reached). Past a few pixels the press is no longer a tap: the item under the finger lets go, so lifting
// it does not press a button or open a list.
void hz_drag_scroll([[maybe_unused]] bool horizontal, [[maybe_unused]] float scale) {
#if defined(__ANDROID__) || NX_IOS || defined(NX_LAUNCHER_PHONE)
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || g_drag_taken == ImGui::GetFrameCount()) return;
    if (!ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) return;
    const ImVec2 d = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 12.0f * scale);
    if (horizontal ? d.x == 0 : d.y == 0) return;
    if (ImGui::GetActiveID() != 0) ImGui::ClearActiveID();
    const ImVec2 by = ImGui::GetIO().MouseDelta;
    if (horizontal) ImGui::SetScrollX(ImGui::GetScrollX() - by.x);
    else ImGui::SetScrollY(ImGui::GetScrollY() - by.y);
#endif
}

int hz_value_step(bool pad) {
    auto held = [&](ImGuiKey key, ImGuiKey dpad, ImGuiKey stick) {
        return ImGui::IsKeyPressed(key, true) || (pad && (ImGui::IsKeyPressed(dpad, true) || ImGui::IsKeyPressed(stick, true)));
    };
    return int(held(ImGuiKey_RightArrow, ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickRight)) -
           int(held(ImGuiKey_LeftArrow, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadLStickLeft));
}

namespace {
// The button's teal face (hz_button_face's normal state) for what is on or filled.
constexpr ImU32 kHzOnTeal = IM_COL32(13, 198, 184, 255);
constexpr float kSwitchW = 60.0f, kSwitchH = 32.0f, kKnobInset = 3.0f;  // design px
}  // namespace

float hz_switch_width(float scale) { return kSwitchW * scale; }

void hz_switch(ImDrawList* dl, ImVec2 a, ImVec2 b, bool on, float scale) {
    float* t = ImGui::GetStateStorage()->GetFloatRef(ImGui::GetItemID() ^ 0x5717c4u, on ? 1.0f : 0.0f);
    *t += ((on ? 1.0f : 0.0f) - *t) * std::min(1.0f, ImGui::GetIO().DeltaTime * 18.0f);  // theme_hover's easing
    if (std::fabs(*t - (on ? 1.0f : 0.0f)) < 0.01f) *t = on ? 1.0f : 0.0f;
    const float w = kSwitchW * scale, h = kSwitchH * scale, r = h * 0.5f, knob = r - kKnobInset * scale;
    const ImVec2 p(b.x - w, std::round((a.y + b.y - h) * 0.5f));
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), theme_mix(kHzDim, kHzOnTeal, *t), r);
    const float cx = p.x + r + (w - 2 * r) * *t;
    dl->AddCircleFilled(ImVec2(cx, p.y + r), knob, kHzStrip, 32);
}

bool hz_slider(const char* id, int& v, int lo, int hi, const std::function<std::string(int)>& text, float width, bool pad,
               float scale) {
    const float h = ImGui::GetFrameHeight();
    const float up = g_hz_touch ? 1.2f : 1.0f;
    const float text_w = up * std::max(ImGui::CalcTextSize(text(lo).c_str()).x, ImGui::CalcTextSize(text(hi).c_str()).x);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    ImGui::InvisibleButton(id, ImVec2(width, h), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    // The track: from the left to the value's room, the knob's radius in from each end so it stays on it.
    const float knob = 13.0f * scale, track_h = 10.0f * scale, cy = p.y + h * 0.5f;
    const float x0 = p.x + knob, x1 = p.x + width - text_w - 16.0f * scale - knob;
    const int before = v;
    if (ImGui::IsItemActive()) hz_take_drag();
    if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left) && x1 > x0) {
        const float f = std::clamp((ImGui::GetIO().MousePos.x - x0) / (x1 - x0), 0.0f, 1.0f);
        v = lo + int(std::lround(f * float(hi - lo)));
    }
    v = std::clamp(v + (ImGui::IsItemFocused() ? hz_value_step(pad) : 0), lo, hi);
    if (v != before) ImGui::MarkItemEdited(ImGui::GetItemID());  // IsItemDeactivatedAfterEdit after a drag
    const float f = hi > lo ? float(v - lo) / float(hi - lo) : 0.0f, kx = x0 + (x1 - x0) * f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(x0 - track_h * 0.5f, cy - track_h * 0.5f), ImVec2(x1 + track_h * 0.5f, cy + track_h * 0.5f),
                      kHzDim, track_h * 0.5f);
    dl->AddRectFilled(ImVec2(x0 - track_h * 0.5f, cy - track_h * 0.5f), ImVec2(kx, cy + track_h * 0.5f), kHzOnTeal,
                      track_h * 0.5f);
    dl->AddCircleFilled(ImVec2(kx, cy), knob, kHzOnTeal, 32);
    dl->AddCircleFilled(ImVec2(kx, cy), knob - kKnobInset * scale, kHzStrip, 32);
    const std::string shown = text(v);
    const ImVec2 ts = ImGui::CalcTextSize(shown.c_str());
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize() * up, ImVec2(p.x + width - ts.x * up, cy - ts.y * up * 0.5f),
                ImGui::GetColorU32(ImGuiCol_Text), shown.c_str());
    return v != before;
}

bool hz_slider(const char* id, int& v, int lo, int hi, const char* fmt, float width, bool pad, float scale) {
    return hz_slider(id, v, lo, hi, [fmt](int i) {
        char b[64];
        return std::snprintf(b, sizeof b, fmt, i) > 0 ? std::string(b) : std::string();
    }, width, pad, scale);
}

void hz_subheading(const char* text, float scale) {
    ImGui::Dummy(ImVec2(0, 6.0f * scale));
    ImGui::PushStyleColor(ImGuiCol_Text, kHzTabSel);
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
}

bool hz_fold_heading(const char* id, const char* title, bool* open, ImFont* f, float fs, float pad, float scale) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos(), ts = f->CalcTextSizeA(fs, FLT_MAX, 0, title);
    const float w = std::max(ImGui::GetContentRegionAvail().x, ts.x + fs);  // a window sized to its content: the title
    ImGui::PushID(id);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    const bool clicked = ImGui::InvisibleButton("##fold", ImVec2(w, ts.y + 8 * scale), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    ImGui::PopID();
    if (clicked) *open = !*open;
    if (hz_nav_driving() ? ImGui::IsItemFocused() : ImGui::IsItemHovered())
        hz_focus_bar(dl, ImVec2(p.x - pad, p.y - 4 * scale), ImVec2(p.x + w + pad, p.y + ts.y + 2 * scale), scale);
    // As tall as the capitals and centred on them (Nunito: 0.517 and 0.483 of the line), then a space.
    const float t = fs * 0.517f, cy = p.y + fs * 0.483f, x = p.x;
    if (*open)
        dl->AddTriangleFilled(ImVec2(x, cy - t * 0.433f), ImVec2(x + t, cy - t * 0.433f), ImVec2(x + t * 0.5f, cy + t * 0.433f),
                              kHzTabSel);
    else
        dl->AddTriangleFilled(ImVec2(x, cy - t * 0.5f), ImVec2(x + t * 0.866f, cy), ImVec2(x, cy + t * 0.5f), kHzTabSel);
    dl->AddText(f, fs, ImVec2(x + t + f->CalcTextSizeA(fs, FLT_MAX, 0, " ").x, p.y), kHzTabSel, title);
    hz_dashes(dl, ImVec2(p.x - pad * 0.5f, p.y + ts.y + 4 * scale), w + pad, scale);
    return clicked;
}

void hz_focus_bar(ImDrawList* dl, ImVec2 a, ImVec2 b, float scale) {
    const float h = b.y - a.y, r = std::min(21.3f * scale, h * 0.5f);
    const Poly shape = rounded_rect(a, b, r, 3, 10);
    dl->AddConvexPolyFilled(shape.data(), int(shape.size()), kHzBarA);
    // Stripes half a period wide rising to the right, fixed to the screen as the reference's pattern is.
    const float period = 42.67f * scale;
    for (float x = std::floor((a.x - h) / period) * period; x < b.x; x += period) {
        const Poly stripe = {ImVec2(x + h, a.y), ImVec2(x + h + period * 0.5f, a.y), ImVec2(x + period * 0.5f, b.y),
                             ImVec2(x, b.y)};
        const Poly in = clip_convex(stripe, shape);
        if (in.size() >= 3) dl->AddConvexPolyFilled(in.data(), int(in.size()), kHzBarB);
    }
}

namespace {

// The game's button outline (WorkBenchCraftBtnCorner, measured from a render of LCmnDialogBtn): straight top and bottom
// between superellipse corners 0.92 x the height wide and half of it tall, exponent 2.4.
Poly button_shape(ImVec2 a, ImVec2 b) {
    const float h = b.y - a.y, ry = h * 0.5f, rx = std::min(0.92f * h, (b.x - a.x) * 0.5f), e = 2.4f;
    Poly p;
    const ImVec2 c[4] = {ImVec2(b.x - rx, b.y - ry), ImVec2(a.x + rx, b.y - ry), ImVec2(a.x + rx, a.y + ry),
                         ImVec2(b.x - rx, a.y + ry)};
    // The corners half the height tall meet at the left and right ends: those points once only (a repeat, off by
    // rounding, gives clip_convex and ImGui's antialiasing an edge pointing anywhere).
    for (int q = 0; q < 4; q++)
        for (int k = 0; k < (q % 2 ? 12 : 13); k++) {
            const float t = (float(q) + float(k) / 12.0f) * IM_PI * 0.5f, ct = std::cos(t), st = std::sin(t);
            p.push_back(ImVec2(c[q].x + rx * std::copysign(std::pow(std::fabs(ct), 2 / e), ct),
                               c[q].y + ry * std::copysign(std::pow(std::fabs(st), 2 / e), st)));
        }
    return p;
}

float srgb(float linear) {
    return linear <= 0.0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1 / 2.4f) - 0.055f;
}

// A colour between two of the layout's (linear, 0-255) at t, blended as the game blends: in linear light.
ImU32 linear_mix(const float a[3], const float b[3], float t) {
    float c[3];
    for (int i = 0; i < 3; i++) c[i] = srgb((a[i] + (b[i] - a[i]) * t) / 255.0f);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(c[0], c[1], c[2], 1));
}

}  // namespace

ImU32 hz_button_face(ImDrawList* dl, ImVec2 a, ImVec2 b, HzButtonState state, float scale, bool danger) {
    // LCmnDialogBtn's materials (linear): the face (1,144,122), selected its base (19,193,171) and the loop's stripes
    // between (1,144,122) and (0,119,101), each pulsing over 1 s to (0,134,117) and (0,98,85) and back; disabled
    // (155,144,127) with text (70,68,62); the text (187,255,233). Danger: the same, its hue turned halfway round.
    static const float face[3] = {1, 144, 122}, rim[3] = {19, 193, 171}, hi[2][3] = {{1, 144, 122}, {0, 134, 117}},
                       lo[2][3] = {{0, 119, 101}, {0, 98, 85}};
    // Danger: the same colours with the hue turned halfway round (teal's opposite red), saturation and value kept.
    auto tone = [&](ImU32 c) {
        if (!danger) return c;
        const ImVec4 v = ImGui::ColorConvertU32ToFloat4(c);
        float h, s, val, r, g, b;
        ImGui::ColorConvertRGBtoHSV(v.x, v.y, v.z, h, s, val);
        ImGui::ColorConvertHSVtoRGB(std::fmod(h + 0.5f, 1.0f), s, val, r, g, b);
        return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, v.w));
    };
    const float w = b.x - a.x, h = b.y - a.y;
    if (state == kHzButtonDisabled) {
        const ImVec2 m(w * 0.025f, h * 0.025f);
        const Poly p = button_shape(ImVec2(a.x + m.x, a.y + m.y), ImVec2(b.x - m.x, b.y - m.y));
        dl->AddConvexPolyFilled(p.data(), int(p.size()), IM_COL32(204, 198, 187, 255));
        return IM_COL32(143, 141, 136, 255);
    }
    if (state == kHzButtonNormal) {  // at 95 %: selecting it grows it to the whole rect (the Select animation)
        const ImVec2 m(w * 0.025f, h * 0.025f);
        const Poly p = button_shape(ImVec2(a.x + m.x, a.y + m.y), ImVec2(b.x - m.x, b.y - m.y));
        dl->AddConvexPolyFilled(p.data(), int(p.size()), tone(linear_mix(face, face, 0)));
        return tone(IM_COL32(222, 255, 245, 255));
    }
    // Selected: the base, light, as a rim around the loop window, inset 10 of 292 and 9 of 138 at 1920 (6.5 % of the
    // height each side).
    const Poly outer = button_shape(a, b);
    dl->AddConvexPolyFilled(outer.data(), int(outer.size()), tone(linear_mix(rim, rim, 0)));
    const float in = h * 0.065f;
    const ImVec2 ia(a.x + in, a.y + in), ib(b.x - in, b.y - in);
    const Poly inner = button_shape(ia, ib);
    const float now = float(ImGui::GetTime()), pulse = std::fabs(std::fmod(now, 1.0f) * 2 - 1);  // 1 -> 0 -> 1 a second
    dl->AddConvexPolyFilled(inner.data(), int(inner.size()), tone(linear_mix(hi[1], hi[0], pulse)));
    // DeviceAppPattern04: stripes 64 px apart at 1920, one to one on the screen, rising to the right; its texture moves
    // by (-2, -6) tiles in 240 frames: 8 periods in 4 s, so they drift right at 2 periods a second.
    const float period = 42.67f * scale, shift = std::fmod(now * 2.0f, 1.0f) * period, sh = ib.y - ia.y;
    const ImU32 stripe = tone(linear_mix(lo[1], lo[0], pulse));
    for (float x = std::floor((ia.x - sh) / period) * period + shift - period; x < ib.x; x += period) {
        const Poly band = {ImVec2(x + sh, ia.y), ImVec2(x + sh + period * 0.5f, ia.y), ImVec2(x + period * 0.5f, ib.y),
                           ImVec2(x, ib.y)};
        const Poly cut = clip_convex(band, inner);
        if (cut.size() >= 3) dl->AddConvexPolyFilled(cut.data(), int(cut.size()), stripe);
    }
    return tone(IM_COL32(222, 255, 245, 255));
}

void hz_dashes(ImDrawList* dl, ImVec2 p, float w, float scale) {
    const float dash = 8.67f * scale, period = 17.0f * scale, th = 2.0f * scale;
    const int n = int((w + period - dash) / period);
    float x = p.x + (w - (float(n) * period - (period - dash))) * 0.5f;
    for (int k = 0; k < n; k++, x += period)
        dl->AddRectFilled(ImVec2(x, p.y - th * 0.5f), ImVec2(x + dash, p.y + th * 0.5f), kHzDash, th * 0.5f);
}

float hz_value_size(const ThemeFonts& fonts) {
    return (fonts.large ? fonts.large : ImGui::GetFont())->FontSize * ImGui::GetIO().FontGlobalScale * (g_hz_touch ? 0.545f : 0.94f);
}

std::string hz_fit_value(std::string text, float room, const ThemeFonts& fonts) {
    return hz_fit_text(std::move(text), room, fonts.large ? fonts.large : ImGui::GetFont(), hz_value_size(fonts));
}

std::string hz_fit_text(std::string text, float room, ImFont* f, float fs) {
    if (room <= 0 || f->CalcTextSizeA(fs, FLT_MAX, 0, text.c_str()).x <= room) return text;
    while (!text.empty() && f->CalcTextSizeA(fs, FLT_MAX, 0, (text + "…").c_str()).x > room) {
        text.pop_back();
        while (!text.empty() && (uint8_t(text.back()) & 0xC0) == 0x80) text.pop_back();
        if (!text.empty() && uint8_t(text.back()) >= 0xC0) text.pop_back();
    }
    return text + "…";
}

void hz_next_input(const char* id) {
    ImGuiContext& ctx = *ImGui::GetCurrentContext();
    if (ctx.NavActivateId == ImGui::GetID(id) && ctx.NavInputSource == ImGuiInputSource_Gamepad)
        ctx.NavActivateFlags |= ImGuiActivateFlags_PreferInput;
}

int hz_value(ImVec2 p, float width, float h, const char* text, ImU32 col, bool arrows, float scale, const ThemeFonts& fonts,
             float* used) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* f = fonts.large ? fonts.large : ImGui::GetFont();
    const float fs = hz_value_size(fonts), chev = 22.0f * scale;
    const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, text);
    const float right = p.x + width - (arrows ? chev : 0), cy = p.y + h * 0.5f;
    const float x = std::max(p.x + (arrows ? chev : 0), right - ts.x);
    dl->AddText(f, fs, ImVec2(std::round(x), std::round(cy - ts.y * 0.5f)), col, text);
    if (used) *used = p.x + width - x + chev;  // the name beside it does not move as the chevrons come and go
    if (!arrows) return 0;
    const float u = 6.5f * scale, th = 2.2f * scale;
    auto chevron = [&](float cx, int dir) {
        const ImVec2 pts[3] = {ImVec2(cx - u * 0.5f * float(dir), cy - u), ImVec2(cx + u * 0.5f * float(dir), cy),
                               ImVec2(cx - u * 0.5f * float(dir), cy + u)};
        dl->AddPolyline(pts, 3, kHzText, 0, th);
    };
    chevron(x - chev * 0.55f, -1);
    chevron(p.x + width - chev * 0.45f, 1);
    const ImVec2 m = ImGui::GetMousePos();
    if (m.y < p.y || m.y > p.y + h) return 0;
    if (m.x >= x - chev && m.x < x) return -1;
    if (m.x >= p.x + width - chev && m.x <= p.x + width) return 1;
    return 0;
}

int hz_choice_list(const char* id, ImVec2 anchor, const std::vector<std::string>& labels, int current, float scale,
                   const ThemeFonts& fonts) {
    // From the game's MsgWinSelWin / LSelWinFukidashiBtn (1920 px; design px are 2/3 of them). Its BtnNum animation
    // picks the balloon by the number of choices: a pill for 1, SelWinBase3S for 2-3 (one lobe), 4S for 4-5 (two),
    // 6S for 6-7 (three); their visible sizes measured from a render, the waists between lobes 18 px (4S) and 15 px
    // (6S) in from the sides. Choices are 82 px apart, 76 from 6 on (N_SelBtn's -6 px steps); the text 40.8 px Seurat
    // (the rows' size), 84 design px in (a 3.0.3 capture); the mark 32 x 1.12 px (23.9) centred 15 px (10) under the
    // text's centre, 5 px past the text each side. The game shows 7 at most: more scroll inside the 7's balloon.
    static const float kSize[8][2] = {{444, 176}, {444, 176}, {554, 300}, {594, 360},
                                      {610, 398}, {610, 502}, {610, 576}, {610, 646}};
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const bool touch = g_hz_touch;
    const float s = scale, u = s / 1.5f, side = (touch ? 58.0f : 84.0f) * s, mark_h = 23.9f * s, mark_dy = 10.0f * s, mark_x = 5.0f * s;
    const int shown = std::clamp(int(labels.size()), 1, touch && ds.x > ds.y ? 6 : 7), lobes = shown <= 3 ? 1 : shown <= 5 ? 2 : 3;
    const float pitch = touch ? 60.0f * s : (shown >= 6 ? 76.0f : 82.0f) * u, indent = (lobes == 2 ? 18.0f : 15.0f) * u;
    ImFont* f = fonts.large ? fonts.large : ImGui::GetFont();
    float fs = f->FontSize * ImGui::GetIO().FontGlobalScale * (touch ? 0.6f : 1.0f);
    float tw = 0;
    for (const std::string& l : labels) tw = std::max(tw, f->CalcTextSizeA(fs, FLT_MAX, 0, l.c_str()).x);
    if (const float most = ds.x - 24.0f * s - side * 1.6f; touch && tw > most) fs *= most / tw, tw = most;
    const float bw = touch ? std::min(std::max(300.0f * s, tw + side * 2), ds.x - 24.0f * s) : std::max(kSize[shown][0] * u, tw + side * 2);
    const float h = std::min(touch ? pitch * float(shown) + 72.0f * s : kSize[shown][1] * u, ds.y - 24.0f * s);
    const float top = (h - pitch * float(shown)) * 0.5f;
    // Under the value, or as low as it stays on the screen; a finger's in the middle.
    if (touch) ImGui::SetNextWindowPos(ImVec2(ds.x * 0.5f, ds.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    else ImGui::SetNextWindowPos(ImVec2(anchor.x, std::max(0.0f, std::min(anchor.y, ds.y - h - 12.0f * s))),
                            ImGuiCond_Appearing, ImVec2(1, 0));
    ImGui::SetNextWindowSize(ImVec2(bw, h));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));  // popped last, after the choices
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    const bool open = ImGui::BeginPopup(id, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    if (!open) return ImGui::PopStyleVar(), -1;  // the item spacing stays 0 for the choices
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    // The lobes: superellipses the balloon's width (exponent 3.1 for the pill, 2.6 for the others: fitted to the
    // measured outlines), stacked from its top to its bottom and overlapping so the waists come `indent` in.
    const float e = shown == 1 ? 3.1f : 2.6f, half = ws.x * 0.5f;
    float lobe = ws.y;
    if (lobes > 1) {
        auto waist_in = [&](float hl) {  // how far in from the sides the waist lies for lobes hl tall
            const float d = (ws.y - hl) / float(2 * (lobes - 1)), v = std::min(1.0f, 2 * d / hl);
            return half - half * std::pow(1 - std::pow(v, e), 1 / e);
        };
        float lo = ws.y / float(lobes), hi = ws.y;
        for (int i = 0; i < 30; i++) (waist_in((lo + hi) * 0.5f) > indent ? lo : hi) = (lo + hi) * 0.5f;
        lobe = (lo + hi) * 0.5f;
    }
    for (int l = 0; l < lobes; l++) {
        const float cy = wp.y + lobe * 0.5f + (lobes > 1 ? (ws.y - lobe) * float(l) / float(lobes - 1) : 0);
        Poly lp;
        for (int i = 0; i < 64; i++) {
            const float t = IM_PI * 2 * float(i) / 64, ct = std::cos(t), st = std::sin(t);
            lp.push_back(ImVec2(wp.x + half + half * std::copysign(std::pow(std::fabs(ct), 2 / e), ct),
                                cy + lobe * 0.5f * std::copysign(std::pow(std::fabs(st), 2 / e), st)));
        }
        dl->AddConvexPolyFilled(lp.data(), int(lp.size()), kHzBalloon);
    }
    const bool pointer = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows), driving = hz_nav_driving();
    int picked = -1;
    // The choices in a band of exactly `shown` slots: a longer list scrolls inside it a whole choice at a time, so none
    // shows cut in half or reaches the balloon's curved top and bottom.
    ImGui::SetCursorPos(ImVec2(0, top));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::BeginChild("##choices", ImVec2(ws.x, pitch * float(shown)), ImGuiChildFlags_NavFlattened,
                      ImGuiWindowFlags_NoScrollbar);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, IM_COL32(0, 0, 0, 0));  // the mark shows the focused choice
    dl = ImGui::GetWindowDrawList();
    for (size_t k = 0; k < labels.size(); k++) {
        ImGui::PushID(int(k));
        const ImVec2 p = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##c", ImVec2(ws.x, pitch), ImGuiButtonFlags_EnableNav)) picked = int(k);
        if (int(k) == current) ImGui::SetItemDefaultFocus();
        if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        // One choice lit: the focused one while a controller drives, else the hovered one (the focused one while the
        // pointer is elsewhere).
        const bool lit = driving ? ImGui::IsItemFocused() : touch ? ImGui::IsItemActive()
                                                          : ImGui::IsItemHovered() || (!pointer && ImGui::IsItemFocused());
        const char* t = labels[k].c_str();
        const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, t);
        const float cy = p.y + pitch * 0.5f, x = p.x + side;
        if (lit)
            dl->AddRectFilled(ImVec2(x - mark_x, cy + mark_dy - mark_h * 0.5f),
                              ImVec2(x + ts.x + mark_x, cy + mark_dy + mark_h * 0.5f), kHzChoiceMark, mark_h * 0.5f);
        dl->AddText(f, fs, ImVec2(std::round(x), std::round(cy - ts.y * 0.5f)), kHzChoiceText, t);
        if (touch && int(k) == current) hz_icon(dl, kIconCheck, ImVec2(x - 26.0f * s, cy), 26.0f * s, kHzTabSel);
        ImGui::PopID();
    }
    if (touch) {  // no wheel to find out with that the list goes on
        const float left = ImGui::GetScrollMaxY() - ImGui::GetScrollY(), x = wp.x + half, r = 9.0f * s;
        ImDrawList* over = ImGui::GetForegroundDrawList();
        const auto more = [&](float base, float tip) {
            over->AddTriangleFilled(ImVec2(x - r, base), ImVec2(x + r, base), ImVec2(x, tip), kHzTabSel);
        };
        if (left > 1) more(wp.y + ws.y - 25.0f * s, wp.y + ws.y - 14.0f * s);
        if (ImGui::GetScrollY() > 1) more(wp.y + 25.0f * s, wp.y + 14.0f * s);
    }
    hz_drag_scroll(false, scale);
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
        ImGui::SetScrollY(std::min(ImGui::GetScrollMaxY(), std::round(ImGui::GetScrollY() / pitch) * pitch));
    ImGui::PopStyleColor();  // the nav cursor's
    ImGui::EndChild();
    ImGui::PopStyleVar(2);  // the child's padding, the choices' spacing
    ImGui::PopStyleColor();
    if (picked >= 0) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return picked;
}

void hz_icon(ImDrawList* dl, int icon, ImVec2 c, float size, ImU32 col, int turns) {
    if (!draw_baked(dl, icon, c, size, col, turns)) theme_icon(dl, icon, c, size * 0.4f, col);
}

namespace {

// A key's mark in a key guide: a disc with one or two letters, else a key cap as wide as its name; none for "".
float key_mark_w(const char* key, float scale) {
    if (!*key) return 0;
    return std::strlen(key) <= 2 ? 30.0f * scale : ImGui::CalcTextSize(key).x * 0.85f + 14.0f * scale;
}

// From the pill's left edge to its text: the mark and the space after it, or the padding alone.
float key_text_x(const char* key, float scale) { return *key ? 9.0f * scale + key_mark_w(key, scale) + 20.0f * scale : 18.0f * scale; }

}  // namespace

float hz_key_guide_width(const char* key, const char* label, float scale, const ThemeFonts& fonts) {
    ImFont* f = fonts.large ? fonts.large : ImGui::GetFont();
    const float tw = f->CalcTextSizeA(f->FontSize * ImGui::GetIO().FontGlobalScale * 0.882f, FLT_MAX, 0, label).x;  // the reference's 36 px of 40.8
    return key_text_x(key, scale) + tw + (*key ? 12.0f : 18.0f) * scale;
}

bool hz_key_guide(const char* key, const char* label, ImVec2 right, float scale, const ThemeFonts& fonts,
                  float* width, bool nav) {
    const float w = hz_key_guide_width(key, label, scale, fonts), h = 42.0f * scale;
    const ImVec2 a(right.x - w, right.y - h * 0.5f), b(right.x, right.y + h * 0.5f);
    ImGui::SetCursorScreenPos(a);
    ImGui::PushID(key);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    const bool clicked = ImGui::InvisibleButton(label, ImVec2(w, h), nav ? ImGuiButtonFlags_EnableNav : 0);
    ImGui::PopStyleColor();
    const float t = theme_hover();
    const bool down = ImGui::IsItemActive(), focus = theme_nav_focused();
    ImGui::PopID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, b, theme_shade(kHzHeader, down ? 0.9f : 1.0f + 0.12f * t), h * 0.5f);
    if (focus) dl->AddRect(a, b, kHzTabSel, h * 0.5f, 0, 3.0f * scale);
    const float mw = key_mark_w(key, scale), mx = a.x + 9.0f * scale;
    ImFont* body = ImGui::GetFont();
    const float ks = ImGui::GetFontSize() * 0.85f;
    const ImVec2 kts = body->CalcTextSizeA(ks, FLT_MAX, 0, key);
    if (*key) {
        if (std::strlen(key) <= 2) dl->AddCircleFilled(ImVec2(mx + mw * 0.5f, right.y), mw * 0.5f, kHzStrip, 32);
        else dl->AddRectFilled(ImVec2(mx, right.y - 15.0f * scale), ImVec2(mx + mw, right.y + 15.0f * scale), kHzStrip,
                               8.0f * scale);
        dl->AddText(body, ks, ImVec2(std::round(mx + (mw - kts.x) * 0.5f), std::round(right.y - kts.y * 0.5f)),
                    kHzHeader, key);
    }
    ImFont* f = fonts.large ? fonts.large : body;
    const float fs = f->FontSize * ImGui::GetIO().FontGlobalScale * 0.882f;
    const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, label);
    dl->AddText(f, fs, ImVec2(std::round(a.x + key_text_x(key, scale)), std::round(right.y - ts.y * 0.5f)), kHzStrip,
                label);
    if (width) *width = w;
    return clicked;
}

void hz_wordmark(ImDrawList* dl, const ThemeFonts& fonts, ImVec2 right_cy, const char* text, float scale) {
    ImFont* f = fonts.wordmark ? fonts.wordmark : fonts.title;
    if (!f) return;
    const float fs = 77.0f * scale, tracking = 2.67f * scale, slant = 0.2f, heavy = 0.67f * scale;
    float w = 0;
    for (const char* c = text; *c; c++) w += f->CalcTextSizeA(fs, FLT_MAX, 0, c, c + 1).x + tracking;
    w -= tracking;
    const float h = fs;
    const float x0 = right_cy.x - w - slant * h * 0.5f, y0 = right_cy.y - h * 0.5f;
    const int start = dl->VtxBuffer.Size;
    for (float dx : {-heavy, 0.0f, heavy}) {  // heavier than the face: drawn three times across
        float x = x0 + dx;
        for (const char* c = text; *c; c++) {
            dl->AddText(f, fs, ImVec2(x, y0), kHzStrip, c, c + 1);
            x += f->CalcTextSizeA(fs, FLT_MAX, 0, c, c + 1).x + tracking;
        }
    }
    for (int i = start; i < dl->VtxBuffer.Size; i++) dl->VtxBuffer[i].pos.x += slant * (right_cy.y - dl->VtxBuffer[i].pos.y);
}

}  // namespace nx::ui
