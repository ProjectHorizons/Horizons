// Models of mods shown in the game as it is when their files change (mods.reload; the files: runtime/src/model_files.h).
// The game keeps each model it loaded until ResourceMgr's ClearAllCaches (main+71c284), which drops those that nothing
// holds. So what holds the changed ones lets go of them, the caches are cleared, and it gets them again:
//  - furniture: the actors are deleted, their items stay in the field's cells, and the actor manager makes them again;
//  - clothes: taken off and put on with the look's own setters, as the game changes them;
//  - villagers' bodies, on the island and in houses: the actors are deleted and made again where they stood.
// Anything else shows once the game loads it again.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <nx/guest.h>
#include <nx/runtime.h>

#include "acnh_types.h"
#include "game_call.h"
#include "model_files.h"
#include "model_reload.h"
#include "mods.h"
#include "nookkit.h"
#include "ui/ui.h"

namespace nx {

void forget_resource_sizes();                         // resource_sizes.cpp
bool resource_loaded_since(const std::string& name);  // resource_sizes.cpp

namespace {

using namespace model_reload;
using acnh::Actor;

// Globals (main+)
constexpr uint64_t kNet = 0x527d558;  // NetSingleton*
constexpr uint64_t kActorMgr = 0x4b93e08;
constexpr uint64_t kModelMgr = 0x4bce818;
constexpr uint64_t kFieldItemMgr = 0x509d040;
constexpr uint64_t kNpcCasts = 0x52fe348;  // acnh::NpcCast[10], a resident each
constexpr uint64_t kGround = 0x4bfae30;    // acnh::Ground*
constexpr uint64_t kField = 0x4b487d4;     // int16_t, -1: none; which of kFields the game is in
constexpr uint64_t kFields = 0x54c11c8;    // {uint32_t flags; ...} of 8 bytes, 256

// Vtables (main+)
constexpr uint64_t kPlayerActor = 0x497f520, kNpcActor = 0x495d200, kNpcActorMgr = 0x496e868;
constexpr uint64_t kFtrActor = 0x48a4a78, kFtrActorMgr = 0x48a5888, kFtrEditLayout = 0x48a6a48;
constexpr uint64_t kFtrModeIndoor = 0x48a5bb0, kFtrModeOutdoor = 0x48a5ce0;
constexpr uint64_t kVillagerLook = 0x496e1f0, kPlayerLook = 0x497fa68;

// Functions (main+)
constexpr uint64_t kClearCaches = 0x71c284;       // (ResourceMgr*)
constexpr uint64_t kDeleteFurniture = 0x13719b0;  // (FtrActor*, uint8_t* flags): 1 the actor, 2 its item, 8 not those on it
constexpr uint64_t kMakeFurniture = 0x1398b60;    // (FtrActorMgrModeIndoor*): of every item in the room's cells
constexpr uint64_t kDeleteActor = 0x5fb3d0;       // (Actor*)
constexpr uint64_t kSpawnNpc = 0x1f30e80;         // (NpcActorMgr*, ActorSpawn*) -> handle; copies it
constexpr uint64_t kGroundHeight = 0x862700;      // float(map, float at[3], uint32_t* kind, 0, uint8_t* found)

// The states (PlayerActor's in modkit's types) of a player that does nothing models matter to: standing, walking,
// sitting, decorating. In others a talk waits for a villager (deleted, it never ends) or a page holds furniture's actors
// (the game crashes without them)
constexpr int32_t kStateWait = 5, kStateMove = 12, kStateSitting = 102, kStateDecorating = 97;

constexpr uint16_t kNoItem = 0xfffe;
constexpr uint16_t kUndershirt = 0x8fe, kUnderpants = 0x8ff;  // what a player without clothes wears (main+223a1e8, 223a308)
constexpr int kSettleFrames = 5;   // from the last actor gone to the models let go (clothes: 2 are enough, 1 is not)
constexpr int kLeaveFrames = 120;  // an actor that is still there after these is not waited for
constexpr int kHeldFrames = 60;    // between two looks at whether models in use were let go
constexpr int kUndressings = 3;    // then who the game dresses again keeps the old ones

struct Setter {
    uint32_t kind;
    uint64_t slot;    // where the look has it
    uint64_t setter;  // (look, SaveItem*, uint32_t* mode)
};
constexpr Setter kVillagerClothes[] = {{kTops, 0x6098, 0x1f15670},
                                       {kBottoms, 0x60a0, 0x1f15a90},
                                       {kCap, 0x60a8, 0x1f16ab0},
                                       {kAccessory, 0x60b0, 0x1f17350},
                                       {kShoes, 0x60b8, 0x1f174e4}};
constexpr Setter kPlayerClothes[] = {{kCap, 0xbdd0, 0x224c8a4},       {kAccessory, 0xbdd8, 0x224cc20},
                                     {kAccessory, 0xbde0, 0x224cf54}, {kTops, 0xbde8, 0x224d258},
                                     {kBottoms, 0xbdf0, 0x224de44},   {kSocks, 0xbdf8, 0x224df0c},
                                     {kShoes, 0xbe00, 0x224dfd4},     {kBag, 0xbe08, 0x224e06c}};

// What a player's look keeps of the clothes under a wetsuit, a top and bottoms. Its setter for tops forgets them, and
// the game puts them back after it (main+201b350)
constexpr uint64_t kPlayerTops = 0x224d258, kUnderWetsuit = 0xc20c;
struct Under {
    acnh::SaveItem top, bottoms;
};

struct Garment {
    uint32_t actor;  // whose, by handle
    const Setter* set;
    acnh::SaveItem item;
    Under under;  // of a player's top
};

struct Villager {
    acnh::ActorSpawn spawn;
    int32_t cast;
    bool placed_by_game;
};

// What the game's functions are handed, in guest memory
struct Args {
    uint8_t furniture_flags;
    uint8_t found;
    uint32_t mode, kind;
    float at[3];
    acnh::SaveItem item;
    acnh::ActorSpawn spawn;
};

enum class Step { Idle, Leaving, Cleared, Loading };

uint64_t g_main;
Args* g_args;
Step g_step = Step::Idle;
int g_frames;  // in this step
int g_undressings;
std::chrono::steady_clock::time_point g_since;
std::set<std::string> g_waiting;     // names that changed
std::vector<std::string> g_loading;  // names being shown
std::set<std::string> g_held;        // names that were not loaded: something uses the old one, or nothing any
int g_held_frames;
std::vector<uint32_t> g_leaving;     // handles of the actors that let go
std::vector<Garment> g_garments;
std::vector<Villager> g_villagers;
std::string g_stage;       // where they were
uint32_t g_furniture_mgr;  // handle, 0: no furniture is to be made

// Nulls among them; none while a door changes the scene: the manager goes with it
std::span<Actor*> actors() {
    const auto* mgr = *as<acnh::ActorMgr*>(g_main + kActorMgr);
    return mgr && mgr->actors ? std::span(mgr->actors->actors, mgr->actors->end) : std::span<Actor*>();
}

template <typename T = Actor, typename F>
void each(uint64_t vtable, F f) {
    for (Actor* a : actors())
        if (a && !(a->flags & Actor::kDead) && uint64_t(a->vtable) == g_main + vtable) f(reinterpret_cast<T&>(*a));
}

// Dead ones too: they hold their models until they are out of the table
Actor* actor_of(uint32_t handle) {
    for (Actor* a : actors())
        if (a && a->handle == handle) return a;
    return nullptr;
}

Actor* live_actor(uint32_t handle) {
    Actor* a = actor_of(handle);
    return a && !(a->flags & Actor::kDead) ? a : nullptr;
}

Actor* find(uint64_t vtable) {
    Actor* found = nullptr;
    each(vtable, [&](Actor& a) { found = &a; });
    return found;
}

bool can_refresh(CPU& c) {
    const auto* net = *as<acnh::NetSingleton*>(g_main + kNet);
    if (net && (net->online & ~1u) == 2) return false;  // in a session (main+f6eca4): others see what is deleted
    if (!scene_change_free(c, g_main)) return false;

    int players = 0, busy = 0;
    each(kPlayerActor, [&](Actor& a) {
        players++;
        const int32_t state = a.load_state == 1 ? a.states->state : -1;
        busy += state != kStateWait && state != kStateMove && state != kStateSitting && state != kStateDecorating;
    });
    // Not with an item picked up: it is out of the cells, and its actor is all there is of it
    each<acnh::InteriorEdit>(kFtrEditLayout, [&](acnh::InteriorEdit& e) { busy += e.state != 0; });
    return players && !busy;
}

const acnh::SaveItem* cell_item(CPU& c, const acnh::FtrActor& a) {
    const auto* mgr = *as<acnh::FieldItemMgr*>(g_main + kFieldItemMgr);
    if (!mgr || !mgr->field || a.layer >= std::size(mgr->field->layers)) return nullptr;
    const auto* layer = mgr->field->layers[a.layer].layer;
    if (!layer) return nullptr;

    const auto* grid = as<acnh::FieldItemGrid>(guest_call(c, layer->cells[0], {uint64_t(&layer->cells)}));
    const int32_t x = a.cell_x - layer->origin_x, z = a.cell_z - layer->origin_z;
    if (x < 0 || z < 0 || uint32_t(x) >= uint32_t(guest_call(c, grid->vtable[3], {uint64_t(grid)})) ||
        uint32_t(z) >= uint32_t(guest_call(c, grid->vtable[4], {uint64_t(grid)})))
        return nullptr;
    return as<acnh::SaveItem>(grid->save + guest_call(c, grid->vtable[5], {uint64_t(grid), uint32_t(x), uint32_t(z)}));
}

std::vector<acnh::FtrActor*> pieces_in_cells(CPU& c, size_t* all = nullptr) {
    std::vector<acnh::FtrActor*> pieces;
    each<acnh::FtrActor>(kFtrActor, [&](acnh::FtrActor& a) {
        if (all) ++*all;
        const auto* item = cell_item(c, a);
        if (item && item->id == a.item.id) pieces.push_back(&a);
    });
    return pieces;
}

void delete_pieces(CPU& c, const std::vector<acnh::FtrActor*>& pieces) {
    g_args->furniture_flags = 1 | 8;
    for (acnh::FtrActor* a : pieces) {
        g_leaving.push_back(a->base.handle);
        guest_call(c, g_main + kDeleteFurniture, {uint64_t(a), uint64_t(&g_args->furniture_flags)});
    }
}

void delete_furniture(CPU& c) {
    size_t all = 0;
    const std::vector<acnh::FtrActor*> pieces = pieces_in_cells(c, &all);
    // One that is not what its cell has would be lost, or be there twice
    if (pieces.size() != all) {
        log("model_reload: %zu of %zu pieces of furniture are not in the field's cells: none is made again",
            all - pieces.size(), all);
        return;
    }
    const Actor* mgr = find(kFtrActorMgr);
    if (!mgr) return;
    g_furniture_mgr = mgr->handle;
    delete_pieces(c, pieces);
}

// False when it cannot yet: indoors the game would make a second one of each piece put down since the others were
// deleted, so those are deleted first
bool make_furniture(CPU& c) {
    const Actor* mgr = g_furniture_mgr ? live_actor(g_furniture_mgr) : nullptr;  // another place's: it made its own
    if (!mgr) return true;
    for (acnh::FtrActorMgrMode* mode : mgr->children.items<acnh::FtrActorMgrMode>()) {
        if (uint64_t(mode->vtable) == g_main + kFtrModeIndoor) {
            const std::vector<acnh::FtrActor*> pieces = pieces_in_cells(c);
            delete_pieces(c, pieces);
            if (!pieces.empty()) return false;
            guest_call(c, g_main + kMakeFurniture, {uint64_t(mode)});
        } else if (uint64_t(mode->vtable) == g_main + kFtrModeOutdoor) {
            mode->rescan_asked = mode->rescan_seen = true;
        }
    }
    return true;
}

// Under a villager, as the game asks for one it is about to make (main+20d9480). The map is the island's alone: in a
// room, as high as the villager was made
float ground_height(CPU& c, const acnh::NpcActor& a, bool room) {
    const auto* ground = *as<acnh::Ground*>(g_main + kGround);
    if (room || !ground || !ground->map) return a.base.spawn.position[1];

    const int16_t field = *as<int16_t>(g_main + kField);
    g_args->kind = field >= 0 && field < 256 && (*as<uint32_t>(g_main + kFields + field * 8) & 2) ? 5 : 7;
    std::copy_n(a.base.body->position, 3, g_args->at);
    const CPU saved = c;
    c.x[0] = uint64_t(ground->map), c.x[1] = uint64_t(g_args->at), c.x[2] = uint64_t(&g_args->kind), c.x[3] = 0;
    c.x[4] = uint64_t(&g_args->found);
    call(c, g_main + kGroundHeight);
    const float height = c.v[0].f32[0];
    c = saved;
    return height;
}

acnh::NpcCast& cast_of(int32_t cast) { return as<acnh::NpcCast>(g_main + kNpcCasts)[cast]; }

// On the island ("dog17/AIC:Outdoor", main+1f467b0) or in a house (main+1f1bae0). Other places name theirs differently, and
// may keep the handle: Photopia does, and waited forever for the villager it had made to leave
bool is_at_home(const acnh::NpcActor& a) {
    const std::string_view name = a.base.spawn.name.buffer;
    return name.ends_with("/AIC:Outdoor") || name.ends_with("/AIC:Indoor");
}

void delete_villagers(CPU& c) {
    std::vector<acnh::NpcActor*> residents;
    each<acnh::NpcActor>(kNpcActor, [&](acnh::NpcActor& a) {
        if (a.kind == 0 && a.cast >= 0 && a.cast < 10 && a.base.load_state == 1 && is_at_home(a)) residents.push_back(&a);
    });
    g_stage = stage_name(g_main);
    const bool room = g_stage != "MainField";
    for (acnh::NpcActor* a : residents) {
        Villager v{a->base.spawn, a->cast, false};
        const float (&at)[3] = a->base.body->position;
        const float ground = ground_height(c, *a, room);
        // Measured: 0 where the ground is flat, up to 0.11 on a slope, 4.6 on a bench. One made up there falls through the
        // ground: the game places it as it would a new one, which in a room it does as the room is made alone, so there
        // it is where it was made
        if (std::fabs(at[1] - ground) < 0.5f) {
            v.spawn.position[0] = at[0], v.spawn.position[1] = ground, v.spawn.position[2] = at[2];
            v.spawn.angle = a->base.body->angle;
        } else {
            v.placed_by_game = !room;
        }
        g_villagers.push_back(v);
        g_leaving.push_back(a->base.handle);
        guest_call(c, g_main + kDeleteActor, {uint64_t(a)});
        cast_of(a->cast).state = acnh::NpcCast::kOut;  // else the manager makes one at the villager's house at once
    }
}

void make_villagers(CPU& c) {
    Actor* mgr = find(kNpcActorMgr);
    const bool same_stage = stage_name(g_main) == g_stage;  // the player may have gone through a door meanwhile
    for (const Villager& v : g_villagers) {
        bool there = false;
        each<acnh::NpcActor>(kNpcActor, [&](acnh::NpcActor& a) { there |= a.kind == 0 && a.cast == v.cast; });
        if (there) continue;
        if (v.placed_by_game || !mgr || !same_stage) {
            cast_of(v.cast).state = acnh::NpcCast::kAbsent;
            continue;
        }
        g_args->spawn = v.spawn;
        g_args->spawn.name.string_top = g_args->spawn.name.buffer;
        if (!guest_call(c, g_main + kSpawnNpc, {uint64_t(mgr), uint64_t(&g_args->spawn)}))
            cast_of(v.cast).state = acnh::NpcCast::kAbsent;
    }
}

acnh::ClothesSlot* slot_of(const Actor& a, const Setter& set) {
    return *as<acnh::ClothesSlot*>(uint64_t(a.look) + set.slot);
}

Under& under_wetsuit(const Actor& a) { return *as<Under>(uint64_t(a.look) + kUnderWetsuit); }

void wear(CPU& c, const Actor& a, const Setter& set, const acnh::SaveItem& item) {
    g_args->item = item;
    g_args->mode = 0;
    guest_call(c, g_main + set.setter, {uint64_t(a.look), uint64_t(&g_args->item), uint64_t(&g_args->mode)});
}

bool is_bare(const acnh::ClothesSlot& slot) {
    return slot.wanted.id == kNoItem || slot.wanted.id == kUndershirt || slot.wanted.id == kUnderpants;
}

Garment take_off(CPU& c, const Actor& a, const Setter& set) {
    const auto* slot = slot_of(a, set);
    Garment g{a.handle, &set, slot->wanted, {}};
    if (set.setter == kPlayerTops) g.under = under_wetsuit(a);
    g_leaving.push_back(slot->now().part);
    wear(c, a, set, {kNoItem});
    return g;
}

void undress(CPU& c, uint32_t kinds) {
    std::vector<Actor*> humans;
    each(kNpcActor, [&](Actor& a) { humans.push_back(&a); });
    each(kPlayerActor, [&](Actor& a) { humans.push_back(&a); });
    for (Actor* a : humans) {
        const uint64_t look = a->look ? *as<uint64_t>(uint64_t(a->look)) - g_main : 0;
        auto of = [&](const auto& clothes) {
            for (const Setter& set : clothes) {
                const auto* slot = set.kind & kinds ? slot_of(*a, set) : nullptr;
                // Not one that is being changed, or that another covers (main+1632248)
                if (!slot || is_bare(*slot) || !(slot->wanted == slot->now().item)) continue;
                g_garments.push_back(take_off(c, *a, set));
            }
        };
        if (look == kVillagerLook) of(kVillagerClothes);
        if (look == kPlayerLook) of(kPlayerClothes);
    }
}

// Whether what was taken off still is: near a door the game put a player's clothes back on
bool still_undressed(CPU& c) {
    bool off = true;
    for (Garment& g : g_garments) {
        const Actor* a = live_actor(g.actor);
        if (!a || is_bare(*slot_of(*a, *g.set))) continue;
        off = false;
        const Garment first = g;
        g = take_off(c, *a, *g.set);
        if (g.item == first.item) g.under = first.under;  // put back on, it kept those worn then: none
    }
    return off;
}

void dress(CPU& c) {
    for (const Garment& g : g_garments) {
        const Actor* a = live_actor(g.actor);
        if (!a || !is_bare(*slot_of(*a, *g.set))) continue;
        wear(c, *a, *g.set, g.item);
        if (g.set->setter == kPlayerTops) under_wetsuit(*a) = g.under;
    }
}

void go(Step step) {
    g_step = step;
    g_frames = 0;
    g_since = std::chrono::steady_clock::now();
}

std::string title(const std::vector<std::string>& names) {
    return names.size() > 1 ? std::to_string(names.size()) + " models" : model_title(names[0]);
}

void begin(CPU& c) {
    g_loading.assign(g_waiting.begin(), g_waiting.end());
    g_waiting.clear();
    g_leaving.clear(), g_garments.clear(), g_villagers.clear();
    g_undressings = 1;
    g_furniture_mgr = 0;

    uint32_t kinds = 0;
    for (const std::string& name : g_loading) {
        kinds |= holders_of(name);
        g_held.erase(name);
    }
    forget_resource_sizes();
    if (kinds & kClothes) undress(c, kinds);
    if (kinds & kVillagers) delete_villagers(c);
    if (kinds & kFurniture) delete_furniture(c);
    go(Step::Leaving);
}

void clear_caches(CPU& c) {
    const auto* mgr = *as<acnh::ModelMgr*>(g_main + kModelMgr);
    if (!mgr) return;
    for (int k = 0; k < 3; k++) guest_call(c, g_main + kClearCaches, {uint64_t(mgr->pools[k])});
}

// The game keeps a model it no longer uses, so the next one would be the old file's: the caches are cleared until it
// has loaded the new one. All frames while a door changes the scene, as the player's is only free for a few.
void clear_held(CPU& c) {
    std::vector<std::string> shown;
    std::erase_if(g_held, [&](const std::string& name) {
        const bool loaded = resource_loaded_since(name);
        if (loaded) shown.push_back(name);
        return loaded;
    });
    for (const std::string& name : shown) log("model_reload: %s loaded again", name.c_str());
    if (!shown.empty()) ui::ui_notice(title(shown) + " loaded again");
    if (g_held.empty() || !model_files_whole()) return;
    if (++g_held_frames % kHeldFrames == 0 || actors().empty()) clear_caches(c);
}

void report() {
    std::vector<std::string> shown, later;
    for (const std::string& name : g_loading) (resource_loaded_since(name) ? shown : later).push_back(name);
    if (later.size() && std::chrono::steady_clock::now() - g_since < std::chrono::seconds(2)) return;

    for (const std::string& name : shown) log("model_reload: %s loaded again", name.c_str());
    for (const std::string& name : later) log("model_reload: %s not in use, or still held", name.c_str());
    g_held.insert(later.begin(), later.end());
    std::string text = shown.empty() ? "" : title(shown) + " loaded again";
    if (later.size()) text += (text.empty() ? "" : "\n") + title(later) + ": after a door, or when the game loads " + (later.size() > 1 ? "them" : "it") + " next";
    ui::ui_notice(text);
    go(Step::Idle);
}

void frame(CPU& c) {
    if (g_step == Step::Idle) {
        clear_held(c);
        const std::vector<std::string> changed = take_changed_models();
        if (!changed.empty()) forget_resource_sizes();  // the game may load the new files before the models are shown
        g_waiting.insert(changed.begin(), changed.end());
        if (g_waiting.empty() || !model_files_whole()) return;
        if (can_refresh(c)) return begin(c);
        if (g_frames++ == 60) ui::ui_notice("The changed models show once you stand or walk around, offline", 5);
        return;
    }

    g_frames++;
    if (g_step == Step::Leaving) {
        const bool left = std::none_of(g_leaving.begin(), g_leaving.end(), [](uint32_t handle) { return actor_of(handle); });
        if (!left && g_frames < kLeaveFrames) return;
        if (!left) log("model_reload: actors that were deleted are still there");
        // From here the frames since the last one left
        if (!g_leaving.empty()) {
            g_leaving.clear();
            g_frames = 0;
            return;
        }
        if (g_frames < kSettleFrames) return;
        if (g_undressings < kUndressings && !still_undressed(c)) {
            g_undressings++;
            return;
        }
        clear_caches(c);
        go(Step::Cleared);
    } else if (g_step == Step::Cleared) {
        if (!make_furniture(c)) return go(Step::Leaving);
        make_villagers(c);
        dress(c);
        go(Step::Loading);
    } else {
        report();
    }
}

}  // namespace

void model_reload_install(uint64_t main) {  // game.cpp, on 3.0.3
    if (romfs_mod_roots().empty()) return;
    g_main = main;
    g_args = as<Args>(kernel_alloc(sizeof(Args)));
    add_frame_callback(frame);
}

}  // namespace nx
