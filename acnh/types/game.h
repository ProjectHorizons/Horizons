// The game's own classes. The names of the unnamed ones are descriptions.
#pragma once

#include <cstddef>
#include <cstdint>

#include "agl.h"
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
    uint8_t _unk_284[0x30];
    uint32_t yaw;  // 2^32 a turn
};
static_assert(offsetof(ActorBody, position) == 0x278);
static_assert(offsetof(ActorBody, yaw) == 0x2b4);

// A field insect's action (InsectAction, about 40 kinds), which moves its body
struct InsectAction {
    uint8_t _unk_0[0x300];
    ActorBody* body;
};
static_assert(offsetof(InsectAction, body) == 0x300);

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
    uint8_t _unk_0[0x1900];
    LureTarget lure_target;
};
static_assert(offsetof(PlayerActor, lure_target) == 0x1900);
static_assert(offsetof(PlayerActor, lure_target) + offsetof(LureTarget, z) == 0x1906);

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
    uint32_t _unk_1c;  // 1
    uint8_t _unk_20[0x10];
    sead::FixedSafeString<char, 128> flow;  // "<file>/<entry>"
    uint32_t _unk_c8;  // 7
    uint8_t _unk_cc[0xc];
};
static_assert(offsetof(SystemFlowLauncherParams, profile) == 0x4);
static_assert(offsetof(SystemFlowLauncherParams, _unk_14) == 0x14);
static_assert(offsetof(SystemFlowLauncherParams, _unk_1c) == 0x1c);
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

// The scene manager task (made at main+5c8bd0, its calc main+3b3e8b0): 0 while it makes the next scene, 1 and 2 while
// that scene runs (it ends in 2), 3 as it is destroyed; the scene is made again at the same address
struct SceneMgr {
    uint8_t _unk_0[0x690];
    int32_t state;
};
static_assert(offsetof(SceneMgr, state) == 0x690);

// A talking actor's voice: the sound object with vtable main+4a49df8, whose vt+0x278 (main+369d774) hands the letters
// to the Animalese sequencer (main+28b4be0). Its input holds the letters the message window typed in this update
// (written every update: 1 or 2 at 30 fps, 0 between letters).
struct VoiceInput {
    uint8_t _unk_0[0x1c];
    int32_t letters;
};
// The per-actor sound update's second argument to the sound object's vt+0x1a0 (main+373c148)
struct SoundObjectArgs {
    uint8_t _unk_0[0x10];
    VoiceInput* input;
};
static_assert(offsetof(VoiceInput, letters) == 0x1c);
static_assert(offsetof(SoundObjectArgs, input) == 0x10);

// A furniture piece's sound input (filled by main+68ced0 from the actor at +0x988): restart is bit 0x20 of the
// furniture action's +0x2c0 (main+1333014), which TriggerRestart (main+1366798) and the musical instruments
// (main+1356778) set and the filler clears after the sound update (main+68d620). FtrObject's update (main+36b04c0)
// plays the piece's state again when it is set (main+36b1470).
struct FtrSoundInput {
    uint8_t _unk_0[0x19];
    uint8_t restart;
};
static_assert(offsetof(FtrSoundInput, restart) == 0x19);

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

}  // namespace acnh
