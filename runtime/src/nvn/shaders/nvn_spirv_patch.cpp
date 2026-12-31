// Vertex inputs with integer formats. The offline translator declares every vertex input as a float vec4: on Maxwell
// an attribute of an integer format arrives in the shader as the integer's bits, and the code reinterprets them
// (skinning: `floatBitsToInt(blend_index) * 48`). With a float input, Vulkan/Metal convert the integer to a float value
// (3 -> 3.0 = 0x40400000), so every bone index would be garbage and skinned models drawn with matrices read from past
// the palette.
//
// patch_int_inputs() rewrites a module so the chosen locations are declared as ivec4/uvec4 and every load is bitcast
// back to the float the rest of the code expects: the Maxwell semantics exactly.
#include <algorithm>
#include <map>
#include <set>
#include <mutex>

#include "nvn/shaders/spirv_edit.h"
#include "nvn/vk/nvn_pipeline.h"
#include "util/env.h"

namespace nx::nvn {

using namespace spv;

namespace {

// True if the instruction at `w` passes pointer `id` to something other than a load or an access chain: OpStore,
// OpCopyMemory, OpFunctionCall, OpCopyObject, OpPtrAccessChain, OpExtInst (InterpolateAt*); with `load`, OpLoad too.
// Only operand positions that hold ids are compared (a literal, such as an OpExtInst number, can equal the id).
bool other_pointer_use(const uint32_t* w, uint32_t op, uint32_t len, uint32_t id, bool load) {
    auto any = [&](uint32_t from, uint32_t to) {
        for (uint32_t k = from; k < std::min(to, len); k++)
            if (w[k] == id) return true;
        return false;
    };
    switch (op) {
        case OpLoad: return load && any(3, 4);
        case OpStore: case OpCopyMemory: return any(1, 3);
        case OpFunctionCall: return any(4, len);
        case OpExtInst: return any(5, len);
        case OpCopyObject: case OpPtrAccessChain: return any(3, len);
        default: return false;
    }
}

}  // namespace

// 0 float (as is), 1 unsigned integer bits, 2 signed integer bits.
uint32_t vertex_int_kind(uint32_t nvn_format) {
    switch (vk_vertex_format(nvn_format)) {
        case VK_FORMAT_R8_UINT: case VK_FORMAT_R8G8_UINT: case VK_FORMAT_R8G8B8_UINT: case VK_FORMAT_R8G8B8A8_UINT:
        case VK_FORMAT_R16_UINT: case VK_FORMAT_R16G16_UINT: case VK_FORMAT_R16G16B16_UINT:
        case VK_FORMAT_R16G16B16A16_UINT: case VK_FORMAT_A2B10G10R10_UINT_PACK32:
            return 1;
        case VK_FORMAT_R8_SINT: case VK_FORMAT_R8G8_SINT: case VK_FORMAT_R8G8B8_SINT: case VK_FORMAT_R8G8B8A8_SINT:
        case VK_FORMAT_R16_SINT: case VK_FORMAT_R16G16_SINT: case VK_FORMAT_R16G16B16_SINT:
        case VK_FORMAT_R16G16B16A16_SINT: case VK_FORMAT_A2B10G10R10_SINT_PACK32:
            return 2;
        case VK_FORMAT_R32_UINT: case VK_FORMAT_R32G32_UINT: case VK_FORMAT_R32G32B32_UINT:
        case VK_FORMAT_R32G32B32A32_UINT:
            return nvn_format >= 0x55 && nvn_format <= 0x68 ? 0 : 1;  // 32-bit "scaled" wants the value: keep float
        case VK_FORMAT_R32_SINT: case VK_FORMAT_R32G32_SINT: case VK_FORMAT_R32G32B32_SINT:
        case VK_FORMAT_R32G32B32A32_SINT:
            return nvn_format >= 0x55 && nvn_format <= 0x68 ? 0 : 2;
        default: return 0;
    }
}

bool patch_int_inputs(const std::vector<uint32_t>& in, const uint8_t kinds[16], std::vector<uint32_t>& out) {
    std::vector<Inst> insts;
    if (!split(in, insts)) return false;
    uint32_t bound = in[3];
    std::map<uint32_t, uint32_t> location;               // id -> Location
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> ints;  // (width, signed) -> id
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> vecs;  // (component, count) -> id
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> ptrs;  // (storage, pointee) -> id
    std::map<uint32_t, size_t> defined_at;               // type id -> word index
    uint32_t f32 = 0;
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationLocation) location[w[1]] = w[3];
        else if (n.op == OpTypeInt && n.len == 4) ints[{w[2], w[3]}] = w[1];
        else if (n.op == OpTypeFloat && n.len == 3 && w[2] == 32) f32 = w[1];
        else if (n.op == OpTypeVector && n.len == 4) vecs[{w[2], w[3]}] = w[1];
        else if (n.op == OpTypePointer && n.len == 4) ptrs[{w[2], w[3]}] = w[1];
        if (n.op >= OpTypeInt && n.op <= OpTypePointer) defined_at[w[1]] = n.at;
    }
    if (!f32) return false;
    uint32_t v4f = vecs.count({f32, 4}) ? vecs[{f32, 4}] : 0;
    uint32_t ptr_v4f = v4f && ptrs.count({StorageInput, v4f}) ? ptrs[{StorageInput, v4f}] : 0;
    if (!ptr_v4f) return false;

    // The input variables to change, and the types they need (added before the first function when missing).
    std::map<uint32_t, uint32_t> patched;  // variable or access chain id -> signedness (0 unsigned, 1 signed)
    size_t insert_at = in.size();          // the new types go right before the first patched variable
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op != OpVariable || n.len < 4 || w[3] != StorageInput || w[1] != ptr_v4f) continue;
        auto l = location.find(w[2]);
        if (l == location.end() || l->second >= 16 || !kinds[l->second]) continue;
        patched[w[2]] = kinds[l->second] == 2 ? 1 : 0;
        insert_at = std::min(insert_at, n.at);
    }
    if (patched.empty()) return false;
    std::vector<uint32_t> types;
    struct Types { uint32_t scalar, vec4, ptr_scalar, ptr_vec4; } t[2] = {};
    bool ok = true;  // false if an existing type we reuse is declared after the insertion point
    for (uint32_t s = 0; s < 2; s++) {
        bool used = false;
        for (auto& p : patched) used |= p.second == s;
        if (!used) continue;
        auto get = [&](auto& table, std::pair<uint32_t, uint32_t> key, uint32_t op, uint32_t a, uint32_t b) {
            auto it = table.find(key);
            if (it != table.end()) {
                if (defined_at.count(it->second) && defined_at[it->second] > insert_at) ok = false;
                return it->second;
            }
            uint32_t id = bound++;
            emit(types, op, {id, a, b});
            table[key] = id;
            return id;
        };
        t[s].scalar = get(ints, {32, s}, OpTypeInt, 32, s);
        t[s].vec4 = get(vecs, {t[s].scalar, 4}, OpTypeVector, t[s].scalar, 4);
        t[s].ptr_scalar = get(ptrs, {StorageInput, t[s].scalar}, OpTypePointer, StorageInput, t[s].scalar);
        t[s].ptr_vec4 = get(ptrs, {StorageInput, t[s].vec4}, OpTypePointer, StorageInput, t[s].vec4);
    }

    if (!ok) return false;
    out.assign(in.begin(), in.begin() + 5);
    for (const Inst& n : insts) {
        if (n.at == insert_at) append(out, types);
        std::vector<uint32_t> w(in.begin() + n.at, in.begin() + n.at + n.len);
        if (n.op == OpVariable && patched.count(w[2])) {
            w[1] = t[patched[w[2]]].ptr_vec4;
        } else if ((n.op == OpAccessChain || n.op == OpInBoundsAccessChain) && n.len >= 4 && patched.count(w[3])) {
            uint32_t s = patched[w[3]];
            if (n.len == 4) return false;  // a chain with no index: not produced by the translator
            w[1] = t[s].ptr_scalar;  // one index into a vec4: a scalar
            patched[w[2]] = s;
        } else if (n.op == OpLoad && n.len >= 4 && patched.count(w[3])) {
            uint32_t s = patched[w[3]], type = w[1], result = w[2], loaded = bound++;
            w[1] = type == v4f ? t[s].vec4 : t[s].scalar;
            w[2] = loaded;
            out.insert(out.end(), w.begin(), w.end());
            emit(out, OpBitcast, {type, result, loaded});
            continue;
        } else if (n.op == OpStore || n.op == OpCopyMemory || n.op == OpFunctionCall || n.op == OpCopyObject ||
                   n.op == OpPtrAccessChain) {
            // On a patched pointer these would keep the float type (the translator emits none of them for inputs):
            // leave this module as it is.
            for (uint32_t k = 1; k < n.len; k++)
                if (patched.count(w[k])) return false;
        }
        out.insert(out.end(), w.begin(), w.end());
    }
    out[3] = bound;
    return true;
}

