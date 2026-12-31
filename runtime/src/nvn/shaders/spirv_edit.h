// What the SPIR-V passes (nvn_spirv_*.cpp) read and write a module with: its instructions, the numbers of the ones they
// know, and emit(), which counts an instruction's words.
#pragma once

#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <span>
#include <string>
#include <vector>

namespace nx::nvn::spv {

using Words = std::vector<uint32_t>;

enum : uint32_t {
    OpName = 5, OpExtension = 10, OpExtInstImport = 11, OpExtInst = 12, OpMemoryModel = 14, OpEntryPoint = 15,
    OpExecutionMode = 16, OpCapability = 17, OpTypeVoid = 19, OpTypeBool = 20, OpTypeInt = 21, OpTypeFloat = 22,
    OpTypeVector = 23, OpTypeMatrix = 24, OpTypeImage = 25, OpTypeSampler = 26, OpTypeSampledImage = 27, OpTypeArray = 28,
    OpTypeRuntimeArray = 29, OpTypeStruct = 30, OpTypePointer = 32, OpTypeFunction = 33, OpConstant = 43,
    OpConstantComposite = 44, OpConstantNull = 46, OpSpecConstant = 50, OpSpecConstantComposite = 51, OpFunction = 54,
    OpFunctionEnd = 56, OpFunctionCall = 57, OpVariable = 59, OpLoad = 61, OpStore = 62, OpCopyMemory = 63,
    OpCopyMemorySized = 64, OpAccessChain = 65, OpInBoundsAccessChain = 66, OpPtrAccessChain = 67,
    OpInBoundsPtrAccessChain = 70, OpDecorate = 71, OpMemberDecorate = 72, OpDecorationGroup = 73, OpVectorShuffle = 79,
    OpCompositeConstruct = 80, OpCompositeExtract = 81, OpCompositeInsert = 82, OpCopyObject = 83,
    OpImageSampleImplicitLod = 87, OpImageSampleProjImplicitLod = 91, OpImageSampleProjDrefExplicitLod = 94,
    OpImageGather = 96, OpImageDrefGather = 97, OpConvertFToU = 109, OpConvertSToF = 111, OpConvertUToF = 112,
    OpUConvert = 113, OpBitcast = 124, OpFNegate = 127, OpIAdd = 128, OpFAdd = 129, OpISub = 130, OpFSub = 131,
    OpIMul = 132, OpFMul = 133, OpFDiv = 136, OpVectorTimesScalar = 142, OpDot = 148, OpIsNan = 156, OpLogicalAnd = 167,
    OpSelect = 169, OpINotEqual = 171, OpULessThan = 176, OpFOrdEqual = 180, OpFOrdNotEqual = 182, OpFOrdLessThan = 184,
    OpFOrdGreaterThan = 186, OpFOrdLessThanEqual = 188, OpFOrdGreaterThanEqual = 190, OpShiftLeftLogical = 196,
    OpBitwiseOr = 197, OpBitwiseAnd = 199, OpNot = 200, OpAtomicStore = 228, OpAtomicExchange = 229, OpAtomicUMin = 237,
    OpAtomicXor = 242, OpPhi = 245, OpLoopMerge = 246, OpSelectionMerge = 247, OpLabel = 248, OpBranch = 249,
    OpBranchConditional = 250, OpKill = 252, OpReturn = 253, OpAtomicFlagTestAndSet = 318,
    OpAtomicFlagClear = 319, OpBeginInterlock = 5364, OpEndInterlock = 5365, OpAtomicFMin = 5614, OpAtomicFMax = 5615,
    OpAtomicFAdd = 6035,
};
enum : uint32_t {
    DecorationSpecId = 1, DecorationBlock = 2, DecorationBufferBlock = 3, DecorationArrayStride = 6, DecorationBuiltIn = 11,
    DecorationInvariant = 18, DecorationNonWritable = 24, DecorationLocation = 30, DecorationComponent = 31,
    DecorationBinding = 33, DecorationDescriptorSet = 34, DecorationOffset = 35, DecorationNoContraction = 42,
};
enum : uint32_t {
    StorageUniformConstant = 0, StorageInput = 1, StorageUniform = 2, StorageOutput = 3, StorageWorkgroup = 4,
    StoragePrivate = 6, StoragePushConstant = 9, StorageStorageBuffer = 12, StoragePhysicalStorageBuffer = 5349,
};
enum : uint32_t {
    BuiltInPosition = 0, BuiltInPointSize = 1, BuiltInFragCoord = 15, BuiltInVertexIndex = 42, BuiltInInstanceIndex = 43,
};
enum : uint32_t { ModelVertex = 0, ModelFragment = 4 };
enum : uint32_t { GlslUMin = 38, GlslFMax = 40, GlslFClamp = 43, GlslPackHalf2x16 = 58, GlslNClamp = 81 };
constexpr uint32_t kFloatOne = 0x3f800000, kFloatHalf = 0x3f000000;  // bits

struct Inst {
    size_t at;  // word index
    uint32_t op, len;
};

// The instructions after the module's 5 header words. False when one's length is wrong (`insts` has those before it).
inline bool split(std::span<const uint32_t> in, std::vector<Inst>& insts) {
    if (in.size() < 5) return false;
    insts.reserve(in.size() / 4);
    for (size_t i = 5; i < in.size();) {
        const uint32_t len = in[i] >> 16;
        if (!len || i + len > in.size()) return false;
        insts.push_back({i, in[i] & 0xffff, len});
        i += len;
    }
    return true;
}

// Capabilities .. annotations: what comes before the types.
inline bool before_types(uint32_t op) {
    return (op >= 2 && op <= 8) || op == OpExtension || op == OpExtInstImport || (op >= OpMemoryModel && op <= OpCapability) ||
           (op >= OpDecorate && op <= 75) || op == 330 || op == 332 || op == 5632 || op == 5633;
}

// Whether a value is what an instruction inside a function makes: <op> <type> <id>. The few without a result are not.
inline bool has_result(const Inst& n) {
    return n.len >= 3 && n.op != OpStore && n.op != OpDecorate && n.op != OpLabel && n.op != OpFunction &&
           (n.op < OpLoopMerge || n.op > 256);
}

// Read-modify-write atomics, the float ones too: the pointer is the first operand after the result.
inline bool changes_atomically(uint32_t op) {
    return (op >= OpAtomicExchange && op <= OpAtomicXor) || op == OpAtomicFMin || op == OpAtomicFMax || op == OpAtomicFAdd;
}

// One instruction: `operands`, then `more`.
inline void emit(Words& to, uint32_t op, std::initializer_list<uint32_t> operands, const Words& more = {}) {
    to.push_back(uint32_t(1 + operands.size() + more.size()) << 16 | op);
    to.insert(to.end(), operands);
    to.insert(to.end(), more.begin(), more.end());
}

inline void append(Words& to, const Words& from) { to.insert(to.end(), from.begin(), from.end()); }

// A string operand: its characters, nul-terminated, in whole words.
inline Words string_words(const char* s) {
    Words w(std::strlen(s) / 4 + 1, 0);
    std::memcpy(w.data(), s, std::strlen(s));
    return w;
}
inline std::string string_of(const uint32_t* w, size_t n, size_t* used = nullptr) {
    std::string s;
    for (size_t i = 0; i < n; i++)
        for (int b = 0; b < 4; b++) {
            const char c = char(w[i] >> 8 * b & 0xff);
            if (!c) {
                if (used) *used = i + 1;
                return s;
            }
            s += c;
        }
    if (used) *used = n;
    return s;
}

// Where a vertex module keeps gl_Position: a gl_PerVertex block's member, or a vec4 variable decorated Position itself
// (block 0). var 0: nowhere.
struct Position {
    uint32_t var = 0, block = 0, member = 0;
};
Position find_position(const Words& in, const std::vector<Inst>& insts);  // nvn_spirv_position.cpp

}  // namespace nx::nvn::spv
