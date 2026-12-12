// agl, the engine's graphics library
#pragma once

#include <cstddef>
#include <cstdint>

#include "sead.h"

namespace agl {

// A texture's description. The DepthOfField draw (main+3834ac0) takes a target's size from it (main+3836574,
// main+3836588).
struct TextureData {
    uint8_t _unk_0[0x30];
    uint16_t width;
    uint16_t height;
    uint8_t _unk_34[0x1c];
    uint32_t texture_id;  // its slot in the game's texture pool (runtime dump: that slot's registration)
};
static_assert(offsetof(TextureData, width) == 0x30);
static_assert(offsetof(TextureData, height) == 0x32);
static_assert(offsetof(TextureData, texture_id) == 0x50);

// The DepthOfField draw's third argument (x27 there): the scene it blurs.
struct DepthOfFieldInput {
    uint8_t _unk_0[0x8];
    TextureData* color;  // the full-size scene colour (main+3836570)
};
static_assert(offsetof(DepthOfFieldInput, color) == 0x8);

}  // namespace agl

namespace agl::lyr {

// What a layer draws with in place of its own camera and projection (main+15644f4)
struct LayerView {
    uint64_t _unk_0;
    sead::LookAtCamera camera;  // a sead camera: only its view matrix is read
    uint8_t _unk_68[0x98];
    sead::PerspectiveProjection* projection;
};
static_assert(offsetof(LayerView, camera) == 0x8);
static_assert(offsetof(LayerView, projection) == 0x100);

struct Layer {
    uint8_t _unk_0[0x78];
    sead::LookAtCamera* camera;
    sead::PerspectiveProjection* projection;  // a 3D layer's; the 2D ones' is not one
    uint8_t _unk_88[0x2];
    uint16_t flags;
    uint8_t _unk_8c[0x16c];
    LayerView* view;  // drawn with when flags has 2 and one of 0x21 (main+15644a4)
};
static_assert(offsetof(Layer, camera) == 0x78);
static_assert(offsetof(Layer, projection) == 0x80);
static_assert(offsetof(Layer, flags) == 0x8a);
static_assert(offsetof(Layer, view) == 0x1f8);

// Its layers are c3D_Main, c2D_Back, c3D_UI, c2D_Main, c2D_Post, c2D_Debug.
struct Renderer {
    uint8_t _unk_0[0x20];
    int32_t layer_capacity;
    uint8_t _pad_24[0x4];
    Layer** layers;
};
static_assert(offsetof(Renderer, layer_capacity) == 0x20);
static_assert(offsetof(Renderer, layers) == 0x28);

}  // namespace agl::lyr
