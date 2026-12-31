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

// The post effects' anti-aliasing (constructor main+393a6b0). Its parameters come from Env/GameEnv.szs >
// env.baglfila, which 3.0.3 ships with enable false and antialias_type 0.
struct FilterAA {
    uint8_t _unk_0[0x730];
    int32_t antialias_type;  // 0 FXAA, 1 reduce, 2 SMAA (main+393e8a0's switch)
    uint8_t _unk_734[0x1c];
    bool enable;
    uint8_t _unk_751[0x237];
    float param_988;  // a parameter that must be above 0: the draw (main+3939550) and SMAA (main+3941d70) check it
};
static_assert(offsetof(FilterAA, antialias_type) == 0x730);
static_assert(offsetof(FilterAA, enable) == 0x750);
static_assert(offsetof(FilterAA, param_988) == 0x988);

// What FilterAA's init (main+393b6e0) is given, on its caller's stack (main+3937394).
struct FilterAAInit {
    uint32_t count;
    uint8_t _unk_4[0x8];
    bool smaa_textures;  // SMAA's area (160x560) and search (64x16) lookup textures are made only if set
};
static_assert(offsetof(FilterAAInit, smaa_textures) == 0xc);

// The post effects' settings: the draw runs FilterAA only when filter_aa is set (main+3939550). The name is the CRC32
// of the parameter's hash at +0x980 (constructor main+3946bb0).
struct PostEffectsConfig {
    uint8_t _unk_0[0x990];
    bool filter_aa;
};
static_assert(offsetof(PostEffectsConfig, filter_aa) == 0x990);

// The 3D layer's post effects (setup main+3937090, draw main+3939550).
struct PostEffects {
    uint8_t _unk_0[0x8];
    PostEffectsConfig* config;
    uint8_t _unk_10[0x498];
    FilterAA aa;
};
static_assert(offsetof(PostEffects, config) == 0x8);
static_assert(offsetof(PostEffects, aa) == 0x4a8);

// A 3D scene of the game's: the stage, or the one the menus draw their figures in.
struct Scene3D {
    uint8_t _unk_0[0x28];
    int32_t index;  // 0 the stage, 1 the menus' (main+1567c40)
};
static_assert(offsetof(Scene3D, index) == 0x28);

// The game's own tone mapping of a scene (draw main+15672f0). It writes over the frame, or, for the menus' scene and
// for captures, blends with what is there.
struct ToneMapping {
    uint8_t _unk_0[0x40];
    Scene3D* scene;
    uint8_t _unk_48[0x2c8];
    bool capture;
    bool blends() const { return capture || scene->index != 0; }
};
static_assert(offsetof(ToneMapping, scene) == 0x40);
static_assert(offsetof(ToneMapping, capture) == 0x310);

// The effects before the post effects, whose draw is given them too. The tone mapping is a delegate: the game's own
// if its vtable says so, else agl's, which never blends (main+399b340).
struct SceneEffects {
    uint8_t _unk_0[0x2c8];
    uint64_t tone_mapping_vtable;
    ToneMapping* tone_mapping;
};
static_assert(offsetof(SceneEffects, tone_mapping_vtable) == 0x2c8);
static_assert(offsetof(SceneEffects, tone_mapping) == 0x2d0);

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

namespace agl::utl {

// A value of a parameter set (IParameterObj's list): its name and, for a float, the value its getter
// (vtable+0xf0) hands out, read live each time
struct Param {
    uint8_t _unk_0[0x8];
    const char* name;
    Param* next;
    uint8_t _unk_18[0xc];
    float value;
};
static_assert(offsetof(Param, next) == 0x10);
static_assert(offsetof(Param, value) == 0x24);

struct ParamSet {
    uint8_t _unk_0[0x28];
    Param* first;
};
static_assert(offsetof(ParamSet, first) == 0x28);

}  // namespace agl::utl