// Whether the code reinterprets vertex input `location` as an integer's bits (the skinning above), through loads,
// access chains, function variables and composites: the module its draws need is then patch_int_inputs's.
bool reads_input_as_int(const std::vector<uint32_t>& in, uint32_t location) {
    std::vector<Inst> insts;
    if (!split(in, insts)) return false;
    const uint32_t bound = in[3];
    std::vector<uint8_t> is_int(bound), at_location(bound), ptr(bound), val(bound);
    auto ok = [&](uint32_t id) { return id < bound; };
    for (const auto& [i, op, len] : insts) {
        const uint32_t* w = &in[i];
        if (op == OpDecorate && len >= 4 && w[2] == DecorationLocation && w[3] == location && ok(w[1])) at_location[w[1]] = 1;
        else if (op == OpTypeInt && len >= 2 && ok(w[1])) is_int[w[1]] = 1;
        else if (op == OpVariable && len >= 4 && w[3] == StorageInput && ok(w[2]) && at_location[w[2]]) ptr[w[2]] = 1;
    }
    for (bool changed = true; changed;) {  // until nothing more is reached: a store can come before its loads
        changed = false;
        auto mark = [&](std::vector<uint8_t>& set, uint32_t id) {
            if (ok(id) && !set[id]) set[id] = 1, changed = true;
        };
        for (const auto& [i, op, len] : insts) {
            const uint32_t* w = &in[i];
            if ((op == OpAccessChain || op == OpInBoundsAccessChain) && len >= 4 && ok(w[3]) && ptr[w[3]]) mark(ptr, w[2]);
            else if (op == OpLoad && len >= 4 && ok(w[3]) && ptr[w[3]]) mark(val, w[2]);
            else if (op == OpStore && len >= 3 && ok(w[2]) && val[w[2]]) mark(ptr, w[1]);
            else if ((op == OpCompositeExtract || op == OpCopyObject) && len >= 4 && ok(w[3]) && val[w[3]]) mark(val, w[2]);
            else if (op == OpVectorShuffle && len >= 5 && ((ok(w[3]) && val[w[3]]) || (ok(w[4]) && val[w[4]]))) mark(val, w[2]);
            else if (op == OpCompositeConstruct && len >= 4) {
                for (uint32_t k = 3; k < len; k++)
                    if (ok(w[k]) && val[w[k]]) mark(val, w[2]);
            } else if (op == OpBitcast && len >= 4 && ok(w[1]) && is_int[w[1]] && ok(w[3]) && val[w[3]]) return true;
        }
    }
    return false;
}

