// NaN texture coordinates read texel 0. Maxwell's texture unit turns a NaN coordinate into 0 when it converts it to
// fixed point; Apple's GPU does not (MoltenVK passes the NaN on). ACNH's tone mapping divides by the luminance, so a
// black pixel looks up its colour-grading LUT at NaN: on the Switch the LUT's first texel (black), on the Mac its last
// (white). Before each sample a float coordinate is replaced by select(isnan(c), 0, c), unless the shader translator has
// done so already. NX_NAN_COORDS=0: off.
#include <algorithm>
#include <cstdlib>
#include <map>

#include "nvn/shaders/spirv_edit.h"
#include "nvn/vk/nvn_pipeline.h"

namespace nx::nvn {

using namespace spv;

namespace {

bool samples(uint32_t op) {
    return (op >= OpImageSampleImplicitLod && op <= OpImageSampleProjDrefExplicitLod) || op == OpImageGather ||
           op == OpImageDrefGather;
}

}  // namespace

bool patch_nan_coords(const std::vector<uint32_t>& in, std::vector<uint32_t>& out) {
    std::vector<Inst> insts;
    if (!split(in, insts) || std::ranges::none_of(insts, [](const Inst& n) { return samples(n.op); })) return false;
    uint32_t bound = in[3], f32 = 0, boolean = 0;
    std::map<uint32_t, uint32_t> float_vectors;  // float vector type -> components
    std::map<uint32_t, uint32_t> bool_vectors;   // components -> bool vector type
    // Per id, below the header's bound (maps made this over half of what a module's patches cost); 0: none.
    const uint32_t ids = bound;
    std::vector<uint32_t> value_type(ids), tests(ids);   // value -> its type; isnan(c) -> c
    std::vector<uint8_t> constant(ids), never_nan(ids);  // never_nan: select(isnan(c), constant, c)
    auto id = [ids](uint32_t v) { return v < ids; };
    size_t first_function = in.size();
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        switch (n.op) {
            case OpTypeFloat:
                if (n.len == 3 && w[2] == 32) f32 = w[1];
                break;
            case OpTypeBool: boolean = w[1]; break;
            case OpTypeVector:
                if (n.len == 4 && f32 && w[2] == f32) float_vectors[w[1]] = w[3];
                if (n.len == 4 && boolean && w[2] == boolean) bool_vectors[w[3]] = w[1];
                break;
            case OpConstant: case OpConstantComposite: case OpConstantNull:
                if (n.len >= 3 && id(w[2])) constant[w[2]] = 1;
                break;
            case OpIsNan:
                if (n.len == 4 && id(w[2])) tests[w[2]] = w[3];
                break;
            case OpFunction:
                if (first_function == in.size()) first_function = n.at;
                break;
            case OpExtInst: case OpLoad: case OpVectorShuffle: case OpCompositeConstruct: case OpCompositeExtract:
            case OpConvertSToF: case OpConvertUToF: case OpBitcast: case OpFNegate: case OpFAdd: case OpFSub:
            case OpFMul: case OpFDiv: case OpVectorTimesScalar: case OpDot: case OpSelect: case OpPhi:
                if (n.len < 3 || !id(w[2])) break;
                value_type[w[2]] = w[1];
                if (n.op == OpSelect && n.len == 6 && id(w[4]) && constant[w[4]] && id(w[3]) && tests[w[3]] == w[5])
                    never_nan[w[2]] = 1;
                break;
        }
    }
    if (!f32 || first_function == in.size()) return false;

    // The types and constants the selects need, added before the first function.
    std::vector<uint32_t> globals;
    std::map<uint32_t, uint32_t> nulls;  // coordinate type -> its OpConstantNull
    auto bool_of = [&](uint32_t type) -> uint32_t {
        uint32_t count = type == f32 ? 1 : float_vectors.count(type) ? float_vectors[type] : 0;
        if (!count) return 0;
        if (!boolean) boolean = bound++, emit(globals, OpTypeBool, {boolean});
        if (count == 1) return boolean;
        uint32_t& v = bool_vectors[count];
        if (!v) v = bound++, emit(globals, OpTypeVector, {v, boolean, count});
        return v;
    };
    auto null_of = [&](uint32_t type) {
        uint32_t& z = nulls[type];
        if (!z) z = bound++, emit(globals, OpConstantNull, {type, z});
        return z;
    };

    std::vector<uint32_t> body;  // the functions, with the selects in
    body.reserve(in.size() - first_function);
    int patched = 0;
    for (size_t k = 0; k < insts.size(); k++) {
        const Inst& n = insts[k];
        if (n.at < first_function) continue;
        const uint32_t* w = &in[n.at];
        if (samples(n.op) && n.len >= 5 && id(w[4]) && !never_nan[w[4]]) {
            const uint32_t type = value_type[w[4]], b = type ? bool_of(type) : 0;
            if (b) {
                uint32_t isnan = bound++, fixed = bound++;
                emit(body, OpIsNan, {b, isnan, w[4]});
                emit(body, OpSelect, {type, fixed, isnan, null_of(type), w[4]});
                size_t at = body.size();
                body.insert(body.end(), w, w + n.len);
                body[at + 4] = fixed;
                patched++;
                continue;
            }
        }
        body.insert(body.end(), w, w + n.len);
    }
    if (!patched) return false;
    out.assign(in.begin(), in.begin() + first_function);
    append(out, globals);
    append(out, body);
    out[3] = bound;
    return true;
}

void nan_coords_module(std::vector<uint32_t>& code) {
    static const bool off = std::getenv("NX_NAN_COORDS") && std::getenv("NX_NAN_COORDS")[0] == '0';
    if (off) return;
    std::vector<uint32_t> patched;
    if (patch_nan_coords(code, patched)) code.swap(patched);
}

}  // namespace nx::nvn
