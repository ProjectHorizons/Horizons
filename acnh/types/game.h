// The game's own classes. The names of the unnamed ones are descriptions.
#pragma once

#include <cstddef>
#include <cstdint>

#include "lp.h"
#include "nn.h"
#include "sead.h"

namespace acnh {

// What a touch node runs on an event: vtable[4](delegate, the touch's position)
struct TouchEvent {
    const uint64_t* const* delegate;
    uint8_t _unk_8[0x28];
};
static_assert(sizeof(TouchEvent) == 0x30);

// A node of guiTouchManager's touch tree
struct TouchNode {
    TouchNode* parent;
    TouchNode* first_child;
    TouchNode* prev_sibling;
    TouchNode* next_sibling;
    nn::ui2d::Pane* pane;  // hit only while it is visible with some alpha, up through its parents
    nn::ui2d::Pane* clip_pane;
    float rect[4];  // x0, y0, x1, y1 in screen pixels, from the pane
    float clip_rect[4];

    // 0x1 enabled: hit-tested along with what is under it (a hit on a disabled one plays Decide_Invalid); 0x2 left out
    // of hit tests with what is under it; 0x4 its touch is down; 0x8 grabbed by a press until it is released; 0x10 the
    // touch is on it; 0x20 hit anywhere; 0x40 takes its parent's clip_pane as it is attached; 0x100 a touch sliding
    // onto it grabs it, not only a press; 0x200 tested alone even when disabled
    uint16_t flags;

    // While grabbed and on it, on_repeat runs on the repeat_delay-th frame and then every repeat_interval frames
    uint8_t repeat_frames;
    uint8_t repeat_delay;
    uint8_t repeat_interval;

    uint8_t _unk_55[0xb];
    TouchEvent on_press;
    TouchEvent on_release;
    TouchEvent on_enter;  // with on_press, as the touch comes onto it
    TouchEvent on_click;  // released while on it
    TouchEvent on_leave;  // slid off while grabbed (TouchUnselect)
    TouchEvent on_hold;  // each frame while grabbed
    TouchEvent on_repeat;
    TouchEvent on_drag_start;
    TouchEvent on_drag_end;  // released while dragging, at the touch's end position
    float press_pos[2];

    // 0: a drag goes to the nearest parent that has one; 1 vertical, 2 horizontal, others any way. It starts once the
    // touch is 16 pixels from press_pos
    int32_t drag_mode;