// ---- constant buffer reads past the bound size ------------------------------------------------------------------
// On Maxwell a constant buffer read past the bound size returns 0. The translator declares every bank as vec4[4096] and
// Metal checks nothing, so a computed index past the data reads whatever follows in the upload buffer. Shaders rely on
// those reads returning 0: a loop over a light list that reads garbage counts can run long enough for Metal to kill the
// command buffer (VK_ERROR_DEVICE_LOST). Fix: the array index of such reads is clamped to 4095 (UMin: negative indices
// clamp too) and those bindings are bound zero-padded to 64 KB, so every read past the data returns 0.
bool clamp_uniform_indices(const std::vector<uint32_t>& in, std::vector<uint32_t>* out, uint64_t* bindings) {
    if (bindings) *bindings = 0;
    std::vector<Inst> insts;
    if (!split(in, insts)) return false;
    // Per id (below the header's bound; the loader runs this on every shader it meets, maps made it ~0.3 ms each).
    const uint32_t ids = in[3];
    uint32_t glsl = 0, bound = ids;
    std::vector<uint32_t> binding(ids, ~0u), set(ids), type_of(ids);  // ~0u: no Binding; type 0: not a value
    std::vector<uint32_t> int_4095(ids);  // 32-bit int type -> its 4095 constant (0: none yet)
    std::vector<uint8_t> is_int(ids), uniform_var(ids), constant(ids);
    auto id = [ids](uint32_t v) { return v < ids; };
    size_t first_function = in.size();
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpExtInstImport && n.len >= 3 && string_of(w + 2, n.len - 2) == "GLSL.std.450") glsl = w[1];
        else if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationBinding) { if (id(w[1])) binding[w[1]] = w[3]; }
        else if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationDescriptorSet) { if (id(w[1])) set[w[1]] = w[3]; }
        else if (n.op == OpTypeInt && n.len == 4 && w[2] == 32) { if (id(w[1])) is_int[w[1]] = 1; }
        else if (n.op == OpVariable && n.len >= 4 && w[3] == StorageUniform) { if (id(w[2])) uniform_var[w[2]] = 1; }
        else if (n.op == OpConstant && n.len >= 4) {
            if (id(w[2])) constant[w[2]] = 1;
            if (id(w[1]) && is_int[w[1]] && w[3] == 4095) int_4095[w[1]] = w[2];
        } else if (n.op == OpFunction) first_function = std::min(first_function, n.at);
        if (n.at > first_function && has_result(n) && id(w[2]) && !type_of[w[2]])
            type_of[w[2]] = w[1];
    }
    if (!glsl) return false;
    // The chains to clamp: base a set 0 uniform variable, then member 0, then a computed array index.
    std::vector<std::pair<size_t, uint32_t>> clamp;  // word index of the chain -> index type, in file order
    uint64_t mask = 0;
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if ((n.op != OpAccessChain && n.op != OpInBoundsAccessChain) || n.len < 6 || !id(w[3]) || !uniform_var[w[3]])
            continue;
        if (!id(w[5]) || constant[w[5]] || set[w[3]] != 0 || binding[w[3]] >= 64) continue;
        const uint32_t t = type_of[w[5]];
        if (!t || !id(t) || !is_int[t]) continue;
        clamp.push_back({n.at, t});
        mask |= 1ull << binding[w[3]];
    }
    if (bindings) *bindings = mask;
    if (clamp.empty() || !out) return !clamp.empty();
    std::vector<uint32_t> constants;
    for (uint32_t type = 0; type < ids; type++)  // ascending type ids, as the map this replaced
        if (is_int[type] && !int_4095[type]) {
            int_4095[type] = bound++;
            emit(constants, OpConstant, {type, int_4095[type], 4095});
        }
    out->assign(in.begin(), in.begin() + 5);
    out->reserve(in.size() + constants.size() + clamp.size() * 7);
    auto c = clamp.begin();
    for (const Inst& n : insts) {
        if (n.at == first_function) append(*out, constants);
        const size_t start = out->size();
        out->insert(out->end(), in.begin() + long(n.at), in.begin() + long(n.at + n.len));
        if (c != clamp.end() && c->first == n.at) {
            const uint32_t clamped = bound++;
            const uint32_t index = (*out)[start + 5];
            (*out)[start + 5] = clamped;
            Words min;
            emit(min, OpExtInst, {c->second, clamped, glsl, GlslUMin, index, int_4095[c->second]});
            out->insert(out->begin() + long(start), min.begin(), min.end());
            ++c;
        }
    }
    (*out)[3] = bound;
    return true;
}

