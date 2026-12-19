// video.preset: a named group of the settings that cost the most (resolution, mode, the audio reverb). Choosing one on
// the settings screen writes its keys; in config.ini a preset fills only the keys the file leaves out, so a hand-set
// key still wins. "custom" (or none): nothing. Shared by the game (config.cpp) and the launcher, which reads and
// writes the same config.ini.
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace nx {

struct ConfigPreset {
    const char* name;
    std::vector<std::pair<const char*, const char*>> keys;
};

inline const std::vector<ConfigPreset>& config_presets() {
    static const std::vector<ConfigPreset> p = {
        {"quality", {{"video.mode", "docked"}, {"video.resolution", "native"}, {"video.upscaler", "linear"},
                     {"audio.reverb", "1"}}},
        {"balanced", {{"video.mode", "handheld"}, {"video.resolution", "native"}, {"video.upscaler", "fsr"},
                      {"audio.reverb", "1"}}},
        // Weak PCs (dual/quad-core CPUs, Intel UHD/Iris, old APUs, 4-6 GB): TV mode drawn at 540 rows (half of 1080)
        // and upscaled with FSR 1, no frame generation, the CPU-rendered reverb bypassed. TV mode at 540 rows costs
        // the GPU less than handheld mode at the same rows.
        {"low", {{"video.mode", "docked"}, {"video.resolution", "540"}, {"video.upscaler", "fsr"},
                 {"video.frame_gen", "off"}, {"audio.reverb", "0"}}},
    };
    return p;
}

inline const ConfigPreset* config_preset_named(const std::string& name) {
    for (const ConfigPreset& p : config_presets())
        if (name == p.name) return &p;
    return nullptr;
}

// The value `preset` gives `key`; null when it is "custom", unknown, or leaves the key alone.
inline const char* config_preset_value(const std::string& preset, const std::string& key) {
    if (const ConfigPreset* p = config_preset_named(preset))
        for (const auto& [k, v] : p->keys)
            if (key == k) return v;
    return nullptr;
}

}  // namespace nx
