// The game's text: its font task and manager (main 3.0.3), and the parts of the SDK's font engine
// (nn::fontll::ScalableFontEngine, Monotype iType, in the sdk module) that hold a loaded TrueType font. Offsets from
// the code named on each field; the iType ones also from a runtime dump (2026-12).
#pragma once

#include <cstddef>
#include <cstdint>

// The glyphs drawn in the game's text texture, from main's debug info (only TextureCache's start is needed here).
namespace nn::font {

struct ListNode {
    ListNode* prev;
    ListNode* next;
};

// A glyph at one size, and its cell in the cache's texture.
struct GlyphNode {
    static constexpr uint8_t kRequested = 0x01, kPlotting = 0x02, kDrawn = 0x04, kNotInFont = 0x40;

    ListNode link;       // the cache's list it waits in (need_plot, ...), or itself
    ListNode line_link;  // the texture line its cell is in
    GlyphNode* left;
    GlyphNode* right;
    uint32_t code;  // code, face and size are the tree's key
    uint16_t face;
    uint16_t size;
    uint8_t flags;  // CompleteTextureCache clears kRequested and kDrawn; a cell unused since the plot before is reused
    uint8_t color;
    uint8_t line_kind;
    uint8_t line;
    uint32_t lock_group;
    uint8_t cell[0x18];  // the cell's place and the glyph's metrics
};
static_assert(offsetof(GlyphNode, line_link) == 0x10);
static_assert(offsetof(GlyphNode, left) == 0x20);
static_assert(offsetof(GlyphNode, code) == 0x30);
static_assert(offsetof(GlyphNode, face) == 0x34);
static_assert(offsetof(GlyphNode, size) == 0x36);
static_assert(offsetof(GlyphNode, flags) == 0x38);
static_assert(offsetof(GlyphNode, lock_group) == 0x3c);
static_assert(sizeof(GlyphNode) == 0x58);

struct GlyphTreeMap {
    GlyphNode* root;
    GlyphNode* free;
    uint8_t _unk_10[0x10];
};
static_assert(sizeof(GlyphTreeMap) == 0x20);

struct TextureCache {
    static constexpr uint32_t kFontNameSize = 0x32;

    uint8_t _unk_00[0x18];
    const char* font_names;  // kFontNameSize bytes for each face
    uint8_t _unk_20[0x10];
    GlyphTreeMap glyphs;
    ListNode need_plot;
};
static_assert(offsetof(TextureCache, font_names) == 0x18);
static_assert(offsetof(TextureCache, glyphs) == 0x30);
static_assert(offsetof(TextureCache, need_plot) == 0x50);

}  // namespace nn::font

namespace acnh {

// The text manager the font task updates (FUN_7103a0e240, from the task's calc FUN_7103c890b4 under both of
// FontSystem's locks).
struct FontManager {
    uint8_t _unk_00[0x10];
    nn::font::TextureCache* texture_cache;
    int32_t font_count;
    uint8_t _pad_1c[0x4];
    uint64_t fonts;          // font_count entries of 0x48, a ScalableFont at +0x10 (re-registered after a reset)
    uint64_t plot_thread;    // "UpdateTextureCacheThread"
    uint64_t pending;        // text boxes waiting for glyphs, emptied each update
    uint32_t generation;     // up after each plot and reset: text boxes older than it register their glyphs again
    bool plot_requested;
    bool plot_in_flight;     // the plot thread may be drawing glyphs: the cache is not reset while it is set
    bool reset_requested;    // the next update resets the texture cache and bumps the generation
};
static_assert(offsetof(FontManager, texture_cache) == 0x10);
static_assert(offsetof(FontManager, font_count) == 0x18);
static_assert(offsetof(FontManager, fonts) == 0x20);
static_assert(offsetof(FontManager, plot_thread) == 0x28);
static_assert(offsetof(FontManager, generation) == 0x38);
static_assert(offsetof(FontManager, plot_requested) == 0x3c);
static_assert(offsetof(FontManager, plot_in_flight) == 0x3d);
static_assert(offsetof(FontManager, reset_requested) == 0x3e);

}  // namespace acnh

namespace itype {

// A font file loaded in memory (FS_load_font's LFNT); its TTF reader is embedded at +0x68 (ttf points to it).
struct Ttf;
struct Lfnt {
    uint8_t _unk_00[0x10];
    uint64_t data;  // the font file as loaded (LoadFont's data)
    uint8_t _unk_18[0x20];
    Ttf* ttf;
    uint8_t _unk_40[0x10];
    Lfnt* next;     // the server's list of loaded fonts
};
static_assert(offsetof(Lfnt, data) == 0x10);
static_assert(offsetof(Lfnt, ttf) == 0x38);
static_assert(offsetof(Lfnt, next) == 0x50);

// The TrueType reader (sdk load_ttf 0x71003ac2d0, ttf_read_buf 0x71003abd70): head, hhea, maxp and the other small
// tables are copies made at load; cmap and loca are read through pointers into the file, glyf, hmtx and kern at
// offsets from its base, on every use.
struct Ttf {
    uint8_t _unk_00[0x8];
    uint64_t base;  // the file's first byte
    uint8_t _unk_10[0x40];
    uint64_t cmap;  // base + the cmap table's offset
    uint8_t _unk_58[0x38];
    uint64_t loca;  // base + the loca table's offset
};
static_assert(offsetof(Ttf, base) == 0x08);
static_assert(offsetof(Ttf, cmap) == 0x50);
static_assert(offsetof(Ttf, loca) == 0x90);

// A font at one size (SFNT): the glyph cache's entries belong to one (delete_fs_cache sdk 0x710037f9e0).
struct Sfnt {
    Lfnt* lfnt;
    uint8_t _unk_08[0x118];
    Sfnt* next;
};
static_assert(offsetof(Sfnt, next) == 0x120);

// The engine's fonts (FS+0x80): sfnt list and lfnt list (kill_fntset sdk 0x71003ae6a0).
struct Server {
    uint8_t _unk_00[0x8];
    Sfnt* sfnts;
    Lfnt* lfnts;
};
static_assert(offsetof(Server, sfnts) == 0x08);
static_assert(offsetof(Server, lfnts) == 0x10);

// nn::fontll::ScalableFontEngine: iType's FS_STATE, 0xb8 bytes (the TextureCache's NoPlot engines are 0xb8 apart).
struct Engine {
    uint8_t _unk_00[0x48];
    int32_t error;   // FS_get_error; delete_fs_cache sets 0x262 when an entry is still held
    uint8_t _unk_4c[0x34];
    Server* server;
    uint8_t _unk_88[0x30];
};
static_assert(offsetof(Engine, error) == 0x48);
static_assert(offsetof(Engine, server) == 0x80);
static_assert(sizeof(Engine) == 0xb8);

}  // namespace itype