// ---- shared memory sized by the translator's default -------------------------------------------------------------
// The translator sizes a compute shader's shared memory with IGpuAccessor.QueryComputeSharedMemorySize(), which the
// harness does not answer: Ryujinx's default is 0xc000, so compute shaders that use shared memory declare uint[12288]
// (48 KB), past the 32 KB of threadgroup memory of Apple GPUs, and Metal refuses the pipeline. The size the NVN
// compiler gave the program is in the control section (+0x754; 0 exactly for the shaders without shared memory), the
// size Maxwell allocates per work group.
// resize_shared_memory() redeclares the Workgroup array with ceil(bytes / 4) elements. Only shrinks.
bool resize_shared_memory(const std::vector<uint32_t>& in, uint32_t bytes, std::vector<uint32_t>& out) {
    if (!bytes) return false;
    std::vector<Inst> insts;
    if (!split(in, insts)) return false;
    std::map<uint32_t, std::pair<uint32_t, uint32_t>> constant, array, ptr;  // id -> (type, value) / (elem, length id)
    std::map<uint32_t, uint32_t> int_width;                                  //   / (storage, pointee)
    uint32_t var = 0, count = 0;
    size_t var_at = 0;
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpTypeInt && n.len == 4) int_width[w[1]] = w[2];
        else if (n.op == OpConstant && n.len == 4) constant[w[2]] = {w[1], w[3]};
        else if (n.op == OpTypeArray && n.len == 4) array[w[1]] = {w[2], w[3]};
        else if (n.op == OpTypePointer && n.len == 4) ptr[w[1]] = {w[2], w[3]};
        else if (n.op == OpVariable && n.len >= 4 && w[3] == StorageWorkgroup) var = w[2], var_at = n.at, count++;
    }
    if (count != 1) return false;  // none, or several (the translator declares one): leave the module as it is
    auto p = ptr.find(in[var_at + 1]);
    if (p == ptr.end()) return false;
    auto a = array.find(p->second.second);
    if (a == array.end() || int_width[a->second.first] != 32) return false;  // uint[N]
    auto c = constant.find(a->second.second);
    uint32_t elems = (bytes + 3) / 4;
    if (c == constant.end() || elems >= c->second.second) return false;
    // Uses other than access chains (a load or copy of the whole array) would need the old type.
    // (The translator emits none.)
    for (const Inst& n : insts)
        if (other_pointer_use(&in[n.at], n.op, n.len, var, true)) return false;
    uint32_t bound = in[3], length = bound++, type = bound++, pointer = bound++;
    out.assign(in.begin(), in.begin() + var_at);
    emit(out, OpConstant, {c->second.first, length, elems});
    emit(out, OpTypeArray, {type, a->second.first, length});
    emit(out, OpTypePointer, {pointer, StorageWorkgroup, type});
    const size_t moved_to = out.size();
    out.insert(out.end(), in.begin() + var_at, in.end());
    out[moved_to + 1] = pointer;  // the variable's result type
    out[3] = bound;
    return true;
}

// ---- fragment inputs the vertex stage does not write -----------------------------------------------------------
// Metal links the stages by name: a fragment input with no vertex output of the same location fails the pipeline
// ("Fragment input(s) `user(locn6)` mismatching vertex shader output type(s) or not written by vertex shader"). On
// Maxwell such an attribute reads as (0, 0, 0, 1): Ryujinx initializes every output the next stage reads to that
// (Translator.cs, InitializeOutputComponent). default_unwritten_inputs() turns the chosen input locations of a
// fragment module into Private variables with that initializer.
bool default_unwritten_inputs(const std::vector<uint32_t>& in, uint32_t locations, std::vector<uint32_t>& out) {
    if (!locations) return false;
    std::vector<Inst> insts;
    if (!split(in, insts)) return false;
    std::map<uint32_t, uint32_t> location, scalar_width;         // id -> Location / int or float width
    std::map<uint32_t, std::pair<uint32_t, uint32_t>> vec, ptr;  // id -> (component, count) / (storage, pointee)
    bool fragment = false;
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpEntryPoint && n.len >= 3) fragment |= w[1] == ModelFragment;
        else if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationLocation) location[w[1]] = w[3];
        else if (n.op == OpTypeInt && n.len == 4) scalar_width[w[1]] = w[2];
        else if (n.op == OpTypeFloat && n.len == 3) scalar_width[w[1]] = w[2];
        else if (n.op == OpTypeVector && n.len == 4) vec[w[1]] = {w[2], w[3]};
        else if (n.op == OpTypePointer && n.len == 4) ptr[w[1]] = {w[2], w[3]};
    }
    if (!fragment) return false;

    // The variables: 32-bit scalars or vectors (the translator declares user attributes as vec4).
    uint32_t bound = in[3];
    std::map<uint32_t, uint32_t> patched;  // variable or access chain id -> Private pointer type of its result
    std::map<uint32_t, uint32_t> private_ptr;  // pointee -> new Private pointer type
    std::map<uint32_t, uint32_t> init;         // variable -> initializer
    std::vector<uint32_t> globals;
    size_t insert_at = in.size();
    auto pointer_to = [&](uint32_t pointee) {
        auto& id = private_ptr[pointee];
        if (!id) {
            id = bound++;
            emit(globals, OpTypePointer, {id, StoragePrivate, pointee});
        }
        return id;
    };
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op != OpVariable || n.len != 4 || w[3] != StorageInput) continue;
        auto l = location.find(w[2]);
        if (l == location.end() || l->second >= 32 || !(locations >> l->second & 1)) continue;
        auto p = ptr.find(w[1]);
        if (p == ptr.end()) return false;
        uint32_t pointee = p->second.second, comp = pointee, count = 1;
        if (auto v = vec.find(pointee); v != vec.end()) comp = v->second.first, count = v->second.second;
        if (scalar_width[comp] != 32) return false;  // arrays, blocks, 16/64-bit: not produced for attributes
        insert_at = std::min(insert_at, n.at);
        uint32_t zero = bound++, one = bound++, value = bound++;
        emit(globals, OpConstant, {comp, zero, 0});
        emit(globals, OpConstant, {comp, one, kFloatOne});  // the bits, for ints too
        if (count == 1) {
            value = zero;
        } else {
            Words parts(count, zero);
            if (count == 4) parts[3] = one;
            emit(globals, OpConstantComposite, {pointee, value}, parts);
        }
        pointer_to(comp);  // for the access chains
        patched[w[2]] = pointer_to(pointee);
        init[w[2]] = value;
    }
    if (patched.empty()) return false;

    const bool interface_private = in[1] >= 0x10400;  // SPIR-V 1.4+: every global is in the interface list
    out.assign(in.begin(), in.begin() + 5);
    for (const Inst& n : insts) {
        if (n.at == insert_at) append(out, globals);
        std::vector<uint32_t> w(in.begin() + n.at, in.begin() + n.at + n.len);
        if (n.op == OpEntryPoint && !interface_private) {
            size_t k = 3;
            while (k < w.size() && (w[k] >> 24) != 0) k++;  // the name: a nul-terminated string
            Words operands(w.begin() + 1, w.begin() + std::min(k + 1, w.size()));
            for (size_t j = k + 1; j < w.size(); j++)
                if (!patched.count(w[j])) operands.push_back(w[j]);
            w.clear();
            emit(w, OpEntryPoint, {}, operands);
        } else if (n.op == OpDecorate && n.len >= 3 && patched.count(w[1])) {
            continue;  // Location, interpolation: Input/Output only
        } else if (n.op == OpVariable && patched.count(w[2]) && init.count(w[2])) {
            const uint32_t var = w[2];
            w.clear();
            emit(w, OpVariable, {patched[var], var, StoragePrivate, init[var]});
        } else if ((n.op == OpAccessChain || n.op == OpInBoundsAccessChain) && n.len >= 4 && patched.count(w[3])) {
            auto p = ptr.find(w[1]);
            if (p == ptr.end() || !private_ptr.count(p->second.second)) return false;
            w[1] = patched[w[2]] = private_ptr[p->second.second];
        } else {
            for (auto& [id, type] : patched)
                if (other_pointer_use(w.data(), n.op, n.len, id, false)) return false;
        }
        out.insert(out.end(), w.begin(), w.end());
    }
    out[3] = bound;
    return true;
}

