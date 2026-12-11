// Online play from outside the game (Discord): the player's session read each frame for runtime/src/online_join.h, and
// our flows (acnh/eventflow/PH_Online.evfl) started from code, as the game starts its own system flows.
#include <cstring>
#include <initializer_list>
#include <string>

#include <nx/guest.h>
#include <nx/runtime.h>

#include "acnh_types.h"
#include "mods.h"
#include "online_join.h"

namespace nx {

namespace {

constexpr uint64_t kActorMgr = 0x4b93e08;    // ActorMgr*
constexpr uint64_t kSpawnActor = 0x6402e0;   // u32 ActorMgr::spawn(manager, params, 0, 1)
constexpr uint32_t kFlowLauncher = 0x37;     // the system flow launcher's actor profile
constexpr uint64_t kFixedSafeString128 = 0x47fc708;  // sead::FixedSafeString<128>'s vtable
constexpr uint64_t kKeyboardMgr = 0x5639190;  // SoftwareKeyboardMgr*
constexpr uint64_t kNet = 0x527d558;          // NetSingleton*
constexpr uint64_t kGateOpen = 0x4ac1240;     // a pointer to the gate's flags: +8 bit 0 set once OpenVillageGate ran
// The Dodo Code of the session hosted or searched: 'XXXXX' until the gate opens (main+1c4c290), then the server's code
// (main+1c54ad0). The message tag that shows it reads it here (main+1acc990).
constexpr uint64_t kDodoCode = 0x526d370;     // sead::WBufferedSafeString
constexpr uint64_t kStageName = 0x54cdaf8;    // sead::SafeString

uint64_t g_main;

uint64_t main_base() { return g_main; }

template <typename T>
T* global(uint64_t offset) {
    return *as<T*>(main_base() + offset);
}

// A call into the game from the frame callback: the registers back as they were after it, as mods.cpp's host_call
// leaves them for the instruction the game was at
uint64_t guest_call(CPU& c, uint64_t offset, std::initializer_list<uint64_t> args) {
    const CPU saved = c;
    int k = 0;
    for (uint64_t a : args) c.x[k++] = a;
    call(c, main_base() + offset);
    const uint64_t result = c.x[0];
    std::memcpy(c.x, saved.x, sizeof c.x);
    std::memcpy(c.v, saved.v, sizeof c.v);
    c.nf = saved.nf, c.zf = saved.zf, c.cf = saved.cf, c.vf = saved.vf;
    return result;
}

std::string stage_name() {
    const char* name = as<sead::SafeString>(main_base() + kStageName)->string_top;
    return name ? name : "";
}

void launch_system_flow(CPU& c, const char* file_entry) {
    static uint64_t block = kernel_alloc(sizeof(acnh::SystemFlowLauncherParams));  // reused: the spawn copies it
    auto* p = as<acnh::SystemFlowLauncherParams>(block);
    *p = {};
    p->profile = kFlowLauncher;
    p->_unk_14 = 1.0f;
    p->_unk_1c = 1;
    p->flow.vtable = as<void>(main_base() + kFixedSafeString128);
    p->flow.string_top = p->flow.buffer;
    p->flow.capacity = sizeof p->flow.buffer;
    std::strncpy(p->flow.buffer, file_entry, sizeof p->flow.buffer - 1);
    p->_unk_c8 = 7;
    const uint64_t manager = *as<uint64_t>(main_base() + kActorMgr);
    const uint32_t actor = uint32_t(guest_call(c, kSpawnActor, {manager, block, 0, 1}));
    log("online: started %s (actor %x)", file_entry, actor);
}

bool set_search_text(const std::u16string& code) {
    auto* keyboard = global<acnh::SoftwareKeyboardMgr>(kKeyboardMgr);
    sead::WBufferedSafeString* text = keyboard && keyboard->data ? &keyboard->data->text : nullptr;
    if (!text || !text->string_top || text->capacity <= int32_t(code.size())) return false;
    std::memcpy(text->string_top, code.data(), code.size() * 2);
    text->string_top[code.size()] = 0;
    return true;
}

OnlineHost read_host() {
    OnlineHost h;
    const auto* net = global<acnh::NetSingleton>(kNet);
    if (!net || !net->manager || !net->session || (net->online & ~1u) != 2) return h;
    const auto* gate = global<uint8_t>(kGateOpen);
    h.visiting = net->manager->phase == 0x10;
    h.hosting = net->manager->hosting == 1 && gate && (gate[8] & 1);
    h.gate = int(net->manager->gate);
    h.members = net->session->player_count;
    // 8, or 12 in a Switch 2 Edition session: where the game keeps that choice is not known, so more than 8 tells it
    h.max = h.members > 8 ? 12 : 8;
    const auto* code = as<sead::WBufferedSafeString>(main_base() + kDodoCode);
    if (h.hosting && code->string_top)
        for (int k = 0; k < code->capacity - 1 && code->string_top[k]; k++) h.code += char(code->string_top[k]);
    if (h.code == "XXXXX") h.code.clear();
    return h;
}

void frame(CPU&) {
    static OnlineHost last;
    const OnlineHost h = read_host();
    if (h.hosting != last.hosting || h.visiting != last.visiting || h.members != last.members || h.code != last.code)
        log("online: %s, gate %d, %d of %d players, code '%s'", h.hosting ? "hosting" : h.visiting ? "visiting" : "home",
            h.gate, h.members, h.max, h.code.c_str());
    last = h;
    online_publish_host(h);
}

}  // namespace

void online_install(uint64_t main) {  // game.cpp, on 3.0.3
    g_main = main;
    add_frame_callback(frame);
}

}  // namespace nx