    bool tracking;  // pressed, press_pos taken, not dragging yet
    bool dragging;
    bool drag_at_once;
};
static_assert(offsetof(TouchNode, prev_sibling) == 0x10);
static_assert(offsetof(TouchNode, pane) == 0x20);
static_assert(offsetof(TouchNode, rect) == 0x30);
static_assert(offsetof(TouchNode, clip_rect) == 0x40);
static_assert(offsetof(TouchNode, flags) == 0x50);
static_assert(offsetof(TouchNode, repeat_interval) == 0x54);
static_assert(offsetof(TouchNode, on_press) == 0x60);
static_assert(offsetof(TouchNode, on_leave) == 0x120);
static_assert(offsetof(TouchNode, on_drag_end) == 0x1e0);
static_assert(offsetof(TouchNode, press_pos) == 0x210);
static_assert(offsetof(TouchNode, drag_mode) == 0x218);
static_assert(offsetof(TouchNode, drag_at_once) == 0x21e);
static_assert(sizeof(TouchNode) == 0x220);

// A touch the manager follows
struct TouchSlot {
    uint32_t finger_id;  // -1: free
    uint8_t down;
    uint8_t pressed;  // went down this sample
    uint8_t released;  // went up this sample
    uint8_t ended;  // the button it grabbed takes the click, then it is cleared
    float pos[2];  // -FLT_MAX: none
    float prev_pos[2];
    float start_pos[2];
    float end_pos[2];
    float delta[2];
    TouchNode* grabbed;
    TouchNode* hit;  // the node under it
};
static_assert(offsetof(TouchSlot, ended) == 0x7);
static_assert(offsetof(TouchSlot, delta) == 0x28);
static_assert(offsetof(TouchSlot, grabbed) == 0x30);
static_assert(offsetof(TouchSlot, hit) == 0x38);

struct GuiTouchManager {
    bool drag_at_once;  // a press starts a drag at once, as one does while another touch drags
    bool disabled;  // update does nothing
    uint8_t _unk_2[0x2];
    int32_t slot_count;
    TouchSlot* slots[16];  // slot_count of them; at most 16 are read
    TouchNode roots[2];  // the tree's two layers; the hit test takes the second, the windows, while it has nodes
};
static_assert(offsetof(GuiTouchManager, slots) == 0x8);
static_assert(offsetof(GuiTouchManager, roots) == 0x88);

// The editor's pen. The game has a touch reader for it (main+2fb0630, which keeps `rect`), shared with the bulletin
// board's handwriting, but makes the buffer it reads into for the bulletin board only.
struct CanvasCursor {
    const uint64_t* vtable;
    uint8_t _unk_8[0x14];
    float pos[2];  // in the canvas, 0 to 1, y up
    uint8_t _unk_24[0x18];
    float rect[4];  // of the canvas's view: left, bottom, right, top in layout units; 0: not known yet
    float zoom;
    uint8_t _unk_50[0x4];
    float centre[2];  // the view's, in the canvas
};
static_assert(offsetof(CanvasCursor, pos) == 0x1c);
static_assert(offsetof(CanvasCursor, rect) == 0x3c);
static_assert(offsetof(CanvasCursor, zoom) == 0x4c);
static_assert(offsetof(CanvasCursor, centre) == 0x54);

struct DesignTool {
    const uint64_t* vtable;  // [12]: whether the pen moves with it
};

struct DesignEdit {
    uint8_t _unk_0[0x8f8];
    uint32_t tool;
    DesignTool* tools[19];
};
static_assert(offsetof(DesignEdit, tools) == 0x900);

struct MyDesignEditCanvasCtrl {
    const uint64_t* vtable;
    uint8_t _unk_8[0x268];
    CanvasCursor* cursor;
    uint8_t _unk_278[0x10];
    DesignEdit* edit;
    uint8_t _unk_290[0x5e];
    bool active;
    uint8_t _unk_2ef[0x101];
    bool draw;  // set on each frame A is held (main+300ab74), cleared after the canvas took it
};
static_assert(offsetof(MyDesignEditCanvasCtrl, cursor) == 0x270);
static_assert(offsetof(MyDesignEditCanvasCtrl, edit) == 0x288);
static_assert(offsetof(MyDesignEditCanvasCtrl, active) == 0x2ee);
static_assert(offsetof(MyDesignEditCanvasCtrl, draw) == 0x3f0);

// A page of the game's UI: what its buttons run
struct ViewPage {
    const uint64_t* vtable;
    uint8_t _unk_8[0x460];
    int32_t delegates_per_event;
    int32_t event_count;
    sead::Delegate* delegates;  // delegates_per_event for each event
};
static_assert(offsetof(ViewPage, delegates_per_event) == 0x468);
static_assert(offsetof(ViewPage, delegates) == 0x470);

// An item of a ScrollBtnListCtrl
struct Button {
    uint8_t _unk_0[0x218];
    Lp::UI::FocusNode* focus_node;
};
static_assert(offsetof(Button, focus_node) == 0x218);

// game::UISys::ScrollBtnListCtrl, the list of every page that scrolls; game::UI::AppScrollBtnListCtrl adds to it. Its
// rows are lines: columns in a list that scrolls sideways
struct ScrollBtnListCtrl {
    enum : int32_t { kPlay = 2 };  // state: shown and taking input
    enum : int32_t { kMoveLine = 2, kMovePage = 3 };  // move_kind
    enum : int32_t { kStill = 2 };  // scroll_direction
    enum : uint8_t { kLoops = 2 };  // flags

    const uint64_t* vtable;
    uint8_t _unk_8[0x200];
    int32_t button_count;
    uint8_t _unk_20c[0x4];
    Button** buttons;
    uint8_t _unk_218[0x80];
    int32_t state;
    uint8_t _unk_29c[0x4c];
    int32_t line_size;  // items in a line
    uint8_t _unk_2ec[0x20];
    int32_t vertical;  // 0: it scrolls sideways
    uint8_t _unk_310[0xbc];
    int32_t item_count;
    uint8_t _unk_3d0[0x18];
    uint8_t flags;
    uint8_t _unk_3e9[0x3];

