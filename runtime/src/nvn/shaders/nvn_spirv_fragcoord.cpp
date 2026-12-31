// gl_FragCoord in the game's 16:9 units on a widened screen target (nvn_ultrawide.cpp). Ryujinx's render scale is one
// number per target (the resolution part): gl_FragCoord / scale runs to 1920 * k across a target k times wider than
// 16:9, and the game's passes that make a screen coordinate as gl_FragCoord.x * (1 / 1920) would sample past the edge
// from 1/k of the width on. The fragment module's reads of gl_FragCoord.x and .y are multiplied by specialization
// constants 2 and 3 (1 / k on the wider axis, set per pipeline; 1 elsewhere) and added constants 4 and 5 (pixels: a
// squeezed UI draw, laid out over the 16:9 middle of the target, sees its coordinates from the middle's left edge).
#include <map>

#include "nvn/shaders/spirv_edit.h"
#include "nvn/vk/nvn_pipeline.h"

namespace nx::nvn {

using namespace spv;

bool patch_fragcoord_scale(const std::vector<uint32_t>& in, std::vector<uint32_t>& out) {
    std::vector<Inst> insts;
    if (!split(in, insts)) return false;
    uint32_t bound = in[3], f32 = 0, v4f = 0, var = 0, one = 0;
    std::map<uint32_t, uint32_t> uint_constants;  // id -> value
    std::map<uint32_t, uint32_t> component;        // pointer into gl_FragCoord -> component
    size_t first_function = in.size(), first_type = in.size();
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (first_type == in.size() && !before_types(n.op)) first_type = n.at;
        if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationBuiltIn && w[3] == BuiltInFragCoord) var = w[1];
        else if (n.op == OpTypeFloat && n.len == 3 && w[2] == 32) f32 = w[1];
        else if (n.op == OpTypeVector && n.len == 4 && f32 && w[2] == f32 && w[3] == 4) v4f = w[1];
        else if (n.op == OpConstant && n.len == 4) {
            uint_constants[w[2]] = w[3];
            if (w[1] == f32 && w[3] == kFloatOne) one = w[2];
        } else if (n.op == OpFunction && first_function == in.size()) first_function = n.at;
        else if ((n.op == OpAccessChain || n.op == OpInBoundsAccessChain) && n.len == 5 && var && w[3] == var) {
            auto c = uint_constants.find(w[4]);
            if (c != uint_constants.end() && c->second < 2) component[w[2]] = c->second;
        }
    }
    if (!var || !f32 || first_function == in.size()) return false;
    const uint32_t sx = bound++, sy = bound++, ox = bound++, oy = bound++;
    std::vector<uint32_t> types;  // after the existing types (f32 is among them)
    emit(types, OpSpecConstant, {f32, sx, kFloatOne});
    emit(types, OpSpecConstant, {f32, sy, kFloatOne});
    emit(types, OpSpecConstant, {f32, ox, 0u});
    emit(types, OpSpecConstant, {f32, oy, 0u});
    uint32_t sv = 0, ov = 0, zero = 0;
    auto vec_scale = [&]() {
        if (!sv && v4f) {
            if (!one) one = bound++, emit(types, OpConstant, {f32, one, kFloatOne});
            zero = bound++, emit(types, OpConstant, {f32, zero, 0u});
            sv = bound++, ov = bound++;
            emit(types, OpSpecConstantComposite, {v4f, sv, sx, sy, one, one});
            emit(types, OpSpecConstantComposite, {v4f, ov, ox, oy, zero, zero});
        }
        return sv;
    };
    std::vector<uint32_t> body;
    int patched = 0;
    for (const Inst& n : insts) {
        if (n.at < first_function) continue;
        const uint32_t* w = &in[n.at];
        if (n.op == OpLoad && n.len >= 4) {
            auto c = component.find(w[3]);
            uint32_t scale = c != component.end() && w[1] == f32 ? (c->second == 0 ? sx : sy)
                             : w[3] == var && w[1] == v4f   ? vec_scale()
                                                            : 0;
            uint32_t offset = scale == sx ? ox : scale == sy ? oy : ov;
            if (scale) {
                uint32_t raw = bound++, scaled = bound++;
                body.insert(body.end(), w, w + n.len);
                body[body.size() - n.len + 2] = raw;
                emit(body, OpFMul, {w[1], scaled, raw, scale});
                emit(body, OpFAdd, {w[1], w[2], scaled, offset});
                patched++;
                continue;
            }
        }
        body.insert(body.end(), w, w + n.len);
    }
    if (!patched) return false;
    // SpecId decorations with the annotations, the constants just before the first function (after every type).
    out.assign(in.begin(), in.begin() + first_type);
    emit(out, OpDecorate, {sx, DecorationSpecId, 2});
    emit(out, OpDecorate, {sy, DecorationSpecId, 3});
    emit(out, OpDecorate, {ox, DecorationSpecId, 4});
    emit(out, OpDecorate, {oy, DecorationSpecId, 5});
    out.insert(out.end(), in.begin() + first_type, in.begin() + first_function);
    append(out, types);
    append(out, body);
    out[3] = bound;
    return true;
}

}  // namespace nx::nvn