// ---- vertex outputs start at (0, 0, 0, 1) -------------------------------------------------------------------------
// A vertex shader may write an output only on some paths, or only some of its components: the rest is undefined in
// SPIR-V. On Maxwell an attribute component the vertex stage did not write reads as (0, 0, 0, 1) (Ryujinx's
// translator initializes outputs so, Translator.cs InitializeOutputComponent); Mesa ANV leaves the garbage of the
// previous vertex's registers there, NaN included, and the fragment shader that normalizes the tangent frame turns it
// into NaN lighting, and Metal reads 0. zero_vertex_outputs() gives every Location output variable of a vertex module
// that initializer: (0, 0, 0, 1) for a float vec4, zero otherwise. Defined results are unchanged. Alpha 1 matters: a
// vertex shader may write only .xyz of a colour whose alpha the fragment shader multiplies by, and with alpha 0 every
// fragment would fail the alpha test.
bool zero_vertex_outputs(const std::vector<uint32_t>& in, std::vector<uint32_t>& out) {
    std::vector<Inst> insts;
    if (!split(in, insts)) return false;
    std::map<uint32_t, uint32_t> location, pointee;  // variable -> Location; pointer type -> pointee type
    std::set<uint32_t> vec4f;                        // float vec4 types
    uint32_t f32 = 0;
    std::map<uint32_t, std::pair<uint32_t, uint32_t>> vecs;  // vector type -> component type, count
    bool vertex = false;
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpEntryPoint && n.len >= 3) vertex |= w[1] == ModelVertex;
        else if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationLocation) location[w[1]] = w[3];
        else if (n.op == OpTypePointer && n.len == 4 && w[2] == StorageOutput) pointee[w[1]] = w[3];
        else if (n.op == OpTypeFloat && n.len == 3 && w[2] == 32) f32 = w[1];
        else if (n.op == OpTypeVector && n.len == 4) vecs[w[1]] = {w[2], w[3]};
    }
    for (const auto& [id, v] : vecs)
        if (f32 && v.first == f32 && v.second == 4) vec4f.insert(id);
    if (!vertex) return false;
    uint32_t bound = in[3];
    bool any = false;
    uint32_t c0 = 0, c1 = 0;  // float 0 and 1, made at the first float vec4 output
    out.assign(in.begin(), in.begin() + 5);
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpVariable && n.len == 4 && w[3] == StorageOutput && location.count(w[2]) && pointee.count(w[1])) {
            const uint32_t type = pointee[w[1]];
            uint32_t init = bound++;
            if (vec4f.count(type)) {
                if (!c0) {
                    c0 = bound++, c1 = bound++;
                    emit(out, OpConstant, {f32, c0, 0u});
                    emit(out, OpConstant, {f32, c1, kFloatOne});
                }
                emit(out, OpConstantComposite, {type, init, c0, c0, c0, c1});
            } else {
                emit(out, OpConstantNull, {type, init});
            }
            emit(out, OpVariable, {w[1], w[2], StorageOutput, init});
            any = true;
            continue;
        }
        out.insert(out.end(), w, w + n.len);
    }
    out[3] = bound;
    return any;
}

// ---- position invariance ----------------------------------------------------------------------------------------
// The colour pass after a depth pre-pass tests EQUAL against depth another vertex shader wrote. Two shaders computing
// the same position can round differently when the driver contracts or reassociates them differently; Vulkan
// guarantees equal results only for outputs decorated Invariant. NVIDIA's compiler happens to agree, Mesa ANV (Intel)
// does not. Decorating every vertex shader's Position Invariant makes the two passes agree (experimental,
// NX_INVARIANT=1 turns it on).
bool make_position_invariant(const std::vector<uint32_t>& in, std::vector<uint32_t>& out) {
    std::vector<Inst> insts;
    if (!split(in, insts)) return false;
    out.assign(in.begin(), in.begin() + 5);
    bool changed = false;
    for (const auto& [i, op, len] : insts) {
        const uint32_t* w = &in[i];
        out.insert(out.end(), w, w + len);
        if (op == OpDecorate && len == 4 && w[2] == DecorationBuiltIn && w[3] == BuiltInPosition) {
            emit(out, OpDecorate, {w[1], DecorationInvariant});
            changed = true;
        } else if (op == OpMemberDecorate && len == 5 && w[3] == DecorationBuiltIn && w[4] == BuiltInPosition) {
            emit(out, OpMemberDecorate, {w[1], w[2], DecorationInvariant});
            changed = true;
        }
    }
    return changed;
}

