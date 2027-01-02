// The game's own classes. The names of the unnamed ones are descriptions.
#pragma once

#include <cstddef>
#include <cstdint>

#include "agl.h"
#include "bcsv.h"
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

struct MyDesignEditCanvasCtrlSeq {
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
static_assert(offsetof(MyDesignEditCanvasCtrlSeq, cursor) == 0x270);
static_assert(offsetof(MyDesignEditCanvasCtrlSeq, edit) == 0x288);
static_assert(offsetof(MyDesignEditCanvasCtrlSeq, active) == 0x2ee);
static_assert(offsetof(MyDesignEditCanvasCtrlSeq, draw) == 0x3f0);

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
// The game's small counter: main+165184c and main+1651868 return its value one up or one down, within its limits
// (either order); the caller stores it. Insects, villagers, the player's blends and other actors count frames with it.
struct Counter {
    uint8_t _unk_0[0x8];
    int32_t value;
    int32_t limit_a, limit_b;
};
static_assert(offsetof(Counter, value) == 0x8);

// An actor's body (ActorBody, every actor's +0x68): where it is and which way it faces; its world matrix is made from
// these each update
struct ActorBody {
    uint8_t _unk_0[0x278];
    float position[3];
    float previous[3];  // position as the update began
    uint8_t _unk_290[0x20];
    uint32_t rotation[3];  // x, y (yaw), z, 2^32 a turn
};
static_assert(offsetof(ActorBody, position) == 0x278);
static_assert(offsetof(ActorBody, previous) == 0x284);
static_assert(offsetof(ActorBody, rotation) == 0x2b0);

// What pushes actors out of each other (ColActorComponentObjCheckCylinder)
struct CollisionShape {
    uint8_t _unk_0[0x18];
    uint8_t flags;  // 1: left out of this update's collisions, cleared in every update; 2: pushed in this one
};
static_assert(offsetof(CollisionShape, flags) == 0x18);
struct ActorCollider {
    uint8_t _unk_0[0x278];
    CollisionShape* shape;
};
static_assert(offsetof(ActorCollider, shape) == 0x278);

struct ActorLook;
struct Actor {
    uint64_t vtable;
    uint8_t _unk_8[0x58];
    ActorLook* look;
    ActorBody* body;
    uint8_t _unk_70[0x20];
    ActorCollider* collider;  // null for none
    uint8_t _unk_98[0x150 - 0x98];
    int32_t state;  // 1 once made (main+61cb58); it is in the table from its spawn on
    uint8_t _unk_154[0x248 - 0x154];
    uint32_t flags;  // 2: being removed
    int32_t group;  // by its kind; the actors are updated a group after the other
};
static_assert(offsetof(Actor, look) == 0x60 && offsetof(Actor, body) == 0x68 && offsetof(Actor, group) == 0x24c);
static_assert(offsetof(Actor, collider) == 0x90);
static_assert(offsetof(Actor, state) == 0x150 && offsetof(Actor, flags) == 0x248);

// Where the threads of a stage of the actors' update meet; the last one lets the others go
struct StageEnd {
    uint32_t arrived;
    uint8_t _unk_4[0x34];
    uint32_t threads;
    uint8_t _unk_3c[0xc];
};
static_assert(offsetof(StageEnd, threads) == 0x38 && sizeof(StageEnd) == 0x48);

struct ActorTable {
    uint32_t capacity;
    uint8_t _unk_4[4];
    Actor** actors;  // null for a free place
};
static_assert(offsetof(ActorTable, actors) == 8);

// The actors' update: stages 0, 2 and 3 on three threads, which take the next actor of the list in turn
struct ActorManager {
    static constexpr uint64_t kInstance = 0x4b93e08;  // ActorManager*
    uint8_t _unk_0[0x1c0];
    ActorTable* table;
    uint8_t _unk_1c8[0x274 - 0x1c8];
    int32_t next_actor;
    int32_t actor_count;
    int32_t actor_capacity;
    Actor** actors;  // by group
    uint32_t stage;
    uint8_t _unk_28c[0xbc];
    StageEnd stage_ends[4];
};
static_assert(offsetof(ActorManager, table) == 0x1c0);
static_assert(offsetof(ActorManager, next_actor) == 0x274 && offsetof(ActorManager, actors) == 0x280);
static_assert(offsetof(ActorManager, stage) == 0x288 && offsetof(ActorManager, stage_ends) == 0x348);

// A part of an actor with stages of its own (its state machine, its ground check, a museum fish's action)
struct ActorComponent {
    uint8_t _unk_0[0x48];
    Actor* actor;
};
static_assert(offsetof(ActorComponent, actor) == 0x48);

// What a player pushes a snowball with, and where that puts the player (main+21910b0; read and written by main+217f2d8)
struct SnowBallPush {
    float x, y, z;
    uint32_t yaw;
    float speed;  // out: the ball's, per 1/30 s
    float stick;
    uint32_t stick_angle;
};
static_assert(offsetof(SnowBallPush, yaw) == 0xc);
static_assert(offsetof(SnowBallPush, stick_angle) == 0x18);

// A field insect's action (InsectAction, about 40 kinds), which moves its body
struct InsectAction {
    uint8_t _unk_0[0x48];
    Actor* actor;
    uint8_t _unk_50[0x2b0];
    ActorBody* body;
};
static_assert(offsetof(InsectAction, actor) == 0x48 && offsetof(InsectAction, body) == 0x300);

// An input context (main+2aeee64 builds it, main+2aeef0c updates it each update): a held direction repeats after
// repeat_delay updates, then every repeat_interval. The common one lives all session.
struct InputContext {
    uint8_t _unk_0[0x18];
    int32_t repeat_delay;
    int32_t repeat_interval;
};
static_assert(offsetof(InputContext, repeat_delay) == 0x18);
static_assert(offsetof(InputContext, repeat_interval) == 0x1c);

// A menu page's hold repeat: two counts of 30 Hz frames (the phone home's, main+2e5c8bc, are 6 and 6) and its switch
struct PageRepeat {
    uint8_t _unk_0[0x5c];
    int32_t counts[2];
    bool on;
};
static_assert(offsetof(PageRepeat, counts) == 0x5c && offsetof(PageRepeat, on) == 0x64);

// An item the field throws or drops (tree fruit, rock and balloon drops, a shaken leaf) as FgActorMulti's motion code
// reads it: its record (this + i * 0x120) from +0x278 on (FgActorMulti calc main+10c9ac0, launch and hop main+10caba0)
struct FieldItemMotion {
    uint8_t _unk_0[0xb8];
    float position[3];
    float velocity[3];  // per 30 Hz frame
    uint8_t _unk_d0[0x24];
    float gravity;  // taken off the vertical velocity each 30 Hz frame (a leaf's flutter offset instead)
    uint8_t _unk_f8[0x1a];
    int16_t timer;  // 30 Hz frames left in the hop, rest or flutter
};
static_assert(offsetof(FieldItemMotion, position) == 0xb8);
static_assert(offsetof(FieldItemMotion, gravity) == 0xf4);
static_assert(offsetof(FieldItemMotion, timer) == 0x112);

// A state machine, as its runner (main+3dbb268) reads it and main+3dbaf40 fills in a state
struct StateMachine {
    struct State {
        uint64_t _unk_0;
        uint64_t actor;
        uint64_t enter[2], update[2], exit[2];  // pointers to member (pointer, adjustment)
    };
    uint8_t _unk_0[0xc];
    uint32_t frames;  // updates its state has run
    uint8_t _unk_10[0x18];
    uint32_t count;
    State* states;
};
static_assert(sizeof(StateMachine::State) == 0x40 && offsetof(StateMachine::State, update) == 0x20);
static_assert(offsetof(StateMachine, frames) == 0xc);
static_assert(offsetof(StateMachine, count) == 0x28 && offsetof(StateMachine, states) == 0x30);
// An actor's component with one (+0x70 of the player; its update main+66acfc)
struct StateComponent {
    uint8_t _unk_0[0x278];
    StateMachine machine;
};
static_assert(offsetof(StateComponent, machine) == 0x278);
// A villager's, updated by main+1d5883c
struct VillagerStateComponent {
    uint8_t _unk_0[0x278];
    StateMachine machine;
    uint8_t _unk_2b0[0xa8];
    Actor* actor;
};
static_assert(sizeof(StateMachine) == 0x38 && offsetof(VillagerStateComponent, actor) == 0x358);

// The player actor, as far as the hooks read it: the fishing lure's target, kept in fixed point (x and z in 1/1000,
// y in 1/4) and drifted with the water by main+23b46a4 while the lure waits for a bite
#pragma pack(push, 1)
struct LureTarget {
    int32_t x;
    int16_t y;
    int32_t z;
};
#pragma pack(pop)
struct PlayerActor {
    uint8_t _unk_0[0xed4];
    uint32_t pressed;  // the buttons that went down in this update
    uint64_t pressed_actions;  // a bit for each action asked for in this update, as others see it (main+246a4b8)
    uint8_t _unk_ee0[0x8cc];
    bool input_locked;  // others see none
    uint8_t _unk_17ad[0x153];
    LureTarget lure_target;
    uint8_t _unk_190a[0x2fa];
    uint32_t state_frames;  // updates its state has run, counted up after each (each state's wrapper, main+22b1f60)
    uint8_t _unk_1c08[0x2e0];
    uint8_t index;  // of the 8 players (main+2216f04)
};
static_assert(offsetof(PlayerActor, pressed) == 0xed4 && offsetof(PlayerActor, pressed_actions) == 0xed8);
static_assert(offsetof(PlayerActor, input_locked) == 0x17ac);
static_assert(offsetof(PlayerActor, lure_target) == 0x1900);
static_assert(offsetof(PlayerActor, state_frames) == 0x1c04 && offsetof(PlayerActor, index) == 0x1ee8);
static_assert(offsetof(PlayerActor, lure_target) + offsetof(LureTarget, z) == 0x1906);

// The system behind linked effects (and, a second one, sounds): the delay before one starts goes down by step each
// update (main+3ae77a4, its only reader), 1 as created (main+3aeb24c)
struct XLinkSystem {
    uint8_t _unk_0[0x88];
    float step;
};
static_assert(offsetof(XLinkSystem, step) == 0x88);

// The UI's singleton (sInstance main+59eaba8, created at main+3a1eba0): the step its layout animations and controls
// take each update, 1 as created and read live (main+3a1e554)
struct UiSystem {
    uint8_t _unk_0[0x408];
    float step;
};
static_assert(offsetof(UiSystem, step) == 0x408);

// The parameter sets by id (main+241e98c(id) looks one up; the pointer to it at main+4ab2f58). Id 1 is the player's
// tuning (PlayerActor's set, made by main+225e000); until it is there the getter falls back to a default one built
// in place at main+53f1368.
struct ParamRegistry {
    struct Entry {
        agl::utl::ParamSet* set;
        uint64_t _unk_8;
    } entries[0xec];
};
static_assert(sizeof(ParamRegistry::Entry) == 0x10);

// The island map's draw list (FieldUnitMapDrawer+0xa68): the field units its draw (main+145d560) adds to the map
// texture this update, those flagged as changed in it
struct MapDrawList {
    uint8_t _unk_0[0x3c];
    int32_t count;
};
static_assert(offsetof(MapDrawList, count) == 0x3c);

// What ActorMgr's spawn (main+6402e0: manager, params, 0, 1) takes to start a system flow, the launcher actor; it
// copies them. Filled as the GrowUp selector (main+61b680) fills them for System_GrowUp/<entry>.
struct SystemFlowLauncherParams {
    uint8_t _unk_0[4];
    uint32_t profile;  // 0x37, the system flow launcher
    uint8_t _unk_8[0xc];
    float _unk_14;     // 1.0
    uint8_t _unk_18[4];
    // The launcher's first state. 1: start the flow, or cCheck first when flags bit 0 is set
    uint32_t mode;
    // Bit 0 with mode 1: cCheck waits for the player and holds them with a PlayerControlLockMgr lock, and
    // cWaitEndFlow lets go
    uint32_t flags;
    uint8_t _unk_24[0xc];
    sead::FixedSafeString<char, 128> flow;  // "<file>/<entry>"
    uint32_t _unk_c8;  // 7
    uint8_t _unk_cc[0xc];
};
static_assert(offsetof(SystemFlowLauncherParams, profile) == 0x4);
static_assert(offsetof(SystemFlowLauncherParams, _unk_14) == 0x14);
static_assert(offsetof(SystemFlowLauncherParams, mode) == 0x1c);
static_assert(offsetof(SystemFlowLauncherParams, flags) == 0x20);
static_assert(offsetof(SystemFlowLauncherParams, flow) == 0x30);
static_assert(offsetof(SystemFlowLauncherParams, _unk_c8) == 0xc8);
static_assert(sizeof(SystemFlowLauncherParams) == 0xd8);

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

struct NetSingleton {
    static constexpr uint64_t kInstance = 0x527d558;  // NetSingleton*
    NetSession* session;
    uint8_t _unk_8[8];
    NetSessionManager* manager;
    uint8_t _unk_18[0x68];
    uint32_t online;
    bool connected() const { return (online & ~1u) == 2; }  // main+f6eca4
};
static_assert(offsetof(NetSingleton, manager) == 0x10);
static_assert(offsetof(NetSingleton, online) == 0x80);

// The wipe or fade between scenes (its states: main+2d2c298's)
struct FaderSeq {
    static constexpr int32_t kClosed = 3;  // the picture is covered: the closing animation has ended (main+2d2c720)
    uint8_t _unk_0[0x1b0];
    int32_t state;  // 1 idle, 2 closing, 3 closed, 4 opening
    uint8_t _unk_1b4[0x320 - 0x1b4];
    int32_t open_kind, close_kind;  // which wipe or fade
    uint8_t _unk_328[0x350 - 0x328];
    int32_t hold;
};
static_assert(offsetof(FaderSeq, state) == 0x1b0 && offsetof(FaderSeq, open_kind) == 0x320);
static_assert(offsetof(FaderSeq, close_kind) == 0x324 && offsetof(FaderSeq, hold) == 0x350);

// The scene manager's fader
struct UiSceneFader {
    static constexpr uint64_t kInstance = 0x5594df8;  // UiSceneFader*
    uint8_t _unk_0[8];
    FaderSeq* seq;
    int32_t keep;  // not 0: held closed, by an event or as a scene starts (main+2812664)
};
static_assert(offsetof(UiSceneFader, seq) == 8 && offsetof(UiSceneFader, keep) == 0x10);

// Lp's sound manager
struct TimedFader {
    uint8_t _unk_0[8];
    float value, next, target;
    float rate;  // a second
};
static_assert(offsetof(TimedFader, value) == 8 && offsetof(TimedFader, rate) == 0x14);
struct SoundMgr {
    static constexpr uint64_t kInstance = 0x59ed888;  // SoundMgr*
    uint8_t _unk_0[0x7e0];
    TimedFader* fader;  // the volume of a scene's sounds: 1 as it starts, to 0 as it is left
};
static_assert(offsetof(SoundMgr, fader) == 0x7e0);

// An event flow's action (EventFlowActionWaitFrame and the others)
struct EventFlowAction {
    static constexpr int32_t kDone = 1;
    uint8_t _unk_0[0xb0];
    int32_t state;
};
static_assert(offsetof(EventFlowAction, state) == 0xb0);

// FtrActorMgrModeOutdoor: makes the furniture around the camera
struct OutdoorFurniture {
    uint8_t _unk_0[0x16e50];
    int32_t scans_left;  // 10 once RequestRecreateFtr is taken, one less per update: each makes what is still missing
};
static_assert(offsetof(OutdoorFurniture, scans_left) == 0x16e50);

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
    uint8_t _unk_3c4[0x210];
    uint8_t input[8];  // what the input fill gets (main+13c4968)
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
static_assert(offsetof(InteriorEdit, input) == 0x5d4);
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

// The stage in play ("MainField", "Boot", "InvalidStage", ...)
struct Stage {
    static constexpr uint64_t kCurrent = 0x54cdaf8;
    static constexpr uint64_t kDefault = 0x54c04a0;  // read in its place while the scene is not a stage
    sead::SafeString name;
    uint8_t _unk_10[0x28];
    uint32_t hash;  // MurmurHash3 of its name
};
static_assert(offsetof(Stage, hash) == 0x38);

// [main+4ca7238], the island's weather (modkit's types.Env), in the save as it is in memory (+0x651f0 is its
// SaveWeather). There from the first frame with the game's defaults: hemisphere 0, and UpdateTime and UniqId filled, so
// neither tells; the save replaces them in Boot, before the title (as seen in a runtime dump)
struct Env {
    uint8_t _unk_0[0x65204];
    uint32_t hemisphere;  // SaveWeather.WeatherArea: 0 north, 1 south (snow in July, by the SeasonCalendar's Snow_S)
};
static_assert(offsetof(Env, hemisphere) == 0x65204);

// The units that draw picks from (its fifth argument +0x3e8, main+145d5c8): a unit flagged 0x80 at +0xa changed in
// this update, and is added unless its material's flags have 0x2000
struct MapUnitMaterials {
    uint8_t _unk_0[0x10];
    const uint32_t* flags;  // by material
};
struct MapUnitResource {
    uint8_t _unk_0[0x70];
    MapUnitMaterials* materials;
};
struct MapUnitShape {
    uint8_t _unk_0[0x8];
    MapUnitResource* resource;
    uint8_t _unk_10[0x6];
    uint16_t material;
};
struct MapUnit {
    MapUnitShape* shape;
    uint8_t _unk_8[0x2];
    uint8_t flags;
};
struct MapUnitList {
    uint8_t _unk_0[0x28];
    MapUnit** units;
    uint8_t _unk_30[0xc];
    int32_t count;
};
struct MapDrawInfo {
    uint8_t _unk_0[0x3e8];
    MapUnitList* units;
};
static_assert(offsetof(MapUnitMaterials, flags) == 0x10);
static_assert(offsetof(MapUnitResource, materials) == 0x70);
static_assert(offsetof(MapUnitShape, resource) == 0x8 && offsetof(MapUnitShape, material) == 0x16);
static_assert(offsetof(MapUnit, flags) == 0xa);
static_assert(offsetof(MapUnitList, units) == 0x28 && offsetof(MapUnitList, count) == 0x3c);
static_assert(offsetof(MapDrawInfo, units) == 0x3e8);

// The water's surface: its waves step from the last two textures into the next
struct WaterWaves {
    uint8_t _unk_0[0x848];
    uint32_t newest_texture;
};
static_assert(offsetof(WaterWaves, newest_texture) == 0x848);

// The game's framework: how many refreshes each frame is shown for
struct GameFramework {
    uint8_t _unk_0[0xa0];
    uint32_t present_interval;
};
static_assert(offsetof(GameFramework, present_interval) == 0xa0);

// A number that rolls to a new value, and a slider
struct RollingNumber {
    uint8_t _unk_0[0x2a0];
    uint8_t finished;  // in this update
};
struct SliderBar {
    uint8_t _unk_0[0x369];
    uint8_t continuous;  // else it moves by whole steps
};
static_assert(offsetof(RollingNumber, finished) == 0x2a0 && offsetof(SliderBar, continuous) == 0x369);

// The scene manager task (made at main+5c8bd0, its calc main+3b3e8b0): 0 while it makes the next scene, 1 and 2 while
// that scene runs (it ends in 2), 3 as it is destroyed; the scene is made again at the same address
struct SceneMgr {
    static constexpr uint64_t kInstance = 0x59ed670;  // SceneMgr*
    static constexpr uint64_t kNames = 0x59ed668;     // an object whose vtable[3] gives a scene's name by its key
    static constexpr uint32_t kStage = 0x758f7eaf;    // the hash of "Stage", the scene a stage is played in
    static constexpr int32_t kLeaving = 2;
    uint8_t _unk_0[0x330];
    const uint8_t* scene;  // null: none
    uint32_t scene_key;
    uint8_t _unk_33c[0x344 - 0x33c];
    uint8_t request;  // a scene change is asked for
    uint8_t _unk_345[0x690 - 0x345];
    int32_t state;
    uint8_t _unk_694[0x44];
    const uint64_t** fader;  // a SceneMgrFaderDefault
};
static_assert(offsetof(SceneMgr, scene) == 0x330 && offsetof(SceneMgr, scene_key) == 0x338);
static_assert(offsetof(SceneMgr, request) == 0x344);
static_assert(offsetof(SceneMgr, state) == 0x690 && offsetof(SceneMgr, fader) == 0x6d8);

// A talking actor's voice: the sound object with vtable main+4a49df8, whose vt+0x278 (main+369d774) hands the letters
// to the Animalese sequencer (main+28b4be0). Its input holds the letters the message window typed in this update
// (written every update: 1 or 2 at 30 fps, 0 between letters).
struct VoiceInput {
    uint8_t _unk_0[0x1c];
    int32_t letters;
};
// The per-actor sound update's second argument to the sound object's vt+0x1a0 (main+373c148)
struct SoundObjectArgs {
    uint8_t _unk_0[0x8];
    uint64_t user;
    VoiceInput* input;
};
static_assert(offsetof(VoiceInput, letters) == 0x1c);
static_assert(offsetof(SoundObjectArgs, user) == 0x8 && offsetof(SoundObjectArgs, input) == 0x10);

// A player's or villager's sound object (update main+36c06b0) and what its body asks it to play. Each update the actor
// sets the animation events anew (main+15e4038) and drops the named requests of the update before (main+16345f8).
struct NamedRequest {
    uint8_t _unk_0[0x71];
    uint8_t held;      // asked for again as long as it lasts, else a one-shot
    uint8_t stays[2];  // kept until it is taken back by name
    uint8_t _unk_74[0x4];
    uint8_t in_use;
    uint8_t _unk_79[0x3];
    int32_t update;  // the one it is played in, by the game's count
};
struct HumanBody {
    uint8_t _unk_0[0x5c71];
    uint8_t animation_events[3];  // any, sounds, effects: a bit each for PickUp, SitJump, ... (main+4ab4a48)
    uint8_t _unk_5c74[0x4];
    NamedRequest named_requests[4];
};
// The object that counts the game's updates
struct UpdateCount {
    uint8_t _unk_0[0x508];
    int32_t updates;
};
struct HumanSound {
    uint8_t _unk_0[0x220];
    HumanBody* body;
};
static_assert(offsetof(HumanBody, animation_events) == 0x5c71 && offsetof(HumanBody, named_requests) == 0x5c78);
static_assert(offsetof(HumanSound, body) == 0x220);
static_assert(sizeof(NamedRequest) == 0x80 && offsetof(NamedRequest, held) == 0x71);
static_assert(offsetof(NamedRequest, in_use) == 0x78 && offsetof(NamedRequest, update) == 0x7c);
static_assert(offsetof(UpdateCount, updates) == 0x508);

// A villager's sound input: what it asks for in one update only, cleared as it is filled. The player's has other fields
// at these offsets.
struct VillagerSoundInput {
    uint8_t _unk_0[0x68];
    uint8_t talk_started;  // it hums the island's tune
    uint8_t _unk_69[0x3];
    uint8_t hum_tune;
    uint8_t _unk_6d[0x7];
    uint8_t hum_song;  // one of the ready-made tunes: song
    uint8_t _unk_75[0x3];
    int32_t song;
};
static_assert(offsetof(VillagerSoundInput, talk_started) == 0x68 && offsetof(VillagerSoundInput, hum_tune) == 0x6c);
static_assert(offsetof(VillagerSoundInput, hum_song) == 0x74 && offsetof(VillagerSoundInput, song) == 0x78);

// A furniture piece's sound input (filled by main+68ced0 from the actor at +0x988): restart is bit 0x20 of the
// furniture action's +0x2c0 (main+1333014), which TriggerRestart (main+1366798) and the musical instruments
// (main+1356778) set and the filler clears after the sound update (main+68d620). FtrObject's update (main+36b04c0)
// plays the piece's state again when it is set (main+36b1470). The filler clears the other two there as well: moment is
// a sound for what someone on the piece just did (sat, lay down, turned over, stood up: main+1409afc), played whenever
// it is not empty (main+36b1bb4); switch_flag is bit 0x40, how the piece was switched on or off (main+1333290).
struct FtrSoundInput {
    uint8_t _unk_0[0x19];
    uint8_t restart;
    uint8_t _unk_1a[0x1e];
    const char* moment;
    uint8_t _unk_40[0xa4];
    uint8_t switch_flag;
};
static_assert(offsetof(FtrSoundInput, restart) == 0x19 && offsetof(FtrSoundInput, moment) == 0x38);
static_assert(offsetof(FtrSoundInput, switch_flag) == 0xe4);

// The furniture editor cursor's sound object (vtable main+4a4b790): its focus sounds, each written every update from
// a request (main+36a7828); restart comes from the editor's +0xeb0, which its state changes set and it clears after
// the sound update (main+13c88ac). The update (main+36a87f0) stops and plays a focus sound again when it is set.
struct CursorFocusSound {
    uint8_t _unk_0[0x5e];
    uint8_t restart;
    uint8_t _unk_5f[0x9];
};
struct FtrEditCursorSound {
    uint8_t _unk_0[0x3a8];
    uint32_t focus_count;
    uint8_t _unk_3ac[0x4];
    CursorFocusSound* focus;
};
static_assert(sizeof(CursorFocusSound) == 0x68 && offsetof(CursorFocusSound, restart) == 0x5e);
static_assert(offsetof(FtrEditCursorSound, focus_count) == 0x3a8 && offsetof(FtrEditCursorSound, focus) == 0x3b0);

// What each player told the insects in its last update (main+17807d0 and three more read it)
struct PlayerShocks {
    static constexpr uint64_t kOffset = 0x538ed14;  // one for each of 8 players
    struct Shock {
        uint8_t set;
        uint8_t _unk_1[3];
        float position[3], tile[3];
    };
    Shock shocks[5];  // a tree hit, a hard thing hit, water dug or filled, fireworks held, a party popper
};
static_assert(sizeof(PlayerShocks) == 0x8c);

// An actor's look: its model. Each update its pose is worked out (main+63c0b0: matrices, bones, cloth), then it is culled
// (main+63caf0), which keeps here in which of three views it is seen.
struct AnimationPlayer;
struct ActorLook {
    static constexpr uint32_t kSeen = 0x200 | 0x400 | 0x800;
    uint8_t _unk_0[0x1138];
    AnimationPlayer* animation;
    uint8_t _unk_1140[0x60];
    uint32_t flags;
};
static_assert(offsetof(ActorLook, animation) == 0x1138 && offsetof(ActorLook, flags) == 0x11a0);

// The marks an animation's step went over (a foot down, a thing let go), one list a layer: emptied by the layer's next
// step (main+3dbf780), added to by main+3dc4710, read by main+3750890 ("is this mark on now?")
struct AnimationMark {
    struct Event {
        int32_t _unk_0;
        uint32_t id;
    };
    struct Span {
        uint8_t _unk_0[0x10];
        float weight;
    };
    const Event* event;
    const Span* span;
    uint64_t resource;
    float weight, most_weight;
};
static_assert(sizeof(AnimationMark) == 0x20);
struct AnimationMarks {
    uint8_t _unk_0[0x10];
    uint32_t capacity;
    AnimationMark* list;
    uint8_t _unk_20[0x10];
    uint32_t ids[4];  // a bit for each id in the list
    uint8_t _unk_40[0x5c];
    uint32_t count;
};
static_assert(offsetof(AnimationMarks, capacity) == 0x10 && offsetof(AnimationMarks, list) == 0x18);
static_assert(offsetof(AnimationMarks, ids) == 0x30 && offsetof(AnimationMarks, count) == 0x9c);
struct AnimationLayer {
    uint8_t _unk_0[0x98];
    AnimationMarks* marks;
};
struct AnimationLayers {
    struct Entry {
        AnimationLayer* layer;
        uint64_t _unk_8;
    };
    uint8_t _unk_0[0x18];
    uint32_t count;
    Entry* entries;
};
struct AnimationPlayer {
    struct Track {  // one a layer
        uint8_t _unk_0[0xc0];
        float last_frame;  // where its last step (main+374f3b0) started; main+37504a0 is the only reader
        uint8_t _unk_c4[0x24];
    };
    uint8_t _unk_0[0x78];
    AnimationLayers* layers;
    uint32_t track_count;
    uint8_t _unk_84[4];
    Track* tracks;
};
static_assert(sizeof(AnimationPlayer::Track) == 0xe8 && offsetof(AnimationPlayer, tracks) == 0x88);
static_assert(offsetof(AnimationLayer, marks) == 0x98 && offsetof(AnimationPlayer, layers) == 0x78);
static_assert(offsetof(AnimationLayers, count) == 0x18 && offsetof(AnimationLayers, entries) == 0x20);

// How K.K.'s concert sways its camera (main+7d6440): angles stepped each update
struct LiveCameraSway {
    uint8_t _unk_0[0x28];
    uint32_t phases[3];
};
static_assert(offsetof(LiveCameraSway, phases) == 0x28);

struct ItemAccessor {
    uint8_t _unk_0[0x10];
    const uint8_t* row;  // in ItemParam, null for no item
};
static_assert(offsetof(ItemAccessor, row) == 0x10);

struct GridPos {
    const void* vtable;
    int32_t x, z;
};

struct GridArea {
    const void* vtable;
    GridPos min, max;  // both inside
};
static_assert(sizeof(GridArea) == 0x28);

constexpr uint8_t kItemWrapped = 3;  // in FieldItem's flags: the kind of paper, 0 for none

// An item as the save holds it
struct FieldItem {
    uint16_t id;
    uint8_t _unk_2;
    uint8_t flags;
    uint32_t _unk_4;
};
static_assert(sizeof(FieldItem) == 8);

struct FieldItemLayer {
    struct Cells {
        uint8_t _unk_0[8];
        int32_t width, depth;
        uint32_t count;
        const FieldItem* items;  // column by column
        GridPos origin;
    };
    struct Hidden {  // a bit per cell, row by row: its item is read as none
        const uint32_t* bits;
        int32_t count;
        uint8_t _unk_c[4];
        uint32_t width, depth;
    };
    uint8_t _unk_0[0x10];
    int32_t origin_x, origin_z;
    uint8_t _unk_18[0x10];
    const uint64_t* save;  // vtable of what holds the items in the save: the grid, ?, whether there is one
    uint8_t _unk_30[0xa8];
    Cells copy;  // made afresh for who goes over all of them
    uint8_t _unk_108[0x28];
    Cells buffers[2];
    uint8_t _unk_190[8];
    uint32_t in_use;
    uint8_t _unk_19c[0x1c];
    Hidden hidden;
};
static_assert(sizeof(FieldItemLayer::Cells) == 0x30 && offsetof(FieldItemLayer::Cells, items) == 0x18);
static_assert(offsetof(FieldItemLayer, save) == 0x28 && offsetof(FieldItemLayer, copy) == 0xd8);
static_assert(offsetof(FieldItemLayer, buffers) == 0x130 && offsetof(FieldItemLayer, in_use) == 0x198);
static_assert(offsetof(FieldItemLayer, hidden) == 0x1b8 && offsetof(FieldItemLayer::Hidden, width) == 0x10);

// The items that lie in the field or in a room
struct FieldItems {
    struct Slot {
        uint8_t _unk_0[8];
        const FieldItemLayer* layer;
    };
    uint8_t _unk_0[0x38];
    GridArea area;
    const void* ptr_60[8];  // a layer is read only where its own is not null
    uint8_t _unk_a0[0x28];
    Slot layers[8];
};
static_assert(offsetof(FieldItems, ptr_60) == 0x60 && offsetof(FieldItems, layers) == 0xc8);

struct FieldItemMgr {
    uint8_t _unk_0[0x30];
    const FieldItems* others[0x39];  // by map, from 1
    const FieldItems* field;  // map 0
};
static_assert(offsetof(FieldItemMgr, field) == 0x1f8);

struct ItemTables {
    uint8_t _unk_0[0x57e58];
    const bcsv::KeyedTable* items;  // by item id
};
static_assert(offsetof(ItemTables, items) == 0x57e58);

// Which outdoor furniture has an actor (FtrActorMgrModeOutdoor)
struct OutdoorFurnitureManager {
    struct View {
        GridArea area;
        float slope;  // how much narrower it is at each side with every row, 0 for a rectangle
    };
    uint8_t _unk_0[0x16d68];
    GridArea cells;  // what the search goes over
    uint8_t _unk_16d90[8];
    View view;
    uint8_t _unk_16dc8[0x60];
    GridArea around;
    uint8_t _unk_16e50[0xf70];
    int32_t around_off;  // 1: not looked at
};
static_assert(offsetof(OutdoorFurnitureManager, cells) == 0x16d68);
static_assert(offsetof(OutdoorFurnitureManager, view.slope) == 0x16dc0);
static_assert(offsetof(OutdoorFurnitureManager, around) == 0x16e28);
static_assert(offsetof(OutdoorFurnitureManager, around_off) == 0x17dc0);

// On the stack of its search
struct FurnitureSearch {
    const GridPos* min;  // the manager's cells.min
    const GridPos* max;
    GridPos at;  // from max to min, x first
    const void* map_vtable;
    uint32_t map;
};
static_assert(offsetof(FurnitureSearch, at) == 0x10 && offsetof(FurnitureSearch, map) == 0x28);

struct ActorMultiResArrayLook {
    uint8_t _unk_0[0x1390];
    struct {
        uint8_t _unk_0[0x10];
        int32_t count;
        uint8_t _unk_14[0x14];
        int32_t capacity;
    } requests;
};
static_assert(offsetof(ActorMultiResArrayLook, requests.count) == 0x13a0);
static_assert(offsetof(ActorMultiResArrayLook, requests.capacity) == 0x13b8);

}  // namespace acnh
