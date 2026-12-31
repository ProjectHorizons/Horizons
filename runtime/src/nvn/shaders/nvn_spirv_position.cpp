// The two passes that change gl_Position in the vertex shader.
//
// patch_clip_z: clip-space depth -1..1. NVN depth mode 0 puts clip z in -w..w, Vulkan in 0..w.
// VK_EXT_depth_clip_control is meant to take the difference, but on MoltenVK a depth linearization read half the
// distance (the stored depth was clip z as is). What Ryujinx does without the extension is done here instead: before
// each return of the vertex entry point, gl_Position.z = (z + w) / 2.
//
// patch_x_scale: gl_Position.xy times specialization constants 0 and 1 (nvn_ultrawide.cpp).
#include <cstdlib>
#include <map>

#include "nvn/shaders/spirv_edit.h"
#include "nvn/vk/nvn_pipeline.h"

namespace nx::nvn {

using namespace spv;

Position spv::find_position(const Words& in, const std::vector<Inst>& insts) {
    Position p;
    uint32_t decorated = 0;
    std::map<uint32_t, uint32_t> pointee;  // Output pointer type -> what it points to
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpMemberDecorate && n.len >= 5 && w[3] == DecorationBuiltIn && w[4] == BuiltInPosition)
            p.block = w[1], p.member = w[2];
        else if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationBuiltIn && w[3] == BuiltInPosition) decorated = w[1];
        else if (n.op == OpTypePointer && n.len == 4 && w[2] == StorageOutput) pointee[w[1]] = w[3];
    }
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op != OpVariable || n.len < 4 || w[3] != StorageOutput) continue;
        const auto to = pointee.find(w[1]);
        if (to != pointee.end() && (p.block ? to->second == p.block : w[2] == decorated)) p.var = w[2];
    }
    return p;
}

namespace {

// A vertex module whose gl_Position changes before each return of its entry point. The order the ids are handed out in
// is part of the result: the pipeline caches players have are keyed by the modules.
struct PositionEdit {
    const Words& in;
    std::vector<Inst> insts;
    Position pos;
    uint32_t bound = 0, entry = 0, f32 = 0, u32 = 0, v4f = 0, ptr_v4f = 0, member = 0;
    size_t first_type = 0, first_function = 0;
    Words annotations, globals;  // added after the module's annotations, and before its first function

    explicit PositionEdit(const Words& module) : in(module) {}

    // False: not a vertex module that writes gl_Position.
    bool parse() {
        if (!split(in, insts)) return false;
        pos = find_position(in, insts);
        bound = in[3], first_type = first_function = in.size();
        for (const Inst& n : insts) {
            const uint32_t* w = &in[n.at];
            if (first_type == in.size() && !before_types(n.op)) first_type = n.at;
            if (n.op == OpEntryPoint && n.len >= 3 && w[1] == ModelVertex && !entry) entry = w[2];
            else if (n.op == OpTypeFloat && n.len == 3 && w[2] == 32) f32 = w[1];
            else if (n.op == OpTypeInt && n.len == 4 && w[2] == 32 && w[3] == 0) u32 = w[1];
            else if (n.op == OpTypeVector && n.len == 4 && w[2] == f32 && w[3] == 4) v4f = w[1];
            else if (n.op == OpTypePointer && n.len == 4 && w[2] == StorageOutput && w[3] == v4f && v4f) ptr_v4f = w[1];
            else if (n.op == OpConstant && n.len == 4 && u32 && w[1] == u32 && w[3] == pos.member) member = w[2];
            else if (n.op == OpFunction && first_function == in.size()) first_function = n.at;
        }
        return entry && f32 && v4f && pos.var;
    }

    // The types and constants reaching gl_Position takes, where the module lacks them.
    void declare() {
        if (!ptr_v4f) ptr_v4f = bound++, emit(globals, OpTypePointer, {ptr_v4f, StorageOutput, v4f});
        if (!pos.block) return;
        if (!u32) u32 = bound++, emit(globals, OpTypeInt, {u32, 32, 0});
        if (!member) member = bound++, emit(globals, OpConstant, {u32, member, pos.member});
    }

