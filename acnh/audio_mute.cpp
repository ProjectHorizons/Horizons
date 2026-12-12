// Muting the music, the sound effects or the characters' dialog (settings: audio.mute_music, audio.mute_effects,
// audio.mute_dialog), live. The game's audio library (aal) sorts every sound into the named groups of
// Sound/Group/GroupSetting.bagst, which main+3aa50e8 loads into SoundGroup objects; a group's volume is its float at
// +0xa0 (written there from the setting when it is >= 0). Zeroing it silences the group (checked in game: SystemBGM
// and WorldBGM at 0 leave the island without music). Once a frame each group of a muted kind is held at 0, and the
// game's own volume goes back when it is unmuted.
#include <cstddef>
#include <cstring>
#include <string>
#include <unordered_map>

#include <nx/guest.h>
#include <nx/runtime.h>

#include "acnh_types.h"
#include "config.h"
#include "mods.h"

namespace nx {

namespace {

// The groups by name, as main+3aa4630 (the lookup) walks them
struct SoundGroupMgr {
    uint8_t _unk_00[8];
    bool ready;  // the lookup finds nothing until it is set
    uint8_t _unk_09[0x17];
    sead::OffsetList groups;  // SoundGroup
};
static_assert(offsetof(SoundGroupMgr, ready) == 0x8);
static_assert(offsetof(SoundGroupMgr, groups) == 0x20);

struct SoundGroup {
    const void* vtable;
    sead::SafeString name;
    uint8_t _unk_18[0x88];
    float volume;
};
static_assert(offsetof(SoundGroup, name) == 0x8);
static_assert(offsetof(SoundGroup, volume) == 0xa0);

// GOT entry of the sound singleton, whose +0x18 is the SoundGroupMgr (main+2910f50 hands it to the lookup)
constexpr uint64_t kSoundSystem = 0x4ac3ee8;

enum Kind { kMusic, kEffects, kDialog, kNone };

// SystemBGM* and WorldBGM* are the music (the DJ, radio and audio furniture included), Dialogue* the characters' voices
// (Dialogue_Doubutsugo: the villagers' speech). Root, System and GameWorld hold groups of the other kinds: muting them
// would mute those too.
Kind kind_of(const char* name) {
    if (std::strstr(name, "BGM")) return kMusic;
    if (std::strncmp(name, "Dialogue", 8) == 0) return kDialog;
    if (!std::strcmp(name, "Root") || !std::strcmp(name, "System") || !std::strcmp(name, "GameWorld")) return kNone;
    return kEffects;
}

uint64_t g_main = 0;
std::unordered_map<SoundGroup*, float> g_saved;  // the game's volume of each group held at 0

SoundGroupMgr* group_mgr() {
    const uint64_t slot = *as<uint64_t>(g_main + kSoundSystem);
    const uint64_t system = slot ? *as<uint64_t>(slot) : 0;
    return system ? *as<SoundGroupMgr*>(system + 0x18) : nullptr;
}

void frame(CPU&) {
    static uint64_t gen = ~0ull;
    static bool mute[3] = {};
    if (const uint64_t g = config_generation(); g != gen) {
        gen = g;
        mute[kMusic] = config_get_bool("audio.mute_music", false);
        mute[kEffects] = config_get_bool("audio.mute_effects", false);
        mute[kDialog] = config_get_bool("audio.mute_dialog", false);
    }
    if (!mute[kMusic] && !mute[kEffects] && !mute[kDialog] && g_saved.empty()) return;
    SoundGroupMgr* mgr = group_mgr();
    if (!mgr || !mgr->ready) return;
    static bool listed = false;
    if (!listed) {
        listed = true;
        std::string names;
        for (SoundGroup* group : mgr->groups.items<SoundGroup>(1024))
            names += std::string(names.empty() ? "" : ", ") + group->name.string_top;
        log("audio mute: %d sound groups: %s", mgr->groups.count, names.c_str());
    }
    for (SoundGroup* group : mgr->groups.items<SoundGroup>(1024)) {
        const Kind kind = kind_of(group->name.string_top);
        const auto saved = g_saved.find(group);
        if (kind != kNone && mute[kind]) {
            if (saved == g_saved.end()) g_saved.emplace(group, group->volume);
            group->volume = 0.0f;
        } else if (saved != g_saved.end()) {
            group->volume = saved->second;
            g_saved.erase(saved);
        }
    }
}

}  // namespace

void audio_mute_install(uint64_t main) {  // game.cpp, on 3.0.3
    g_main = main;
    add_frame_callback(frame);
}

}  // namespace nx