// ---- NoContraction on vertex arithmetic -------------------------------------------------------------------------
// When shaders are translated with QueryHostReducedPrecision() => true, Decoration.NoContraction is omitted.
// On Metal/MoltenVK, shader compilation may contract FMul + FAdd into FMA differently between a depth-only
// prepass VS (which only outputs position) and a color pass VS (which computes normals, UVs, etc.).
// Decorating vertex arithmetic with NoContraction (decoration 42) prevents divergent FMA contractions.
bool add_no_contraction(const std::vector<uint32_t>& in, std::vector<uint32_t>& out) {
    std::vector<Inst> insts;
    if (!split(in, insts)) return false;
    std::vector<uint32_t> targets;
    size_t insert_at = in.size();
    for (const auto& [i, op, len] : insts) {
        if (insert_at == in.size() && op >= 21 && op <= 32) {
            insert_at = i;
        }
        switch (op) {
            case 129:  // OpFAdd
            case 131:  // OpFSub
            case 133:  // OpFMul
            case 135:  // OpFDiv
            case 137:  // OpFRem
            case 139:  // OpFMod
            case 142:  // OpVectorTimesScalar
            case 143:  // OpMatrixTimesScalar
            case 144:  // OpVectorTimesMatrix
            case 145:  // OpMatrixTimesVector
            case 146:  // OpMatrixTimesMatrix
            case 148:  // OpDot
                if (len >= 3) targets.push_back(in[i + 2]);
                break;
            default:
                break;
        }
    }
    if (targets.empty() || insert_at == in.size()) return false;
    out.assign(in.begin(), in.begin() + insert_at);
    for (uint32_t id : targets) {
        emit(out, OpDecorate, {id, DecorationNoContraction});
    }
    out.insert(out.end(), in.begin() + insert_at, in.end());
    return true;
}

// ---- float controls ---------------------------------------------------------------------------------------------
// Maxwell shaders keep infinities and NaNs (a min against 1/0, a compare of a NaN), and the translated code relies on it.
// Vulkan lets a compiler assume finite values unless the shader asks for SignedZeroInfNanPreserve (SPV_KHR_float_controls).
// NVIDIA's compiler preserves them anyway; Mesa ANV may fold them away (NX_FLOAT_CONTROLS=1 turns this on, 0 off).
bool preserve_inf_nan(const std::vector<uint32_t>& in, std::vector<uint32_t>& out) {
    constexpr uint32_t CapSignedZeroInfNanPreserve = 4466, ModeSignedZeroInfNanPreserve = 4461;
    std::vector<Inst> insts;
    if (!split(in, insts)) return false;
    size_t after_cap = 0, after_ext = 0, after_mode = 0;
    uint32_t entry = 0;
    for (const auto& [i, op, len] : insts) {
        if (op == OpCapability) after_cap = i + len;
        else if (op == OpExtension) after_ext = i + len;
        else if (op == OpEntryPoint) { if (!entry) entry = in[i + 2]; after_mode = std::max(after_mode, i + len); }
        else if (op == OpExecutionMode) after_mode = std::max(after_mode, i + len);
    }
    if (!entry || !after_cap || !after_mode) return false;
    if (!after_ext) after_ext = after_cap;  // extensions follow the capabilities
    Words cap, ext, mode;
    emit(cap, OpCapability, {CapSignedZeroInfNanPreserve});
    emit(ext, OpExtension, {}, string_words("SPV_KHR_float_controls"));
    emit(mode, OpExecutionMode, {entry, ModeSignedZeroInfNanPreserve, 32});
    // The three insertion points in file order: capabilities, extensions, execution modes.
    size_t p[3] = {after_cap, std::max(after_ext, after_cap), after_mode};
    out.assign(in.begin(), in.begin() + long(p[0]));
    append(out, cap);
    out.insert(out.end(), in.begin() + long(p[0]), in.begin() + long(p[1]));
    append(out, ext);
    out.insert(out.end(), in.begin() + long(p[1]), in.begin() + long(p[2]));
    append(out, mode);
    out.insert(out.end(), in.begin() + long(p[2]), in.end());
    return true;
}

uint32_t unwritten_inputs(const ShaderInfo* vs, const ShaderInfo* fs) {
    uint32_t mask = 0;
    if (!vs || !fs) return 0;
    for (const ShaderIo& in : fs->refl.inputs)
        for (uint32_t l = in.location; l < in.location + in.array && l < 32; l++) mask |= 1u << l;
    for (const ShaderIo& out : vs->refl.outputs)
        for (uint32_t l = out.location; l < out.location + out.array && l < 32; l++) mask &= ~(1u << l);
    return mask;
}