    // What to do at its next update (main+375fd8c), then cleared
    int32_t move_kind;
    int32_t move_direction;  // 0 up, 1 down
    int32_t move_by;  // lines; of a page move with move_alternate, the item the cursor goes to
    bool move_alternate;

    uint8_t _unk_3f9[0x1f];
    int32_t scroll_direction;
    uint8_t _unk_41c[0x4];
    int32_t scroll_to;  // the first line once it is there
    float scroll_at;  // lines done, of scroll_by
    float scroll_by;
    uint8_t _unk_42c[0x4];
    int32_t first_line;
    int32_t max_first_line;
    uint8_t _unk_438[0x8];
    int32_t focused_line;
    int32_t focused_column;
    uint8_t _unk_448[0x38];
    struct {
        Lp::UI::KeyHandler* handler;
        void* listener;
    } keys[6];  // up, down, left, right, the page's two
};
static_assert(offsetof(ScrollBtnListCtrl, button_count) == 0x208);
static_assert(offsetof(ScrollBtnListCtrl, buttons) == 0x210);
static_assert(offsetof(ScrollBtnListCtrl, state) == 0x298);
static_assert(offsetof(ScrollBtnListCtrl, line_size) == 0x2e8);
static_assert(offsetof(ScrollBtnListCtrl, vertical) == 0x30c);
static_assert(offsetof(ScrollBtnListCtrl, item_count) == 0x3cc);
static_assert(offsetof(ScrollBtnListCtrl, flags) == 0x3e8);
static_assert(offsetof(ScrollBtnListCtrl, move_kind) == 0x3ec);
static_assert(offsetof(ScrollBtnListCtrl, move_alternate) == 0x3f8);
static_assert(offsetof(ScrollBtnListCtrl, scroll_direction) == 0x418);
static_assert(offsetof(ScrollBtnListCtrl, scroll_to) == 0x420);
static_assert(offsetof(ScrollBtnListCtrl, scroll_by) == 0x428);
static_assert(offsetof(ScrollBtnListCtrl, first_line) == 0x430);
static_assert(offsetof(ScrollBtnListCtrl, focused_line) == 0x440);
static_assert(offsetof(ScrollBtnListCtrl, keys) == 0x480);

// The physics singleton (game.cpp)
struct Phive {
    uint8_t _unk_0[0x8];
    void* system;  // null until it is built
};

// What the engine's clear on bind keeps (diag.cpp)
struct ClearBuffer {
    uint32_t _unk_0;
    uint32_t flags;  // 2: cleared this frame
    uint8_t _unk_8[0x18];
};
static_assert(sizeof(ClearBuffer) == 0x20);

struct ClearTarget {
    uint8_t _unk_0[0x368];
    uint32_t buffer_count;
    uint32_t _pad_36c;
    ClearBuffer* buffers;
    uint8_t _unk_378[0x62];
    uint16_t base_index;
    uint8_t _unk_3dc[0x1ec];
    uint32_t flags;
};
static_assert(offsetof(ClearTarget, buffers) == 0x370);
static_assert(offsetof(ClearTarget, base_index) == 0x3da);
static_assert(offsetof(ClearTarget, flags) == 0x5c8);

struct ClearContext {
    uint8_t _unk_0[0x58];
    uint32_t buffer_index;  // from ClearTarget::base_index
};

// What the camp's amiibo scan asks before it scans (main+3365d00)
struct AmiiboReader {
    uint8_t _unk_0[0xc28];
    bool ready;  // set once a request went through; then the gate (main+33f5208) returns 1 without asking again
};
static_assert(offsetof(AmiiboReader, ready) == 0xc28);

// The camp scene's state that runs the amiibo gate (main+33f5208, from State_71033EF3D8)
struct CampAmiiboScene {
    uint8_t _unk_0[0x1c1d8];
    AmiiboReader reader;
};
static_assert(offsetof(CampAmiiboScene, reader) == 0x1c1d8);

// The play report thread (a sead::Thread, vtable main+4aa8798). Reports queue in a ring; its 'save' message
// (main+3e29e74) hands each one to nn::prepo, then clears flags 0x1 (main+3e29d40).
struct PlayReportThread {
    uint8_t _unk_0[0x118];
    int32_t written;  // ring index of the next report queued
    int32_t taken;    // and of the next one handed on
    uint32_t flags;   // 0x1 reports queued
};
static_assert(offsetof(PlayReportThread, written) == 0x118);
static_assert(offsetof(PlayReportThread, taken) == 0x11c);
static_assert(offsetof(PlayReportThread, flags) == 0x120);

// Owns the play report thread (sInstance at main+5a05628)
struct PlayReportMgr {
    uint8_t _unk_0[8];
    PlayReportThread* thread;
    uint8_t _unk_10[8];
    int64_t wait_from;  // system tick the last wait for the thread started (main+3e26e50)
    uint8_t _unk_20[0x90];
    uint32_t flags;  // 0x4 reports kept (main+3e29d40), 0x10 a wait is on (main+3e26e50)
};
static_assert(offsetof(PlayReportMgr, thread) == 0x8);
static_assert(offsetof(PlayReportMgr, wait_from) == 0x18);
static_assert(offsetof(PlayReportMgr, flags) == 0xb0);

// What ActorMgr's spawn (main+6402e0: manager, this, 0, 1) makes an actor with; it copies it, and each actor keeps its own
struct ActorSpawn {
    uint32_t parent;
    uint32_t profile;  // 0x37, the system flow launcher; filled for it as the GrowUp selector (main+61b680) does
    float position[3];
    float scale;
    uint32_t angle;
    // The launcher's first state. 1: start the flow, or cCheck first when flags bit 0 is set
    uint32_t mode;
    // The launcher's bit 0 with mode 1: cCheck waits for the player and holds them with a PlayerControlLockMgr lock, and
    // cWaitEndFlow lets go
    uint32_t flags;
    uint8_t _unk_24[0xc];
    sead::FixedSafeString<char, 128> name;  // the launcher's: "<file>/<entry>"
    uint32_t _unk_c8;                       // the launcher's: 7
    uint8_t _unk_cc[0xc];
};
static_assert(offsetof(ActorSpawn, position) == 0x8 && offsetof(ActorSpawn, scale) == 0x14);
static_assert(offsetof(ActorSpawn, angle) == 0x18 && offsetof(ActorSpawn, mode) == 0x1c);
static_assert(offsetof(ActorSpawn, name) == 0x30 && offsetof(ActorSpawn, _unk_c8) == 0xc8 && sizeof(ActorSpawn) == 0xd8);

// The software keyboard's results, [main+5639190]->data
struct SoftwareKeyboardData {
    uint8_t _unk_0[0x940];
    // What was typed: NetFindSessionVillage('cPassword') searches with it as the Dodo Code (main+c73428, main+1c4c4e0)
    sead::WBufferedSafeString text;
};
static_assert(offsetof(SoftwareKeyboardData, text) == 0x940);

struct SoftwareKeyboardMgr {
    uint8_t _unk_0[0x28];
    SoftwareKeyboardData* data;
};
static_assert(offsetof(SoftwareKeyboardMgr, data) == 0x28);

// The software keyboard's USB keyboard input, read each frame by main+31e65e0 (through nn::hid::GetKeyboardState)
struct SoftwareKeyboardKeys {
    uint8_t _unk_0[0x16db];
    // Set by the keyboard layout's opening state once the keyboard is in (main+3220ea0), clear while it is closed or
    // closing (runtime trace): main+31e65e0 turns keys into the text entry's events only while it is set.
    bool text_entry;
};
static_assert(offsetof(SoftwareKeyboardKeys, text_entry) == 0x16db);

struct SoftwareKeyboardLayout {
    uint8_t _unk_0[0x17f8];
    SoftwareKeyboardKeys* keys;  // main+3202ac0
};
static_assert(offsetof(SoftwareKeyboardLayout, keys) == 0x17f8);

// [main+5255a60] (main+3220ea0, main+31e74e0)
struct SoftwareKeyboardLayoutMgr {
    uint8_t _unk_0[0x20];
    SoftwareKeyboardLayout* layout;
};
static_assert(offsetof(SoftwareKeyboardLayoutMgr, layout) == 0x20);

// The online session (State_7101C41828). The values below were read on a host and a visitor (two instances, 3.0.3).
struct NetSessionManager {
    uint8_t _unk_0[0x380];
    uint32_t state;  // its state machine's; 3: ready to create or search a session (main+1c4c290)
    uint8_t _unk_384[0x5c];
    uint32_t phase;    // 7 hosting, 0x10 on someone else's island (main+1cbecb8 sets it once joined)
    uint32_t hosting;  // 1 while the player's gate takes visitors
    uint8_t _unk_3e8[0x6c0];
    uint32_t gate;  // what kind of gate (main+4851cd8 names them): 4 anyone with the Dodo Code, 5 friends, 6 best friends
};
static_assert(offsetof(NetSessionManager, state) == 0x380);
static_assert(offsetof(NetSessionManager, phase) == 0x3e0);
static_assert(offsetof(NetSessionManager, hosting) == 0x3e4);
static_assert(offsetof(NetSessionManager, gate) == 0xaa8);

struct NetSession {
    uint8_t _unk_0[0x476];
    uint8_t player_count;  // the host included: NetHasVisitor (main+f6eca4) is player_count > 1
};
static_assert(offsetof(NetSession, player_count) == 0x476);

// [main+527d558]
struct NetSingleton {
    NetSession* session;
    uint8_t _unk_8[8];
    NetSessionManager* manager;
    uint8_t _unk_18[0x68];
    uint32_t online;  // & ~1 is 2 while connected (main+f6eca4)
};
static_assert(offsetof(NetSingleton, manager) == 0x10);
static_assert(offsetof(NetSingleton, online) == 0x80);

// How far the world bends away from the camera: main+1564334 bends each point before it projects it.
struct WorldCurve {
    uint8_t _unk_0[0x38];
    float offset;  // added to z
    float blend;   // 0 flat, 1 fully bent
    float angle;   // degrees the world turns over 160 units of z
};
static_assert(offsetof(WorldCurve, offset) == 0x38);
static_assert(offsetof(WorldCurve, blend) == 0x3c);
static_assert(offsetof(WorldCurve, angle) == 0x40);

// [main+5131900]
struct WorldCurveOwner {
    uint8_t _unk_0[0x78];
    WorldCurve* curve;
};
static_assert(offsetof(WorldCurveOwner, curve) == 0x78);

// The house's decorating mode, as its cursor move (main+13ce120) reads it; the Switch 2 Edition's is laid out alike.
struct InteriorEdit {
    uint8_t _unk_0[0x378];
    int32_t mode;  // 3 floor, 4 wall, 5 ceiling
    uint8_t _unk_37c[0x44];
    int32_t state;
    uint8_t _unk_3c4[0x218];
    // Its input's actions (0x37, a bit each) as the input fill (main+13f6c90) sets them: the ones main+13d395c tests,
    // and a second set the fill writes alongside
    uint32_t action_bits[2];
    uint32_t action_bits2[2];
    uint8_t _unk_5ec[0xec];
    float stick[2];  // the stick that moves the cursor
    uint8_t _unk_6e0[0x40];
    uint8_t held_item[0x248];  // the held item, main+13eed1c's first argument (main+13ce64c): only its address is used
    // The selected items (main+13ce6c4): a list through `selected_next`, each item's node `selected_node` bytes in
    uint64_t selected_prev, selected_next;
    uint32_t _unk_978;
    int32_t selected_node;
    uint8_t _unk_980[0xbc];
    float cursor[3];  // where the cursor is in the room; on a wall: along it, unused, down from the ceiling
    uint8_t _unk_a48[0xa0];
    float clamp_correction[3];  // what the cursor clamp took off the move: clamped minus asked (main+13cedd8)
    int32_t clamp_frames;       // frames the clamp has held the cursor (main+13cedf0)
    uint8_t _unk_af8[0x30];
    int32_t surface;  // 2..5 the walls, a quarter turn of the camera each (main+13ce120)
};
static_assert(offsetof(InteriorEdit, mode) == 0x378);
static_assert(offsetof(InteriorEdit, state) == 0x3c0);
static_assert(offsetof(InteriorEdit, action_bits) == 0x5dc);
static_assert(offsetof(InteriorEdit, action_bits2) == 0x5e4);
static_assert(offsetof(InteriorEdit, stick) == 0x6d8);
static_assert(offsetof(InteriorEdit, held_item) == 0x720);
static_assert(offsetof(InteriorEdit, selected_next) == 0x970);
static_assert(offsetof(InteriorEdit, selected_node) == 0x97c);
static_assert(offsetof(InteriorEdit, cursor) == 0xa3c);
static_assert(offsetof(InteriorEdit, clamp_correction) == 0xae8);
static_assert(offsetof(InteriorEdit, clamp_frames) == 0xaf4);
static_assert(offsetof(InteriorEdit, surface) == 0xb28);

// Where main+13c7f10 finds the house room the editor's walls belong to: [main+4ab2720]
struct LayoutOwner {
    uint8_t _unk_0[0x330];
    uint64_t layout;      // none: the default room info
    uint32_t layout_key;  // looked up in [main+4ab2640] (its vtable slot 3) for the name to hash
};
static_assert(offsetof(LayoutOwner, layout) == 0x330);
static_assert(offsetof(LayoutOwner, layout_key) == 0x338);

// main+54c04a0, or [main+4ac3a80] when that name hashes to 0x758f7eaf (main+13c7f68)
struct RoomInfo {
    uint8_t _unk_0[0x38];
    uint32_t room;  // the wall functions' third argument (main+143e6b0, main+143e900)
};
static_assert(offsetof(RoomInfo, room) == 0x38);

// [main+4ca7238], the island's weather (modkit's types.Env), in the save as it is in memory (+0x651f0 is its
// SaveWeather). There from the first frame with the game's defaults: hemisphere 0, and UpdateTime and UniqId filled, so
// neither tells; the save replaces them in Boot, before the title (as seen in a runtime dump)
struct Env {
    uint8_t _unk_0[0x65204];
    uint32_t hemisphere;  // SaveWeather.WeatherArea: 0 north, 1 south (snow in July, by the SeasonCalendar's Snow_S)
};
static_assert(offsetof(Env, hemisphere) == 0x65204);

// An actor's part that is where it stands
struct ActorBody {
    uint8_t _unk_0[0x278];
    float position[3];
    uint8_t _unk_284[0x28];
    uint32_t angle;  // about y, a whole turn is 2^32
};
static_assert(offsetof(ActorBody, position) == 0x278 && offsetof(ActorBody, angle) == 0x2ac);

struct ActorStateMachine {
    uint8_t _unk_0[0x280];
    int32_t state;
};
static_assert(offsetof(ActorStateMachine, state) == 0x280);

struct Actor {
    static constexpr uint8_t kDead = 2;  // flags: deleted, not out of the table yet
    const uint64_t* vtable;
    uint8_t _unk_8[0x58];
    void* look;
    ActorBody* body;
    ActorStateMachine* states;
    uint8_t _unk_78[0x30];
    sead::OffsetList children;
    uint8_t _unk_c0[0x90];
    int32_t load_state;  // 1: its models are in
    uint8_t _unk_154[4];
    ActorSpawn spawn;
    uint32_t handle;
    uint8_t _unk_234[0x14];
    uint8_t flags;
    uint8_t _unk_249[0x2f];
};
static_assert(offsetof(Actor, look) == 0x60 && offsetof(Actor, body) == 0x68 && offsetof(Actor, states) == 0x70);
static_assert(offsetof(Actor, children) == 0xa8 && offsetof(Actor, load_state) == 0x150 && offsetof(Actor, spawn) == 0x158);
static_assert(offsetof(Actor, handle) == 0x230 && offsetof(Actor, flags) == 0x248 && sizeof(Actor) == 0x278);

struct ActorTable {
    uint32_t capacity;
    Actor** actors;  // null where there is none
    uint8_t _unk_10[8];
    Actor** end;
};
static_assert(offsetof(ActorTable, actors) == 0x8 && offsetof(ActorTable, end) == 0x18);

// [main+4b93e08]
struct ActorMgr {
    uint8_t _unk_0[0x1c0];
    ActorTable* actors;
};
static_assert(offsetof(ActorMgr, actors) == 0x1c0);

// [main+4bce818]
struct ModelMgr {
    uint8_t _unk_0[0x10];
    void** pools;  // each a ResourceMgr; the third has the menus'
};
static_assert(offsetof(ModelMgr, pools) == 0x10);

struct SaveItem {
    uint16_t id;
    uint8_t system_param;
    uint8_t additional_param;
    uint32_t free_param;
    bool operator==(const SaveItem&) const = default;
};
static_assert(sizeof(SaveItem) == 0x8);

struct FtrActor {
    Actor base;
    uint8_t _unk_278[0x10];
    SaveItem item;
    uint8_t _unk_290[0x38];
    int32_t cell_x, cell_z;  // of its layer
    uint32_t layer;
};
static_assert(offsetof(FtrActor, item) == 0x288 && offsetof(FtrActor, cell_x) == 0x2c8);
static_assert(offsetof(FtrActor, layer) == 0x2d0);

// The part of FtrActorMgr that makes furniture, one class indoors and one outdoors. The last two are the outdoor one's:
// both set, it makes what its cells have and has no actor (main+13a3d60)
struct FtrActorMgrMode {
    const uint64_t* vtable;
    uint8_t _unk_8[0x278];
    bool rescan_asked;
    bool rescan_seen;
};
static_assert(offsetof(FtrActorMgrMode, rescan_asked) == 0x280);

struct FieldItemGrid {
    const uint64_t* vtable;  // [3] width(), [4] height(), [5] offset(x, z), from `save`
    uint64_t save;
};
static_assert(offsetof(FieldItemGrid, save) == 0x8);

struct FieldItemLayer {
    uint8_t _unk_0[0x10];
    int32_t origin_x, origin_z;
    uint8_t _unk_18[0x10];
    const uint64_t* cells;  // an object's vtable: [0] gives the FieldItemGrid
};
static_assert(offsetof(FieldItemLayer, origin_x) == 0x10 && offsetof(FieldItemLayer, cells) == 0x28);

struct FieldItems {
    uint8_t _unk_0[0xc8];
    struct {
        uint64_t _unk_0;
        FieldItemLayer* layer;
    } layers[8];
};
static_assert(offsetof(FieldItems, layers) == 0xc8);

// [main+509d040]
struct FieldItemMgr {
    uint8_t _unk_0[0x1f8];
    FieldItems* field;  // the island's or the room's
};
static_assert(offsetof(FieldItemMgr, field) == 0x1f8);

struct NpcActor {
    Actor base;
    uint8_t _unk_278[0x288];
    int32_t kind;  // 0: a resident
    uint8_t _unk_504[4];
    int32_t cast;  // its NpcCast
};
static_assert(offsetof(NpcActor, kind) == 0x500 && offsetof(NpcActor, cast) == 0x508);

// [main+4bfae30]
struct Ground {
    uint8_t _unk_0[0x90];
    void* map;  // the island's heights (main+862700), in its rooms too
};
static_assert(offsetof(Ground, map) == 0x90);

// main+52fe348, ten of them: where each resident is to be (main+1f467b0)
struct NpcCast {
    static constexpr int32_t kOut = 0, kAbsent = 1;  // state: has an actor; the manager makes it one
    uint8_t _unk_0[0xae8];
    int32_t state;
    uint8_t _unk_aec[0xb4];
};
static_assert(offsetof(NpcCast, state) == 0xae8 && sizeof(NpcCast) == 0xba0);

// A piece of clothing of a villager's or a player's look, which loads the next one while the last still shows
struct ClothesSlot {
    struct Worn {
        SaveItem item;
        uint8_t _unk_8[0xc];
        uint32_t part;  // its actor, by handle
        uint8_t _unk_18[0x8];
    };
    uint8_t _unk_0[0x10];
    uint32_t at;  // bit 0: which of `worn` shows
    Worn worn[2];
    uint8_t _unk_54[0x80];
    SaveItem wanted;
    const Worn& now() const { return worn[at & 1]; }
};
static_assert(offsetof(ClothesSlot, worn) == 0x14 && sizeof(ClothesSlot::Worn) == 0x20);
static_assert(offsetof(ClothesSlot, wanted) == 0xd4);

}  // namespace acnh