    // `change(out, v)` writes the code that makes the new position of `v`, and returns its id.
    template <class Change>
    bool write(Words& out, Change&& change) {
        out.assign(in.begin(), in.begin() + 5);
        uint32_t function = 0;
        bool any = false;
        for (const Inst& n : insts) {
            const uint32_t* w = &in[n.at];
            if (n.at == first_type) append(out, annotations);
            if (n.at == first_function) append(out, globals);
            if (n.op == OpFunction) function = w[2];
            if (n.op == OpReturn && function == entry) {
                uint32_t p = pos.var;
                if (pos.block) p = bound++, emit(out, OpAccessChain, {ptr_v4f, p, pos.var, member});
                const uint32_t v = bound++;
                emit(out, OpLoad, {v4f, v, p});
                const uint32_t changed = change(out, v);
                emit(out, OpStore, {p, changed});
                any = true;
            }
            if (n.op == OpFunctionEnd) function = 0;
            out.insert(out.end(), w, w + n.len);
        }
        out[3] = bound;
        return any;
    }
};

}  // namespace

bool patch_clip_z(const Words& in, Words& out) {
    PositionEdit m(in);
    if (!m.parse()) return false;
    m.declare();
    const uint32_t f32 = m.f32;
    uint32_t half = 0;
    for (const Inst& n : m.insts)
        if (n.op == OpConstant && n.len == 4 && in[n.at + 1] == f32 && in[n.at + 3] == kFloatHalf) half = in[n.at + 2];
    if (!half) half = m.bound++, emit(m.globals, OpConstant, {f32, half, kFloatHalf});
    return m.write(out, [&](Words& code, uint32_t v) {
        const uint32_t z = m.bound++, w = m.bound++, sum = m.bound++, mapped = m.bound++, r = m.bound++;
        emit(code, OpCompositeExtract, {f32, z, v, 2});
        emit(code, OpCompositeExtract, {f32, w, v, 3});
        emit(code, OpFAdd, {f32, sum, z, w});
        emit(code, OpFMul, {f32, mapped, sum, half});
        emit(code, OpCompositeInsert, {m.v4f, r, mapped, v, 2});
        return r;
    });
}

bool patch_x_scale(const Words& in, Words& out) {
    PositionEdit m(in);
    if (!m.parse()) return false;
    const uint32_t f32 = m.f32, spec_x = m.bound++, spec_y = m.bound++;
    m.declare();
    emit(m.annotations, OpDecorate, {spec_x, DecorationSpecId, 0});
    emit(m.annotations, OpDecorate, {spec_y, DecorationSpecId, 1});
    emit(m.globals, OpSpecConstant, {f32, spec_x, kFloatOne});
    emit(m.globals, OpSpecConstant, {f32, spec_y, kFloatOne});
    return m.write(out, [&](Words& code, uint32_t v) {
        const uint32_t x = m.bound++, sx = m.bound++, y = m.bound++, sy = m.bound++, r1 = m.bound++, r = m.bound++;
        emit(code, OpCompositeExtract, {f32, x, v, 0});
        emit(code, OpFMul, {f32, sx, x, spec_x});
        emit(code, OpCompositeExtract, {f32, y, v, 1});
        emit(code, OpFMul, {f32, sy, y, spec_y});
        emit(code, OpCompositeInsert, {m.v4f, r1, sx, v, 0});
        emit(code, OpCompositeInsert, {m.v4f, r, sy, r1, 1});
        return r;
    });
}

// NVN depth mode 0 puts clip-space z in -w..w. MoltenVK offers VK_EXT_depth_clip_control, but a depth linearization
// read half the distance with it. NX_CLIP_Z_PATCH=1: the extension is not used and the vertex shaders map z themselves
// (patch_clip_z). (The viewport depth range cannot do it: it clips every 2D pass with z below 0.)
// Without the extension (Arm Mali) Vulkan clips z below 0 and the 2D passes vanish: the shaders map z themselves
// unless NX_CLIP_Z_PATCH=0.
bool depth_remap() {
    static const bool on = [] {
        const char* e = std::getenv("NX_CLIP_Z_PATCH");
        if (e) return e[0] == '1';
        const bool remap = !vk_depth_clip_control();
        if (remap) log("nvn/vk: no depth clip control: vertex shaders map clip z to 0..w");
        return remap;
    }();
    return on;
}

void clip_z_module(const ShaderInfo* s, std::vector<uint32_t>& code) {
    if (!depth_remap()) return;
    Words clipped;
    if (patch_clip_z(code, clipped))
        code.swap(clipped);
    else
        log("nvn/vk: shader %s: clip z not patched (no gl_Position found)", s->hash.c_str());
}

}  // namespace nx::nvn