std::vector<uint32_t> patched_spirv(const ShaderInfo* s, const uint8_t* kinds, uint32_t unwritten, bool* int_inputs) {
    std::vector<uint32_t> code = shader_spirv(s), next;  // each pass reads `code` and leaves its result in `next`
    bool is_int = kinds && patch_int_inputs(code, kinds, next);
    if (is_int) code.swap(next);
    if (int_inputs) *int_inputs = is_int;
    if (s->stage == ShaderStage::Compute && s->control.shared_size &&
        resize_shared_memory(code, s->control.shared_size, next)) {
        code.swap(next);
        log("nvn/vk: shader %s: shared memory declared as %u bytes", s->hash.c_str(), s->control.shared_size);
    }
    if (unwritten) {
        bool ok = default_unwritten_inputs(code, unwritten, next);
        if (ok) code.swap(next);
        // The pipeline builder pairs every program of the game: thousands of these, all as expected.
        static const bool builder = std::getenv("NX_BUILD_PIPELINES") != nullptr;
        if (!ok || !builder)
            log("nvn/vk: shader %s: inputs %#x not written by the vertex stage%s", s->hash.c_str(), unwritten,
                ok ? " read (0, 0, 0, 1)" : ", left as they are");
    }
    if (clamp_uniform_indices(code, &next, nullptr)) code.swap(next);
    static const bool zero_outputs = [] {  // NX_ZERO_VS_OUTPUTS=0 turns it off
        const char* e = std::getenv("NX_ZERO_VS_OUTPUTS");
        return !(e && e[0] == '0');
    }();
    if (zero_outputs && s->stage == ShaderStage::Vertex && zero_vertex_outputs(code, next)) code.swap(next);
    static const bool invariant = env_int("NX_INVARIANT") != 0;  // off by default: experimental
    if (invariant && s->stage == ShaderStage::Vertex && make_position_invariant(code, next)) code.swap(next);
    static const bool no_contraction = env_int("NX_NO_CONTRACTION") != 0;
    if (no_contraction && s->stage == ShaderStage::Vertex && add_no_contraction(code, next)) code.swap(next);
    static const bool fc = env_int("NX_FLOAT_CONTROLS") != 0;
    if (fc && s->stage != ShaderStage::Compute && preserve_inf_nan(code, next)) code.swap(next);
    return code;
}

// The game's effects draw a sprite twice: a depth pass whose fragment shader writes the literal colour (1, 1, 0) (and
// the sprite's alpha, for its alpha test), then the shaded sprite over it with the depth test LEQUAL. On Maxwell the
// two vertex shaders round the position alike and the second pass covers the first everywhere; compiled for another
// GPU they can differ in the last bit, and the yellow showed where the second pass failed the test (the splashes of
// running on wet sand, the shovel on a rock). True for such a shader: only colour output 0, its x, y, z stored as those
// constants and nothing else.
bool writes_depth_pass_yellow(const std::vector<uint32_t>& in) {
    std::vector<Inst> insts;
    if (!split(in, insts)) return false;
    std::map<uint32_t, uint32_t> constant, location, chain_component;  // id -> value bits, Location, component
    std::map<uint32_t, uint32_t> outputs;                               // output variable -> Location
    for (const auto& [i, op, len] : insts) {
        const uint32_t* w = &in[i];
        if (op == OpConstant && len == 4) constant[w[2]] = w[3];
        else if (op == OpDecorate && len == 4 && w[2] == DecorationLocation) location[w[1]] = w[3];
        else if (op == OpVariable && len >= 4 && w[3] == StorageOutput)
            outputs[w[2]] = location.count(w[2]) ? location[w[2]] : ~0u;
        else if ((op == OpAccessChain || op == OpInBoundsAccessChain) && len == 5 && outputs.count(w[3])) {
            if (outputs[w[3]] != 0 || !constant.count(w[4])) return false;
            chain_component[w[2]] = constant[w[4]];
        }
    }
    if (outputs.size() != 1 || outputs.begin()->second != 0) return false;
    const uint32_t want[3] = {kFloatOne, kFloatOne, 0};
    uint32_t seen = 0;
    for (const auto& [i, op, len] : insts) {
        const uint32_t* w = &in[i];
        if (op != OpStore || len < 3) continue;
        if (outputs.count(w[1])) return false;  // the whole vector at once
        auto c = chain_component.find(w[1]);
        if (c == chain_component.end() || c->second >= 3) continue;
        auto v = constant.find(w[2]);
        if (v == constant.end() || v->second != want[c->second]) return false;
        seen |= 1u << c->second;
    }
    return seen == 7;
}

