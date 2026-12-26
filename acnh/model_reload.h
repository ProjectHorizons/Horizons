// What of the game holds a model, by the model's name (model_reload.cpp)
#pragma once

#include <cstdint>
#include <string_view>

namespace nx::model_reload {

enum : uint32_t {
    kFurniture = 1 << 0,
    kVillagers = 1 << 1,  // their bodies
    kTops = 1 << 2,
    kBottoms = 1 << 3,
    kCap = 1 << 4,
    kAccessory = 1 << 5,
    kShoes = 1 << 6,
    kSocks = 1 << 7,
    kBag = 1 << 8,
    kClothes = kTops | kBottoms | kCap | kAccessory | kShoes | kSocks | kBag,
};

// "Model/NpcNmlTopsCatTshirtsL.Nin_NX_NVN" -> kTops; 0 for what is only loaded again when the game wants it next
// (the player's and the special characters' bodies, fish, buildings, ...)
inline uint32_t holders_of(std::string_view name) {
    auto skip = [&](std::string_view prefix) { return name.starts_with(prefix) && (name.remove_prefix(prefix.size()), true); };
    skip("Model/");
    if (name.starts_with("Ftr") || name.starts_with("Rug") || name.starts_with("Furniture")) return kFurniture;

    const bool villager = skip("NpcNml");
    if (!villager && !skip("NpcSp")) skip("Player");
    constexpr struct {
        std::string_view prefix;
        uint32_t holders;
    } clothes[] = {{"Tops", kTops},           {"Bottoms", kBottoms}, {"Cap", kCap},     {"HairCap", kCap},
                   {"Accessory", kAccessory}, {"Shoes", kShoes},     {"Socks", kSocks}, {"Bag", kBag}};
    for (const auto& c : clothes)
        if (name.starts_with(c.prefix)) return c.holders;
    return villager ? kVillagers : 0;
}

}  // namespace nx::model_reload