// How far into each set 0 uniform block (binding < 64) the shader reads, in bytes: the end of the furthest element an
// access chain reaches with a constant index (the translator's blocks are struct { vec4 data[4096]; }). 0: unknown,
// the shader may read anywhere (a computed index, or the block used other than through such a chain). Uploads pad a
// block with zeros up to this instead of 4 KB (reads past the data return 0 on Maxwell; Metal reads what follows),
// which saves most of the padding copied per frame.
void uniform_read_extents(const std::vector<uint32_t>& in, uint32_t (&extent)[64]) {
    std::fill(std::begin(extent), std::end(extent), 0u);
    if (in.size() < 5) return;
    std::vector<Inst> insts;
    if (!split(in, insts)) return;
    // Per id below the header's bound (see clamp_uniform_indices). ~0u: none.
    const uint32_t ids = in[3];
    auto id = [ids](uint32_t v) { return v < ids; };
    std::vector<uint32_t> binding(ids, ~0u), set(ids), stride(ids, ~0u), constant(ids, ~0u), pointee(ids);
    std::vector<uint32_t> struct_first(ids, ~0u), array_elem(ids, ~0u), var_type(ids, ~0u);
    std::vector<uint8_t> has_constant(ids);  // a constant's value can be ~0u
    size_t first_function = in.size();
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationBinding) { if (id(w[1])) binding[w[1]] = w[3]; }
        else if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationDescriptorSet) { if (id(w[1])) set[w[1]] = w[3]; }
        else if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationArrayStride) { if (id(w[1])) stride[w[1]] = w[3]; }
        else if (n.op == OpConstant && n.len == 4) { if (id(w[2])) constant[w[2]] = w[3], has_constant[w[2]] = 1; }
        else if (n.op == OpTypePointer && n.len == 4) { if (id(w[1])) pointee[w[1]] = w[3]; }
        else if (n.op == OpTypeStruct && n.len >= 3) { if (id(w[1])) struct_first[w[1]] = w[2]; }
        else if (n.op == OpTypeArray && n.len == 4) { if (id(w[1])) array_elem[w[1]] = w[2]; }
        else if (n.op == OpVariable && n.len >= 4 && w[3] == StorageUniform) { if (id(w[2])) var_type[w[2]] = w[1]; }
        else if (n.op == OpFunction) first_function = std::min(first_function, n.at);
    }
    // The blocks: set 0, binding < 64, struct whose member 0 is an array with a stride.
    std::vector<uint32_t> elem_bytes(ids);  // variable -> its array's stride (0: not a block)
    for (uint32_t var = 0; var < ids; var++) {
        const uint32_t ptr = var_type[var];
        if (ptr == ~0u || binding[var] >= 64 || set[var] != 0) continue;
        const uint32_t pointed = id(ptr) ? pointee[ptr] : 0;
        const uint32_t first = id(pointed) ? struct_first[pointed] : ~0u;
        if (first == ~0u || !id(first) || array_elem[first] == ~0u) continue;
        if (stride[first] == ~0u || !stride[first]) continue;
        elem_bytes[var] = stride[first];
    }
    std::vector<uint32_t> reach(ids);  // variable -> bytes; UINT32_MAX: anywhere; 0: never reached
    for (const Inst& n : insts) {
        if (n.at < first_function) continue;
        const uint32_t* w = &in[n.at];
        const bool chain = (n.op == OpAccessChain || n.op == OpInBoundsAccessChain) && n.len >= 4;
        for (uint32_t k = 1; k < n.len; k++) {
            if (!id(w[k]) || !elem_bytes[w[k]]) continue;
            uint32_t& r = reach[w[k]];
            if (!(chain && k == 3)) {  // any other use of the block (or a literal that equals its id): anywhere
                r = UINT32_MAX;
                continue;
            }
            // base, member 0, constant element index
            const bool member = n.len >= 5 && id(w[4]) && has_constant[w[4]] && constant[w[4]] == 0;
            const bool index = n.len >= 6 && id(w[5]) && has_constant[w[5]] && constant[w[5]] < 4096;
            if (!member || !index) {
                r = UINT32_MAX;
                continue;
            }
            if (r != UINT32_MAX) r = std::max(r, (constant[w[5]] + 1) * elem_bytes[w[k]]);
        }
    }
    uint64_t unknown = 0;  // bindings some variable reads anywhere (two variables may share a binding)
    for (uint32_t var = 0; var < ids; var++) {
        if (!elem_bytes[var]) continue;
        const uint32_t b = binding[var];
        // Never read: nothing beyond the data is needed (16 bytes). Read anywhere: unknown.
        if (reach[var] == UINT32_MAX) unknown |= 1ull << b;
        else extent[b] = std::max(extent[b], reach[var] ? reach[var] : 16u);
    }
    for (uint32_t b = 0; b < 64; b++)
        if (unknown >> b & 1) extent[b] = 0;
}

uint64_t dynamic_uniform_bindings(const ShaderInfo* s) {
    if (s->masks_known) return s->dynamic_uniforms;
    static std::mutex lock;
    static std::map<const ShaderInfo*, uint64_t> cache;
    std::lock_guard lk(lock);
    auto it = cache.find(s);
    if (it != cache.end()) return it->second;
    uint64_t mask = 0;
    clamp_uniform_indices(s->spirv, nullptr, &mask);
    return cache[s] = mask;
}

// Bindings (set 0..1, binding < 64) of storage buffers the shader writes: OpStore or an atomic through a pointer into
// them. Compute results are copied back to guest memory after the submit only for these, and a submit with
// write-backs is waited for before the next replay (NX_ASYNC_GPU): read-only storage counted too.
uint64_t written_storage_bindings(const ShaderInfo* s) {
    if (s->masks_known) return s->written_storage;
    static std::mutex lock;
    static std::map<const ShaderInfo*, uint64_t> cache;
    std::lock_guard lk(lock);
    if (auto it = cache.find(s); it != cache.end()) return it->second;
    const std::vector<uint32_t>& in = s->spirv;
    std::vector<Inst> insts;
    split(in, insts);  // a cut module: what it has before the cut
    // Per id below the header's bound (see clamp_uniform_indices).
    const uint32_t ids = in.size() >= 5 ? in[3] : 0;
    auto id = [ids](uint32_t v) { return v < ids; };
    std::vector<uint32_t> binding(ids, ~0u), base(ids);  // variable -> binding; pointer -> its variable (0: none)
    for (const auto& [i, op, len] : insts) {
        const uint32_t* w = &in[i];
        if (op == OpDecorate && len >= 4 && w[2] == DecorationBinding && id(w[1])) binding[w[1]] = w[3];
        if (op == OpVariable && len >= 4 && id(w[2])) base[w[2]] = w[2];
        if (op >= OpAccessChain && op <= OpPtrAccessChain && len >= 4 && id(w[2]) && id(w[3]) && base[w[3]])
            base[w[2]] = base[w[3]];
    }
    uint64_t mask = 0;
    auto mark = [&](uint32_t ptr) {
        const uint32_t var = id(ptr) ? base[ptr] : 0;
        if (!var) mask = ~0ull;  // a pointer not traced to a variable: assume every binding is written
        else if (binding[var] < 64) mask |= 1ull << binding[var];
    };
    for (const auto& [i, op, len] : insts) {
        const uint32_t* w = &in[i];
        if ((op == OpStore || op == OpCopyMemory || op == OpAtomicStore) && len >= 3) mark(w[1]);
        else if (changes_atomically(op) && len >= 4) mark(w[3]);
    }
    return cache[s] = mask;
}

}  // namespace nx::nvn
