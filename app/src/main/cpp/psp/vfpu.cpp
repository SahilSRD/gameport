// vfpu.cpp - the Allegrex vector unit.
//
// The semantics follow PPSSPP's Core/MIPS/InterpreterVFPU.cpp, which is the
// reference the game's own code was written against. The register layout,
// the prefix handling and the odd corners of the individual operations all
// come from there.

#include "psp/vfpu.h"

#include <cmath>
#include <cstring>

#include "psp/cpu.h"

namespace gameport {
namespace psp {

namespace {

// The constants the cost instructions can produce. The table matches the
// one in PPSSPP's Core/MIPS/MIPS.cpp, which was verified against real
// hardware.
const float kCostConstants[20] = {
    0.0f,
    3.40282346638528859812e+38f, // FLT_MAX
    1.41421356237309504880f,
    0.70710678118654752440f,
    1.12837916709551257390f,
    0.63661977236758134308f,
    0.31830988618379067154f,
    0.78539816339744830962f,
    1.57079632679489661923f,
    3.14159265358979323846f,
    2.71828182845904523536f,
    1.44269504088896340736f,
    0.43429448190325182765f,
    0.69314718055994530942f,
    2.30258509299404568402f,
    6.28318530717958647692f,
    0.52359877559829887308f,
    0.30102999566398119521f,
    3.32192809488736234787f,
    0.86602540378443864676f,
};

// The constants a prefix can substitute for a lane, by swizzle index plus
// four times the absolute value bit.
const float kPrefixConstants[8] = {
    0.0f, 1.0f, 2.0f, 0.5f, 3.0f, 1.0f / 3.0f, 0.25f, 1.0f / 6.0f,
};

// The swizzle field of a prefix covers every lane.
constexpr u32 kAnySwizzle = 0x000000FFu;

inline int prefixSwizzle(u32 prefix, u32 lane) {
    return static_cast<int>((prefix >> (lane * 2)) & 3);
}

inline bool prefixAbs(u32 prefix, u32 lane) {
    return ((prefix >> (8 + lane)) & 1) != 0;
}

inline bool prefixIsConstant(u32 prefix, u32 lane) {
    return ((prefix >> (12 + lane)) & 1) != 0;
}

inline bool prefixNegate(u32 prefix, u32 lane) {
    return ((prefix >> (16 + lane)) & 1) != 0;
}

inline int prefixSaturation(u32 prefix, u32 lane) {
    return static_cast<int>((prefix >> (lane * 2)) & 3);
}

inline float clamp(float value, float low, float high) {
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

// Builds the prefix word that replaces a source's swizzle with a set of
// constants. The constant's index lives in the swizzle field plus the
// absolute value bit, which is how the hardware names all eight of them.
u32 makeConstants(u32 x, u32 y, u32 z, u32 w) {
    u32 result = 0;
    const u32 values[4] = {x, y, z, w};
    for (u32 lane = 0; lane < 4; ++lane) {
        const u32 value = values[lane];
        if (value == 0xFFFFFFFFu) {
            continue;
        }
        result |= ((value & 3) << (lane * 2));
        if ((value & 4) != 0) {
            result |= 1u << (8 + lane);
        }
        result |= 1u << (12 + lane);
    }
    return result;
}

// The size of the vector an instruction operates on.
VectorSize vectorSizeOf(u32 instruction) {
    const u32 low = (instruction >> 7) & 1;
    const u32 high = (instruction >> 14) & 2;
    return static_cast<VectorSize>(low + high + 1);
}

// The size of the matrix an instruction operates on.
[[maybe_unused]] MatrixSize matrixSizeOf(u32 instruction) {
    const u32 low = (instruction >> 7) & 1;
    const u32 high = (instruction >> 14) & 2;
    return static_cast<MatrixSize>(low + high + 1);
}

// The physical index of a vector register. The hardware keeps the eight
// matrices contiguous, and within a matrix the four columns, and within a
// column the four rows.
inline u32 vectorOffset(u32 reg) {
    const u32 matrix = (reg >> 2) & 7;
    const u32 column = reg & 3;
    const u32 row = (reg >> 5) & 3;
    return matrix * 16 + column * 4 + row;
}

// The row a multi lane operation starts at.
inline u32 vectorRowBase(VectorSize size, u32 reg) {
    switch (size) {
    case VectorSize::kPair:
    case VectorSize::kQuad:
        return (reg >> 5) & 2;
    case VectorSize::kTriple:
        return (reg >> 6) & 1;
    default:
        return (reg >> 5) & 3;
    }
}

// The register numbers of the lanes a vector operation touches.
void getVectorRegs(u32 regs[4], VectorSize size, u32 reg) {
    const u32 matrix = (reg >> 2) & 7;
    const u32 column = reg & 3;
    u32 row = 0;
    u32 length = 0;
    bool transpose = ((reg >> 5) & 1) != 0;
    switch (size) {
    case VectorSize::kSingle:
        transpose = false;
        row = (reg >> 5) & 3;
        length = 1;
        break;
    case VectorSize::kPair:
        row = (reg >> 5) & 2;
        length = 2;
        break;
    case VectorSize::kTriple:
        row = (reg >> 6) & 1;
        length = 3;
        break;
    case VectorSize::kQuad:
        row = (reg >> 5) & 2;
        length = 4;
        break;
    }
    for (u32 i = 0; i < length; ++i) {
        u32 index = matrix * 4;
        if (transpose) {
            index += ((row + i) & 3) + column * 32;
        } else {
            index += column + ((row + i) & 3) * 32;
        }
        regs[i] = index;
    }
}

// The VFPU measures angles in turns: four is a full circle, so one is a
// quarter turn.
inline float vfpuSin(float turns) {
    return std::sin(turns * 1.57079632679489661923f);
}

inline float vfpuCos(float turns) {
    return std::cos(turns * 1.57079632679489661923f);
}

// The arc sine, in the same turns the vector unit's sine takes.
inline float vfpuAsin(float value) {
    if (value < -1.0f || value > 1.0f) {
        return std::nanf("");
    }
    return std::asin(value) * 0.63661977236758134308f;
}

inline float vfpuExp2(float value) {
    return std::exp2(value);
}

inline float vfpuRexp2(float value) {
    return std::exp2(-value);
}

inline float vfpuLog2(float value) {
    return std::log2(value);
}

// The reciprocal, with the hardware's treatment of zero and of the
// denormals.
inline float vfpuRcp(float value) {
    u32 bits;
    std::memcpy(&bits, &value, sizeof(bits));
    const u32 magnitude = bits & 0x7FFFFFFFu;
    if (magnitude >= 0x00800000u && magnitude <= 0x7F800000u) {
        return 1.0f / value;
    }
    if (magnitude == 0x7F800000u) {
        // The infinity.
        return 0.0f;
    }
    if (magnitude > 0x7F800000u) {
        // A quiet NaN.
        u32 result = 0x7FC00000u | (bits & 0x003FFFFFu);
        float out;
        std::memcpy(&out, &result, sizeof(out));
        return out;
    }
    // Zero and the denormals give an infinity with the sign of the input.
    u32 result = (bits & 0x80000000u) | 0x7F800000u;
    float out;
    std::memcpy(&out, &result, sizeof(out));
    return out;
}

inline float vfpuRsqrt(float value) {
    if (value == 0.0f) {
        return std::numeric_limits<float>::infinity();
    }
    if (value < 0.0f) {
        return std::nanf("");
    }
    return 1.0f / std::sqrt(value);
}

inline float vfpuDot(const float a[4], const float b[4]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
}

// Converts a half precision float into a single precision one.
float halfToFloat(u16 half) {
    const u32 sign = static_cast<u32>(half & 0x8000u) << 16;
    const u32 exponent = (half >> 10) & 0x1F;
    const u32 mantissa = half & 0x3FF;
    u32 bits = 0;
    if (exponent == 0) {
        // Zero and the subnormals become a signed zero.
        bits = sign;
    } else if (exponent == 0x1F) {
        // The infinity and the NaNs keep their mantissa.
        bits = sign | 0x7F800000u | mantissa;
    } else {
        bits = sign | ((exponent + 112) << 23) | (mantissa << 13);
    }
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

// The bits of a float.
inline u32 floatBits(float value) {
    u32 bits;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

// Converts a float into a half precision float, the way the vector unit
// does: the mantissa is truncated and the overflows become an infinity.
u32 floatToHalfBits(float value) {
    const u32 bits = floatBits(value);
    const u32 sign = (bits >> 16) & 0x8000u;
    const u32 exponent = (bits >> 23) & 0xFF;
    const u32 mantissa = bits & 0x7FFFFFu;
    if (exponent == 0xFF) {
        // The infinity and the NaNs keep their mantissa.
        return sign | 0x7C00u | (mantissa & 0x3FFu);
    }
    if (exponent < 113) {
        // Below 2^-14 there is nothing left but a signed zero.
        return sign;
    }
    if (exponent >= 143) {
        // 65536 and up becomes an infinity.
        return sign | 0x7C00u;
    }
    return sign | ((exponent - 112) << 10) | (mantissa >> 13);
}

// The ordering the vector unit's minimum and maximum compare with:
// denormals count as zero and the infinities and NaNs sort by sign and
// magnitude.
inline s32 minmaxKey(float value) {
    u32 bits;
    std::memcpy(&bits, &value, sizeof(bits));
    u32 magnitude = bits & 0x7FFFFFFFu;
    if (magnitude < 0x00800000u) {
        magnitude = 0;
    }
    return (bits & 0x80000000u) != 0 ? -static_cast<s32>(magnitude)
                                     : static_cast<s32>(magnitude);
}

inline float vfpuMin(float a, float b) {
    return minmaxKey(a) < minmaxKey(b) ? a : b;
}

inline float vfpuMax(float a, float b) {
    return minmaxKey(a) > minmaxKey(b) ? a : b;
}

// The mask of a control register, and the bits that always read as one.
bool controlMask(u32 index, u32 *mask) {
    switch (index) {
    case kVfpuSourcePrefix:
    case kVfpuDestPrefix:
        *mask = 0x000FFFFFu;
        return true;
    case kVfpuDestMask:
        *mask = 0x00000FFFu;
        return true;
    case kVfpuCondition:
        *mask = 0x0000003Fu;
        return true;
    case kVfpuInfinite:
        *mask = 0xFFFFFFFFu;
        return true;
    case kVfpuReserved5:
    case kVfpuReserved6:
    case kVfpuRevision:
        // These read only.
        return false;
    default:
        if (index >= kVfpuRandomState && index < kVfpuControlCount) {
            *mask = 0x000FFFFFu;
            return true;
        }
        return false;
    }
}

u32 controlSetBits(u32 index) {
    if (index >= kVfpuRandomState && index < kVfpuControlCount) {
        return 0x3F800000u;
    }
    return 0;
}

} // namespace

Vfpu::Vfpu() {
    // The default prefixes pass every lane through unchanged.
    control_[kVfpuSourcePrefix] = 0xE4;
    control_[kVfpuDestPrefix] = 0xE4;
    control_[kVfpuDestMask] = 0;
    control_[kVfpuCondition] = 0;
    std::memset(registers_.i, 0, sizeof(registers_.i));
}

void Vfpu::readVector(u32 reg, VectorSize size, float *out) const {
    const u32 length = laneCount(size);
    if (size == VectorSize::kSingle) {
        out[0] = registers_.f[vectorOffset(reg)];
        return;
    }

    const u32 matrix = ((reg << 2) & 0x70);
    const u32 column = reg & 3;
    const bool transpose = ((reg >> 5) & 1) != 0;
    const u32 row = vectorRowBase(size, reg);

    if (transpose) {
        const u32 base = matrix + column;
        for (u32 i = 0; i < length; ++i) {
            out[i] = registers_.f[base + ((row + i) & 3) * 4];
        }
    } else {
        const u32 base = matrix + column * 4;
        for (u32 i = 0; i < length; ++i) {
            out[i] = registers_.f[base + ((row + i) & 3)];
        }
    }
}

void Vfpu::writeVector(u32 reg, VectorSize size, const float *in) {
    const u32 length = laneCount(size);
    const u32 mask = writeMask();
    if (size == VectorSize::kSingle) {
        if ((mask & 1) == 0) {
            registers_.f[vectorOffset(reg)] = in[0];
        }
        return;
    }

    const u32 matrix = ((reg << 2) & 0x70);
    const u32 column = reg & 3;
    const bool transpose = ((reg >> 5) & 1) != 0;
    const u32 row = vectorRowBase(size, reg);

    if (transpose) {
        const u32 base = matrix + column;
        for (u32 i = 0; i < length; ++i) {
            if ((mask & (1u << i)) == 0) {
                registers_.f[base + ((row + i) & 3) * 4] = in[i];
            }
        }
    } else {
        const u32 base = matrix + column * 4;
        for (u32 i = 0; i < length; ++i) {
            if ((mask & (1u << i)) == 0) {
                registers_.f[base + ((row + i) & 3)] = in[i];
            }
        }
    }
}

void Vfpu::readMatrix(u32 reg, MatrixSize size, float *out) const {
    u32 row = 0;
    u32 side = 0;
    bool transpose = ((reg >> 5) & 1) != 0;
    switch (size) {
    case MatrixSize::k1x1:
        transpose = false;
        row = (reg >> 5) & 3;
        side = 1;
        break;
    case MatrixSize::k2x2:
        row = (reg >> 5) & 2;
        side = 2;
        break;
    case MatrixSize::k3x3:
        row = (reg >> 6) & 1;
        side = 3;
        break;
    case MatrixSize::k4x4:
        row = (reg >> 5) & 2;
        side = 4;
        break;
    }

    const u32 matrix = (reg >> 2) & 7;
    const u32 column = reg & 3;
    const float *v = registers_.f + matrix * 16;
    if (transpose) {
        for (u32 j = 0; j < side; ++j) {
            for (u32 i = 0; i < side; ++i) {
                const u32 index = ((row + i) & 3) * 4 + ((column + j) & 3);
                out[j * 4 + i] = v[index];
            }
        }
    } else {
        for (u32 j = 0; j < side; ++j) {
            for (u32 i = 0; i < side; ++i) {
                const u32 index = ((column + j) & 3) * 4 + ((row + i) & 3);
                out[j * 4 + i] = v[index];
            }
        }
    }
}

void Vfpu::writeMatrix(u32 reg, MatrixSize size, const float *in) {
    u32 row = 0;
    u32 side = 0;
    bool transpose = ((reg >> 5) & 1) != 0;
    switch (size) {
    case MatrixSize::k1x1:
        transpose = false;
        row = (reg >> 5) & 3;
        side = 1;
        break;
    case MatrixSize::k2x2:
        row = (reg >> 5) & 2;
        side = 2;
        break;
    case MatrixSize::k3x3:
        row = (reg >> 6) & 1;
        side = 3;
        break;
    case MatrixSize::k4x4:
        row = (reg >> 5) & 2;
        side = 4;
        break;
    }

    const u32 matrix = (reg >> 2) & 7;
    const u32 column = reg & 3;
    float *v = registers_.f + matrix * 16;
    if (transpose) {
        for (u32 j = 0; j < side; ++j) {
            for (u32 i = 0; i < side; ++i) {
                if (j != side - 1 || !laneMasked(i)) {
                    const u32 index = ((row + i) & 3) * 4 + ((column + j) & 3);
                    v[index] = in[j * 4 + i];
                }
            }
        }
    } else {
        for (u32 j = 0; j < side; ++j) {
            for (u32 i = 0; i < side; ++i) {
                if (j != side - 1 || !laneMasked(i)) {
                    const u32 index = ((column + j) & 3) * 4 + ((row + i) & 3);
                    v[index] = in[j * 4 + i];
                }
            }
        }
    }
}

u32 Vfpu::writeMask() const {
    return (control_[kVfpuDestMask] >> 8) & 0xF;
}

bool Vfpu::laneMasked(u32 lane) const {
    return ((control_[kVfpuDestMask] >> (8 + lane)) & 1) != 0;
}

void Vfpu::writeLoadedVector(u32 reg, const float *values) {
    // The loads write every lane, whatever mask a pending destination
    // prefix has, and leave the prefix pending.
    const u32 prefix = control_[kVfpuDestMask];
    control_[kVfpuDestMask] = prefix & ~0xF00u;
    writeVector(reg, VectorSize::kQuad, values);
    control_[kVfpuDestMask] = prefix;
}

void Vfpu::applyPrefixST(float *values, VectorSize size, u32 prefix,
                          float invalid) const {
    if (prefix == 0xE4) {
        return;
    }
    const u32 count = laneCount(size);
    float original[4] = {invalid, invalid, invalid, invalid};
    for (u32 i = 0; i < count; ++i) {
        original[i] = values[i];
    }
    for (u32 i = 0; i < count; ++i) {
        const int source = prefixSwizzle(prefix, i);
        const bool absolute = prefixAbs(prefix, i);
        if (prefixIsConstant(prefix, i)) {
            values[i] = kPrefixConstants[source + (absolute ? 4 : 0)];
        } else {
            values[i] = original[source];
            if (absolute) {
                u32 bits;
                std::memcpy(&bits, &values[i], sizeof(bits));
                bits &= 0x7FFFFFFFu;
                std::memcpy(&values[i], &bits, sizeof(float));
            }
        }
        if (prefixNegate(prefix, i)) {
            u32 bits;
            std::memcpy(&bits, &values[i], sizeof(bits));
            bits ^= 0x80000000u;
            std::memcpy(&values[i], &bits, sizeof(float));
        }
    }
}

void Vfpu::applySwizzleS(float *values, VectorSize size, float invalid) const {
    applyPrefixST(values, size, control_[kVfpuSourcePrefix], invalid);
}

void Vfpu::applySwizzleT(float *values, VectorSize size, float invalid) const {
    applyPrefixST(values, size, control_[kVfpuDestPrefix], invalid);
}

void Vfpu::applyPrefixD(float *values, VectorSize size, bool onlyWriteMask) const {
    const u32 prefix = control_[kVfpuDestMask];
    if (prefix == 0 || onlyWriteMask) {
        return;
    }
    const u32 count = laneCount(size);
    for (u32 i = 0; i < count; ++i) {
        const int saturation = prefixSaturation(prefix, i);
        if (saturation == 1) {
            values[i] = clamp(values[i], 0.0f, 1.0f);
        } else if (saturation == 3) {
            values[i] = clamp(values[i], -1.0f, 1.0f);
        }
    }
}

void Vfpu::retainInvalidSwizzleST(float *values, VectorSize size) const {
    // A swizzle that names a lane outside the operation gives zero.
    const u32 source = control_[kVfpuSourcePrefix];
    const u32 target = control_[kVfpuDestPrefix];
    const u32 count = laneCount(size);
    for (u32 i = 0; i < count; ++i) {
        const int sourceLane = prefixSwizzle(source, i);
        const int targetLane = prefixSwizzle(target, i);
        const bool sourceConstant = prefixIsConstant(source, i);
        const bool targetConstant = prefixIsConstant(target, i);
        if ((sourceLane >= static_cast<int>(count) && !sourceConstant) ||
            (targetLane >= static_cast<int>(count) && !targetConstant)) {
            values[i] = 0.0f;
        }
    }
}

void Vfpu::eatPrefixes() {
    control_[kVfpuSourcePrefix] = 0xE4;
    control_[kVfpuDestPrefix] = 0xE4;
    control_[kVfpuDestMask] = 0;
}

u32 Vfpu::rewritePrefix(u32 control, u32 remove, u32 add) const {
    return (control_[control] & ~remove) | add;
}

bool Vfpu::execute(Cpu &cpu, u32 instruction, u32 address) {
    switch (instruction >> 26) {
    case 0x12: // COP2: the moves and the branches
        return executeCop2(cpu, instruction, address);
    case 0x18: // vadd, vsub, vdiv
    case 0x19: // vmul, vdot, vscl, vhdp
        return executeArithmetic(cpu, instruction, address);
    case 0x1B: // vcmp, vmin, vmax, vscmp, vsge, vslt
        return executeCompare(cpu, instruction, address);
    case 0x32: // lv.s
    case 0x3A: // sv.s
        return executeLoadStoreSingle(cpu, instruction, address);
    case 0x34: // the vector arithmetic group
        return executeVectorGroup(cpu, instruction, address);
    case 0x35: // lvl.q, lvr.q
    case 0x36: // lv.q
    case 0x3D: // svl.q, svr.q
    case 0x3E: // sv.q
        return executeLoadStoreQuad(cpu, instruction, address);
    case 0x37: // vpfxs, vpfxt, vpfxd, viim.s, vfim.s
        return executePrefix(cpu, instruction, address);
    case 0x3C: // vrot
        return executeRotate(cpu, instruction, address);
    case 0x3F: // vflush
        // The vector unit's caches are not modelled.
        return true;
    default:
        return false;
    }
}

bool Vfpu::executeCop2(Cpu &cpu, u32 instruction, u32 address) {
    const u32 operation = (instruction >> 21) & 0x1F;
    switch (operation) {
    case 0x03: { // mfv and mfvc
        const u32 immediate = instruction & 0xFF;
        const u32 rt = (instruction >> 16) & 0x1F;
        if (rt != 0) {
            if (immediate < 128) {
                cpu.setReg(rt, registers_.i[vectorOffset(immediate)]);
            } else if (immediate < 128 + kVfpuControlCount) {
                cpu.setReg(rt, control_[immediate - 128]);
            }
        }
        return true;
    }
    case 0x07: { // mtv and mtvc
        const u32 immediate = instruction & 0xFF;
        const u32 rt = (instruction >> 16) & 0x1F;
        if (immediate < 128) {
            registers_.i[vectorOffset(immediate)] = cpu.reg(rt);
        } else if (immediate < 128 + kVfpuControlCount) {
            const u32 index = immediate - 128;
            u32 mask = 0;
            if (controlMask(index, &mask)) {
                control_[index] = (cpu.reg(rt) & mask) | controlSetBits(index);
            }
        }
        return true;
    }
    case 0x08: { // bvf, bvt, bvfl, bvtl
        const u32 condition = (instruction >> 18) & 7;
        const u32 mode = (instruction >> 16) & 3;
        const bool value = ((control_[kVfpuCondition] >> condition) & 1) != 0;
        const s32 offset = static_cast<s32>(static_cast<s16>(instruction & 0xFFFF));
        const bool taken = (mode == 0) ? !value : value;
        if (taken) {
            cpu.branchTo(address + 4 + (static_cast<u32>(offset) << 2));
        } else if (mode >= 2) {
            // The likely variants nullify the delay slot.
            cpu.setPc(address + 8);
        }
        return true;
    }
    default:
        return false;
    }
}

bool Vfpu::executeArithmetic(Cpu &cpu, u32 instruction, u32 address) {
    (void)cpu;
    (void)address;
    const u32 opcode = instruction >> 26;
    const u32 group = (instruction >> 23) & 7;
    const VectorSize size = vectorSizeOf(instruction);
    const u32 count = laneCount(size);
    const u32 vd = instruction & 0x7F;
    const u32 vs = (instruction >> 8) & 0x7F;
    const u32 vt = (instruction >> 16) & 0x7F;

    float source[4] = {};
    float target[4] = {};
    float result[4] = {};

    // The operation the group field selects.
    u32 operation = 0;
    if (opcode == 0x18) {
        switch (group) {
        case 0: operation = 0; break; // vadd
        case 1: operation = 1; break; // vsub
        case 7: operation = 7; break; // vdiv
        default: return false;
        }
    } else {
        switch (group) {
        case 0: operation = 8; break; // vmul
        case 1: { // vdot
            readVector(vs, size, source);
            applySwizzleS(source, VectorSize::kQuad);
            readVector(vt, size, target);
            applySwizzleT(target, VectorSize::kQuad);
            float sum = vfpuDot(source, target);
            applyPrefixD(&sum, VectorSize::kSingle);
            writeVector(vd, VectorSize::kSingle, &sum);
            eatPrefixes();
            return true;
        }
        case 4: { // vhdp
            readVector(vs, size, source);
            readVector(vt, size, target);
            applySwizzleT(target, VectorSize::kQuad);
            // The source prefix forces a constant one for the last lane.
            u32 remove = 0;
            u32 add = 0;
            switch (size) {
            case VectorSize::kQuad:
                remove = 0x03u | (0x03u << 2) | (0x03u << 4) | (3u << 6);
                add = makeConstants(0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                    kVfpuConstOne);
                break;
            case VectorSize::kTriple:
                remove = 0x03u | (0x03u << 2) | (3u << 4);
                add = makeConstants(0xFFFFFFFFu, 0xFFFFFFFFu, kVfpuConstOne,
                                    0xFFFFFFFFu);
                break;
            case VectorSize::kPair:
                remove = 0x03u | (3u << 2);
                add = makeConstants(0xFFFFFFFFu, kVfpuConstOne, 0xFFFFFFFFu,
                                    0xFFFFFFFFu);
                break;
            default:
                remove = 3u;
                add = makeConstants(kVfpuConstOne, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                    0xFFFFFFFFu);
                break;
            }
            applyPrefixST(source, VectorSize::kQuad,
                          rewritePrefix(kVfpuSourcePrefix, remove, add));
            float sum = vfpuDot(source, target);
            if (std::isnan(sum)) {
                sum = std::fabs(sum);
            }
            applyPrefixD(&sum, VectorSize::kSingle);
            writeVector(vd, VectorSize::kSingle, &sum);
            eatPrefixes();
            return true;
        }
        default:
            return false;
        }
    }

    readVector(vs, size, source);
    readVector(vt, size, target);
    if (operation != 7) {
        applySwizzleS(source, size);
        applySwizzleT(target, size);
    } else {
        // The division applies the prefixes to the last lane only.
        applySwizzleS(&source[count - 1], VectorSize::kSingle,
                      -std::numeric_limits<float>::infinity());
        applySwizzleT(&target[count - 1], VectorSize::kSingle,
                      -std::numeric_limits<float>::infinity());
    }

    for (u32 i = 0; i < count; ++i) {
        switch (operation) {
        case 0: result[i] = source[i] + target[i]; break;
        case 1: result[i] = source[i] - target[i]; break;
        case 7: result[i] = source[i] / target[i]; break;
        case 8: result[i] = source[i] * target[i]; break;
        default: break;
        }
    }

    if (operation == 7) {
        // Only the last lane gets the mask and the saturation.
        const u32 prefix = control_[kVfpuDestMask];
        const u32 lastMask = (prefix & (1u << 8)) << (count - 1);
        const u32 lastSaturation = (prefix & 3u) << (count + count - 2);
        control_[kVfpuDestMask] = lastMask | lastSaturation;
        applyPrefixD(result, size);
    } else {
        retainInvalidSwizzleST(result, size);
        applyPrefixD(result, size);
    }
    writeVector(vd, size, result);
    eatPrefixes();
    return true;
}

bool Vfpu::executeCompare(Cpu &cpu, u32 instruction, u32 address) {
    (void)cpu;
    (void)address;
    const u32 group = (instruction >> 23) & 7;
    const VectorSize size = vectorSizeOf(instruction);
    const u32 count = laneCount(size);
    const u32 vd = instruction & 0x7F;
    const u32 vs = (instruction >> 8) & 0x7F;
    const u32 vt = (instruction >> 16) & 0x7F;

    if (group == 0) {
        // vcmp
        const u32 condition = instruction & 0xF;
        float source[4] = {};
        float target[4] = {};
        readVector(vs, size, source);
        applySwizzleS(source, size);
        readVector(vt, size, target);
        applySwizzleT(target, size);

        u32 result = 0;
        u32 any = 0;
        u32 all = 1;
        u32 affected = (1u << 4) | (1u << 5);
        for (u32 i = 0; i < count; ++i) {
            bool bit = false;
            switch (condition) {
            case 0x00: bit = false; break;                        // fl
            case 0x01: bit = source[i] == target[i]; break;        // eq
            case 0x02: bit = source[i] < target[i]; break;         // lt
            case 0x03: bit = source[i] <= target[i]; break;        // le
            case 0x04: bit = true; break;                         // tr
            case 0x05: bit = source[i] != target[i]; break;        // ne
            case 0x06: bit = source[i] >= target[i]; break;        // ge
            case 0x07: bit = source[i] > target[i]; break;         // gt
            case 0x08: bit = source[i] == 0.0f; break;             // ez
            case 0x09: bit = std::isnan(source[i]); break;         // en
            case 0x0A: bit = std::isinf(source[i]); break;         // ei
            case 0x0B: bit = std::isnan(source[i]) || std::isinf(source[i]); break; // es
            case 0x0C: bit = source[i] != 0.0f; break;             // nz
            case 0x0D: bit = !std::isnan(source[i]); break;        // nn
            case 0x0E: bit = !std::isinf(source[i]); break;        // ni
            default: bit = !(std::isnan(source[i]) || std::isinf(source[i])); break; // ns
            }
            result |= bit ? (1u << i) : 0u;
            any |= bit ? 1u : 0u;
            all &= bit ? 1u : 0u;
            affected |= 1u << i;
        }
        control_[kVfpuCondition] =
            (control_[kVfpuCondition] & ~affected) |
            ((result | (any << 4) | (all << 5)) & affected);
        eatPrefixes();
        return true;
    }

    float source[4] = {};
    float target[4] = {};
    float result[4] = {};
    readVector(vs, size, source);
    applySwizzleS(source, size);
    readVector(vt, size, target);
    applySwizzleT(target, size);

    switch (group) {
    case 2: // vmin
    case 3: // vmax
        for (u32 i = 0; i < count; ++i) {
            result[i] = group == 2 ? vfpuMin(source[i], target[i])
                                   : vfpuMax(source[i], target[i]);
        }
        retainInvalidSwizzleST(result, size);
        applyPrefixD(result, size);
        break;
    case 5: { // vscmp
        for (u32 i = 0; i < count; ++i) {
            const float difference = source[i] - target[i];
            if (std::isnan(difference)) {
                result[i] = 0.0f;
            } else {
                result[i] = (difference > 0.0f) ? 1.0f : 0.0f;
            }
        }
        retainInvalidSwizzleST(result, size);
        applyPrefixD(result, size);
        break;
    }
    case 6: // vsge
    case 7: // vslt
        for (u32 i = 0; i < count; ++i) {
            if (std::isnan(source[i]) || std::isnan(target[i])) {
                result[i] = 0.0f;
            } else if (group == 6) {
                result[i] = source[i] >= target[i] ? 1.0f : 0.0f;
            } else {
                result[i] = source[i] < target[i] ? 1.0f : 0.0f;
            }
        }
        retainInvalidSwizzleST(result, size);
        applyPrefixD(result, size, true);
        break;
    default:
        return false;
    }

    writeVector(vd, size, result);
    eatPrefixes();
    return true;
}

bool Vfpu::executeLoadStoreSingle(Cpu &cpu, u32 instruction, u32 address) {
    (void)address;
    const u32 opcode = instruction >> 26;
    const u32 rs = (instruction >> 21) & 0x1F;
    const s32 offset = static_cast<s32>(static_cast<s16>(instruction & 0xFFFC));
    // The vector register takes its column and matrix from the instruction
    // field and its row from the low two bits of the offset.
    const u32 reg = ((instruction >> 16) & 0x1F) | ((instruction & 3) << 5);
    const u32 target = cpu.reg(rs) + static_cast<u32>(offset);
    bool fault = false;
    if (opcode == 0x32) {
        registers_.i[vectorOffset(reg)] = cpu.memory().read32(target, &fault);
    } else {
        cpu.memory().write32(target, registers_.i[vectorOffset(reg)], &fault);
    }
    return true;
}

bool Vfpu::executeLoadStoreQuad(Cpu &cpu, u32 instruction, u32 address) {
    (void)address;
    const u32 opcode = instruction >> 26;
    const u32 rs = (instruction >> 21) & 0x1F;
    const s32 offset = static_cast<s32>(static_cast<s16>(instruction & 0xFFFC));
    // The quad operations name their register with five bits and one more
    // from the offset.
    const u32 reg = ((instruction >> 16) & 0x1F) | ((instruction & 1) << 5);
    const u32 target = cpu.reg(rs) + static_cast<u32>(offset);
    bool fault = false;

    float lanes[4] = {};

    switch (opcode) {
    case 0x35: { // lvl.q and lvr.q
        readVector(reg, VectorSize::kQuad, lanes);
        const u32 lane = (target >> 2) & 3;
        if ((instruction & 2) == 0) {
            for (u32 i = 0; i <= lane; ++i) {
                const u32 bits = cpu.memory().read32(target - i * 4, &fault);
                std::memcpy(&lanes[3 - i], &bits, sizeof(float));
            }
        } else {
            for (u32 i = 0; i <= 3 - lane; ++i) {
                const u32 bits = cpu.memory().read32(target + i * 4, &fault);
                std::memcpy(&lanes[i], &bits, sizeof(float));
            }
        }
        writeLoadedVector(reg, lanes);
        return true;
    }
    case 0x36: // lv.q
        for (u32 i = 0; i < 4; ++i) {
            const u32 bits = cpu.memory().read32(target + i * 4, &fault);
            std::memcpy(&lanes[i], &bits, sizeof(float));
        }
        writeLoadedVector(reg, lanes);
        return true;
    case 0x3D: { // svl.q and svr.q
        readVector(reg, VectorSize::kQuad, lanes);
        const u32 lane = (target >> 2) & 3;
        if ((instruction & 2) == 0) {
            for (u32 i = 0; i <= lane; ++i) {
                u32 bits;
                std::memcpy(&bits, &lanes[3 - i], sizeof(bits));
                cpu.memory().write32(target - i * 4, bits, &fault);
            }
        } else {
            for (u32 i = 0; i <= 3 - lane; ++i) {
                u32 bits;
                std::memcpy(&bits, &lanes[i], sizeof(bits));
                cpu.memory().write32(target + i * 4, bits, &fault);
            }
        }
        return true;
    }
    case 0x3E: // sv.q
        readVector(reg, VectorSize::kQuad, lanes);
        for (u32 i = 0; i < 4; ++i) {
            u32 bits;
            std::memcpy(&bits, &lanes[i], sizeof(bits));
            cpu.memory().write32(target + i * 4, bits, &fault);
        }
        return true;
    default:
        return false;
    }
}

bool Vfpu::executePrefix(Cpu &cpu, u32 instruction, u32 address) {
    (void)cpu;
    (void)address;
    const u32 group = (instruction >> 23) & 7;
    if (group <= 5) {
        // vpfxs, vpfxt and vpfxd
        u32 data = instruction & 0x000FFFFFu;
        const u32 which = (instruction >> 24) & 3;
        if (which == kVfpuDestMask) {
            data &= 0x00000FFFu;
        }
        control_[which] = data;
        return true;
    }

    // viim.s and vfim.s
    const u32 reg = (instruction >> 16) & 0x7F;
    float value = 0.0f;
    if (group == 6) {
        value = static_cast<float>(
            static_cast<s32>(static_cast<s16>(instruction & 0xFFFF)));
    } else {
        value = halfToFloat(static_cast<u16>(instruction & 0xFFFF));
    }
    applyPrefixD(&value, VectorSize::kSingle);
    writeVector(reg, VectorSize::kSingle, &value);
    eatPrefixes();
    return true;
}

bool Vfpu::executeRotate(Cpu &cpu, u32 instruction, u32 address) {
    (void)cpu;
    (void)address;
    const VectorSize size = vectorSizeOf(instruction);
    const u32 count = laneCount(size);
    const u32 vd = instruction & 0x7F;
    const u32 vs = (instruction >> 8) & 0x7F;
    const u32 immediate = (instruction >> 16) & 0x1F;
    const bool negateSine = (immediate & 0x10) != 0;
    const u32 sineLane = (immediate >> 2) & 3;
    const u32 cosineLane = immediate & 3;

    float sine = 0.0f;
    float cosine = 0.0f;
    if (control_[kVfpuSourcePrefix] == 0x000E4) {
        sine = vfpuSin(registers_.f[vectorOffset(vs)]);
        cosine = vfpuCos(registers_.f[vectorOffset(vs)]);
        if (negateSine) {
            sine = -sine;
        }
    } else {
        // The swizzle of the source only applies to the sine.
        float source[4] = {};
        readVector(vs, VectorSize::kSingle, source);
        applyPrefixST(source, VectorSize::kSingle,
                      rewritePrefix(kVfpuSourcePrefix, 1u << 16, 0));
        cosine = vfpuCos(registers_.f[vectorOffset(vs)]);
        sine = vfpuSin(source[0]);
        if (negateSine) {
            sine = -sine;
        }
        retainInvalidSwizzleST(&sine, VectorSize::kSingle);
    }

    float result[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (sineLane == cosineLane) {
        for (u32 i = 0; i < 4; ++i) {
            result[i] = sine;
        }
    } else {
        result[sineLane] = sine;
    }

    if (((vd >> 2) & 7) == ((vs >> 2) & 7)) {
        // The destination and the source share a matrix, so the cosine
        // comes from the value the rotation itself leaves behind.
        u32 regs[4] = {};
        getVectorRegs(regs, size, vd);
        bool written = false;
        for (u32 i = 0; i < count; ++i) {
            if (vs == regs[i]) {
                result[cosineLane] = vfpuCos(result[i]);
                written = true;
                break;
            }
        }
        if (!written) {
            result[cosineLane] = cosine;
        }
    } else {
        result[cosineLane] = cosine;
    }

    // The destination prefix does not apply to the cosine lane.
    const u32 remove = (3u << (cosineLane * 2)) | (1u << (8 + cosineLane));
    control_[kVfpuDestMask] &= 0xFFFFFu ^ remove;
    applyPrefixD(result, size);
    writeVector(vd, size, result);
    eatPrefixes();
    return true;
}

// The 0x34 opcode groups its operations by the first field.
bool Vfpu::executeVectorGroup(Cpu &cpu, u32 instruction, u32 address) {
    switch ((instruction >> 21) & 0x1F) {
    case 0x00:
        return executeVectorVector(cpu, instruction, address);
    case 0x01:
        return executeConversion(cpu, instruction, address);
    case 0x02:
        return executeCompareConvert(cpu, instruction, address);
    case 0x03:
        return executeConstant(cpu, instruction, address);
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
        return executeFloatToInt(cpu, instruction, address);
    case 0x14:
        return executeIntToFloat(cpu, instruction, address);
    case 0x15:
        return executeConditionalMove(cpu, instruction, address);
    default:
        return false;
    }
}

// The 0x34 group with a one in the first field: the conversions between
// the vector unit's own number formats.
bool Vfpu::executeConversion(Cpu &cpu, u32 instruction, u32 address) {
    (void)cpu;
    (void)address;
    const u32 operation = (instruction >> 16) & 0x1F;
    const VectorSize size = vectorSizeOf(instruction);
    const u32 count = laneCount(size);
    const u32 vd = instruction & 0x7F;
    const u32 vs = (instruction >> 8) & 0x7F;

    switch (operation) {
    case 0x12: { // vf2h: two floats become two half precision floats
        float source[4] = {};
        u32 result[4] = {};
        readVector(vs, size, source);
        applySwizzleS(source, VectorSize::kQuad);
        retainInvalidSwizzleST(source, VectorSize::kQuad);
        VectorSize outSize = VectorSize::kSingle;
        if (size == VectorSize::kSingle || size == VectorSize::kPair) {
            outSize = VectorSize::kSingle;
            result[0] = floatToHalfBits(source[0]) |
                        (floatToHalfBits(source[1]) << 16);
        } else {
            outSize = VectorSize::kPair;
            result[0] = floatToHalfBits(source[0]) |
                        (floatToHalfBits(source[1]) << 16);
            result[1] = floatToHalfBits(source[2]) |
                        (floatToHalfBits(source[3]) << 16);
        }
        applyPrefixD(reinterpret_cast<float *>(result), outSize);
        writeVector(vd, outSize, reinterpret_cast<float *>(result));
        eatPrefixes();
        return true;
    }
    case 0x13: { // vh2f: two half precision floats become two floats
        u32 source[4] = {};
        u32 result[4] = {};
        readVector(vs, size, reinterpret_cast<float *>(source));
        applySwizzleS(reinterpret_cast<float *>(source), size);
        VectorSize outSize = VectorSize::kPair;
        if (size == VectorSize::kSingle) {
            outSize = VectorSize::kPair;
            result[0] = floatBits(halfToFloat(static_cast<u16>(source[0] & 0xFFFF)));
            result[1] = floatBits(halfToFloat(static_cast<u16>(source[0] >> 16)));
        } else {
            outSize = VectorSize::kQuad;
            result[0] = floatBits(halfToFloat(static_cast<u16>(source[0] & 0xFFFF)));
            result[1] = floatBits(halfToFloat(static_cast<u16>(source[0] >> 16)));
            result[2] = floatBits(halfToFloat(static_cast<u16>(source[1] & 0xFFFF)));
            result[3] = floatBits(halfToFloat(static_cast<u16>(source[1] >> 16)));
        }
        applyPrefixD(reinterpret_cast<float *>(result), outSize);
        writeVector(vd, outSize, reinterpret_cast<float *>(result));
        eatPrefixes();
        return true;
    }
    case 0x18:   // vuc2i
    case 0x19:   // vc2i
    case 0x1A:   // vus2i
    case 0x1B: { // vs2i
        u32 source[4] = {};
        u32 result[4] = {};
        readVector(vs, size, reinterpret_cast<float *>(source));
        applySwizzleS(reinterpret_cast<float *>(source), size);
        VectorSize outSize = size;
        switch (operation & 3) {
        case 0: { // vuc2i
            u32 value = source[0];
            for (u32 i = 0; i < 4; ++i) {
                result[i] = ((value & 0xFFu) * 0x01010101u) >> 1;
                value >>= 8;
            }
            outSize = VectorSize::kQuad;
            break;
        }
        case 1: { // vc2i
            const u32 value = source[0];
            result[0] = (value & 0xFFu) << 24;
            result[1] = (value & 0xFF00u) << 16;
            result[2] = (value & 0xFF0000u) << 8;
            result[3] = value & 0xFF000000u;
            outSize = VectorSize::kQuad;
            break;
        }
        case 2: { // vus2i
            VectorSize inSize = size;
            outSize = VectorSize::kPair;
            if (inSize == VectorSize::kQuad || inSize == VectorSize::kTriple) {
                inSize = VectorSize::kPair;
                outSize = VectorSize::kQuad;
            } else if (inSize == VectorSize::kPair) {
                outSize = VectorSize::kQuad;
            }
            for (u32 i = 0; i < laneCount(inSize); ++i) {
                const u32 value = source[i];
                result[i * 2] = (value & 0xFFFFu) << 15;
                result[i * 2 + 1] = (value & 0xFFFF0000u) >> 1;
            }
            break;
        }
        default: { // vs2i
            VectorSize inSize = size;
            outSize = VectorSize::kPair;
            if (inSize == VectorSize::kQuad || inSize == VectorSize::kTriple) {
                inSize = VectorSize::kPair;
                outSize = VectorSize::kQuad;
            } else if (inSize == VectorSize::kPair) {
                outSize = VectorSize::kQuad;
            }
            for (u32 i = 0; i < laneCount(inSize); ++i) {
                const u32 value = source[i];
                result[i * 2] = (value & 0xFFFFu) << 16;
                result[i * 2 + 1] = value & 0xFFFF0000u;
            }
            break;
        }
        }
        applyPrefixD(reinterpret_cast<float *>(result), outSize);
        writeVector(vd, outSize, reinterpret_cast<float *>(result));
        eatPrefixes();
        return true;
    }
    case 0x1C:   // vi2uc
    case 0x1D:   // vi2c
    case 0x1E:   // vi2us
    case 0x1F: { // vi2s
        s32 source[4] = {};
        u32 result[2] = {};
        readVector(vs, size, reinterpret_cast<float *>(source));
        applySwizzleS(reinterpret_cast<float *>(source), VectorSize::kQuad);
        VectorSize outSize = VectorSize::kSingle;
        switch (operation & 3) {
        case 0: { // vi2uc
            for (u32 i = 0; i < 4; ++i) {
                s32 value = source[i];
                if (value < 0) {
                    value = 0;
                }
                value >>= 23;
                result[0] |= (static_cast<u32>(value) & 0xFFu) << (i * 8);
            }
            outSize = VectorSize::kSingle;
            break;
        }
        case 1: { // vi2c
            for (u32 i = 0; i < 4; ++i) {
                const u32 value = static_cast<u32>(source[i]);
                result[0] |= (value >> 24) << (i * 8);
            }
            outSize = VectorSize::kSingle;
            break;
        }
        case 2: { // vi2us
            const u32 elements = (count + 1) / 2;
            for (u32 i = 0; i < elements; ++i) {
                s32 low = source[i * 2];
                s32 high = source[i * 2 + 1];
                if (low < 0) {
                    low = 0;
                }
                if (high < 0) {
                    high = 0;
                }
                low >>= 15;
                high >>= 15;
                result[i] = static_cast<u32>(low) | (static_cast<u32>(high) << 16);
            }
            outSize = size == VectorSize::kQuad || size == VectorSize::kTriple
                          ? VectorSize::kPair
                          : VectorSize::kSingle;
            break;
        }
        default: { // vi2s
            const u32 elements = (count + 1) / 2;
            for (u32 i = 0; i < elements; ++i) {
                const u32 low = static_cast<u32>(source[i * 2]) >> 16;
                const u32 high = static_cast<u32>(source[i * 2 + 1]) >> 16;
                result[i] = low | (high << 16);
            }
            outSize = size == VectorSize::kQuad || size == VectorSize::kTriple
                          ? VectorSize::kPair
                          : VectorSize::kSingle;
            break;
        }
        }
        applyPrefixD(reinterpret_cast<float *>(result), outSize);
        writeVector(vd, outSize, reinterpret_cast<float *>(result));
        eatPrefixes();
        return true;
    }
    default:
        return false;
    }
}

// The 0x34 group with a three in the first field: the constant
// instructions.
bool Vfpu::executeConstant(Cpu &cpu, u32 instruction, u32 address) {
    (void)cpu;
    (void)address;
    const u32 constant = (instruction >> 16) & 0x1F;
    const VectorSize size = vectorSizeOf(instruction);
    const u32 vd = instruction & 0x7F;
    const float value = constant < 20 ? kCostConstants[constant] : 0.0f;
    float lanes[4] = {value, value, value, value};
    applyPrefixD(lanes, size);
    writeVector(vd, size, lanes);
    eatPrefixes();
    return true;
}

// The 0x34 group with a sixteen to a nineteen in the first field: the
// conversion of a float into an integer.
bool Vfpu::executeFloatToInt(Cpu &cpu, u32 instruction, u32 address) {
    (void)cpu;
    (void)address;
    const u32 mode = (instruction >> 21) & 0x1F;
    const u32 shift = (instruction >> 16) & 0x1F;
    const VectorSize size = vectorSizeOf(instruction);
    const u32 count = laneCount(size);
    const u32 vd = instruction & 0x7F;
    const u32 vs = (instruction >> 8) & 0x7F;
    const float multiplier = static_cast<float>(1u << shift);

    float source[4] = {};
    s32 result[4] = {};
    readVector(vs, size, source);
    applySwizzleS(source, size);
    for (u32 i = 0; i < count; ++i) {
        if (std::isnan(source[i])) {
            result[i] = 0x7FFFFFFF;
            continue;
        }
        const double scaled = static_cast<double>(source[i]) * multiplier;
        if (scaled > 2147483647.0) {
            result[i] = 0x7FFFFFFF;
        } else if (scaled <= static_cast<double>(static_cast<s32>(0x80000000u))) {
            result[i] = static_cast<s32>(0x80000000u);
        } else {
            switch (mode) {
            case 0x10: // to the nearest, with the ties going to the even value
                result[i] = static_cast<s32>(std::nearbyint(scaled));
                break;
            case 0x11: // toward zero
                result[i] = static_cast<s32>(scaled);
                break;
            case 0x12: // up
                result[i] = static_cast<s32>(std::ceil(scaled));
                break;
            default: // down
                result[i] = static_cast<s32>(std::floor(scaled));
                break;
            }
        }
    }
    // The saturation does not apply, but the mask does.
    applyPrefixD(reinterpret_cast<float *>(result), size, true);
    writeVector(vd, size, reinterpret_cast<float *>(result));
    eatPrefixes();
    return true;
}

// The 0x34 group with a twenty in the first field: the conversion of an
// integer into a float.
bool Vfpu::executeIntToFloat(Cpu &cpu, u32 instruction, u32 address) {
    (void)cpu;
    (void)address;
    const u32 shift = (instruction >> 16) & 0x1F;
    const VectorSize size = vectorSizeOf(instruction);
    const u32 count = laneCount(size);
    const u32 vd = instruction & 0x7F;
    const u32 vs = (instruction >> 8) & 0x7F;
    const float multiplier = 1.0f / static_cast<float>(1u << shift);

    s32 source[4] = {};
    float result[4] = {};
    readVector(vs, size, reinterpret_cast<float *>(source));
    applySwizzleS(reinterpret_cast<float *>(source), size);
    for (u32 i = 0; i < count; ++i) {
        result[i] = static_cast<float>(source[i]) * multiplier;
    }
    applyPrefixD(result, size);
    writeVector(vd, size, result);
    eatPrefixes();
    return true;
}

// The 0x34 group with a twenty one in the first field: the conditional
// move.
bool Vfpu::executeConditionalMove(Cpu &cpu, u32 instruction, u32 address) {
    (void)cpu;
    (void)address;
    const VectorSize size = vectorSizeOf(instruction);
    const u32 count = laneCount(size);
    const u32 vd = instruction & 0x7F;
    const u32 vs = (instruction >> 8) & 0x7F;
    const u32 testOnFalse = (instruction >> 19) & 1;
    const u32 condition = (instruction >> 16) & 7;

    float source[4] = {};
    float result[4] = {};
    readVector(vs, size, source);
    applySwizzleS(source, size);
    // The destination is read as the target, so the target prefix applies.
    readVector(vd, size, result);
    applySwizzleT(result, size);

    const u32 flags = control_[kVfpuCondition];
    if (condition == 6) {
        for (u32 i = 0; i < count; ++i) {
            if (((flags >> i) & 1) == (testOnFalse ? 0u : 1u)) {
                result[i] = source[i];
            }
        }
    } else if (((flags >> condition) & 1) == (testOnFalse ? 0u : 1u)) {
        for (u32 i = 0; i < count; ++i) {
            result[i] = source[i];
        }
    }
    applyPrefixD(result, size);
    writeVector(vd, size, result);
    eatPrefixes();
    return true;
}

bool Vfpu::executeVectorVector(Cpu &cpu, u32 instruction, u32 address) {
    (void)cpu;
    (void)address;
    if (((instruction >> 21) & 0x1F) != 0) {
        return false;
    }

    const u32 operation = (instruction >> 16) & 0x1F;
    const VectorSize size = vectorSizeOf(instruction);
    const u32 count = laneCount(size);
    const u32 vd = instruction & 0x7F;
    const u32 vs = (instruction >> 8) & 0x7F;

    float source[4] = {};
    float result[4] = {};
    readVector(vs, size, source);

    switch (operation) {
    case 0x00: // vmov
    case 0x01: // vabs
    case 0x02: // vneg
        break;
    case 0x03: { // vidt
        // The identity, with the one in the lane the register starts at.
        const u32 offsetMask = (size == VectorSize::kQuad || size == VectorSize::kTriple) ? 3u : 1u;
        const u32 offset = vd & offsetMask;
        const u32 constants[4] = {
            offset == (0u & offsetMask) ? kVfpuConstOne : kVfpuConstZero,
            offset == (1u & offsetMask) ? kVfpuConstOne : kVfpuConstZero,
            offset == (2u & offsetMask) ? kVfpuConstOne : kVfpuConstZero,
            offset == (3u & offsetMask) ? kVfpuConstOne : kVfpuConstZero,
        };
        applyPrefixST(result, size,
                      rewritePrefix(kVfpuSourcePrefix, kAnySwizzle,
                                    makeConstants(constants[0], constants[1],
                                                  constants[2], constants[3])));
        applyPrefixD(result, size);
        writeVector(vd, size, result);
        eatPrefixes();
        return true;
    }
    case 0x06: // vzero
    case 0x07: { // vone
        const u32 constant = operation == 0x06 ? kVfpuConstZero : kVfpuConstOne;
        applyPrefixST(result, size,
                      rewritePrefix(kVfpuSourcePrefix, kAnySwizzle,
                                    makeConstants(constant, constant, constant,
                                                  constant)));
        applyPrefixD(result, size);
        writeVector(vd, size, result);
        eatPrefixes();
        return true;
    }
    case 0x04: // vsat0
    case 0x05: // vsat1
    case 0x10: // vrcp
    case 0x11: // vrsq
    case 0x12: // vsin
    case 0x13: // vcos
    case 0x14: // vexp2
    case 0x15: // vlog2
    case 0x16: // vsqrt
    case 0x17: // vasin
    case 0x18: // vnrcp
    case 0x1A: // vnsin
    case 0x1C: // vrexp2
        break;
    default:
        return false;
    }

    // The prefix handling of the one source operations.
    switch (operation) {
    case 0x01:
        applyPrefixST(source, size,
                      rewritePrefix(kVfpuSourcePrefix, 0, 0xF00u));
        break;
    case 0x02:
        applyPrefixST(source, size,
                      rewritePrefix(kVfpuSourcePrefix, 0, 0xF0000u));
        break;
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
    case 0x14:
    case 0x15:
    case 0x16:
    case 0x17:
        // These take their prefix from the last lane, as if they were a
        // one lane operation.
        applySwizzleS(&source[count - 1], VectorSize::kSingle,
                      std::numeric_limits<float>::infinity());
        break;
    case 0x18: // vnrcp
        // These ignore the negation, and an invalid swizzle gives minus
        // infinity.
        applyPrefixST(&source[count - 1], VectorSize::kSingle,
                      rewritePrefix(kVfpuSourcePrefix, 0x00010000u, 0),
                      -std::numeric_limits<float>::infinity());
        break;
    case 0x1A: // vnsin
    case 0x1C: // vrexp2
        applyPrefixST(&source[count - 1], VectorSize::kSingle,
                      rewritePrefix(kVfpuSourcePrefix, 0x00010000u, 0),
                      std::numeric_limits<float>::infinity());
        break;
    default:
        applySwizzleS(source, size);
        break;
    }

    for (u32 i = 0; i < count; ++i) {
        switch (operation) {
        case 0x00: // vmov
        case 0x01: // vabs
        case 0x02: // vneg
            result[i] = source[i];
            break;
        case 0x04: // vsat0
            if (source[i] <= 0.0f) {
                result[i] = 0.0f;
            } else if (source[i] > 1.0f) {
                result[i] = 1.0f;
            } else {
                result[i] = source[i];
            }
            break;
        case 0x05: // vsat1
            if (source[i] < -1.0f) {
                result[i] = -1.0f;
            } else if (source[i] > 1.0f) {
                result[i] = 1.0f;
            } else {
                result[i] = source[i];
            }
            break;
        case 0x10: result[i] = vfpuRcp(source[i]); break;   // vrcp
        case 0x11: result[i] = vfpuRsqrt(source[i]); break; // vrsq
        case 0x12: result[i] = vfpuSin(source[i]); break;   // vsin
        case 0x13: result[i] = vfpuCos(source[i]); break;   // vcos
        case 0x14: result[i] = vfpuExp2(source[i]); break;  // vexp2
        case 0x15: result[i] = vfpuLog2(source[i]); break;  // vlog2
        case 0x16: result[i] = std::sqrt(source[i]); break; // vsqrt
        case 0x17: result[i] = vfpuAsin(source[i]); break;  // vasin
        case 0x18: result[i] = -vfpuRcp(source[i]); break;  // vnrcp
        case 0x1A: result[i] = -vfpuSin(source[i]); break;  // vnsin
        case 0x1C: result[i] = vfpuRexp2(source[i]); break; // vrexp2
        default: break;
        }
    }

    switch (operation) {
    case 0x05:
        // The saturation is part of the operation, so it does not apply
        // again.
        applyPrefixD(result, size, true);
        break;
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
    case 0x14:
    case 0x15:
    case 0x16:
    case 0x17:
    case 0x18:
    case 0x1A:
    case 0x1C: {
        // Only the last lane gets the mask and the saturation.
        const u32 prefix = control_[kVfpuDestMask];
        const u32 lastMask = (prefix & (1u << 8)) << (count - 1);
        const u32 lastSaturation = (prefix & 3u) << (count + count - 2);
        control_[kVfpuDestMask] = lastMask | lastSaturation;
        applyPrefixD(result, size);
        break;
    }
    default:
        applyPrefixD(result, size);
        break;
    }

    writeVector(vd, size, result);
    eatPrefixes();
    return true;
}

// The 0x34 group with a two in the first field: the comparison and the
// conversion operations.
bool Vfpu::executeCompareConvert(Cpu &cpu, u32 instruction, u32 address) {
    (void)cpu;
    (void)address;
    if (((instruction >> 21) & 0x1F) != 2) {
        return false;
    }

    const u32 operation = (instruction >> 16) & 0x1F;
    const VectorSize size = vectorSizeOf(instruction);
    const u32 count = laneCount(size);
    const u32 vd = instruction & 0x7F;
    const u32 vs = (instruction >> 8) & 0x7F;
    const u32 vt = (instruction >> 16) & 0x7F;

    float source[4] = {};
    float target[4] = {};
    float result[4] = {};

    switch (operation) {
    case 0x00: { // vsrt1
        readVector(vs, size, source);
        applySwizzleS(source, size);
        readVector(vs, size, target);
        applyPrefixST(target, size,
                      rewritePrefix(kVfpuDestPrefix, 0xFFu, 0xB1u));
        result[0] = vfpuMin(target[0], source[0]);
        result[1] = vfpuMax(source[1], target[1]);
        result[2] = vfpuMin(target[2], source[2]);
        result[3] = vfpuMax(source[3], target[3]);
        retainInvalidSwizzleST(result, size);
        applyPrefixD(result, size);
        writeVector(vd, size, result);
        eatPrefixes();
        return true;
    }
    case 0x01: { // vsrt2
        readVector(vs, size, source);
        applySwizzleS(source, size);
        readVector(vs, size, target);
        applyPrefixST(target, size,
                      rewritePrefix(kVfpuDestPrefix, 0xFFu, 0x1Bu));
        result[0] = vfpuMin(target[0], source[0]);
        result[1] = vfpuMin(target[1], source[1]);
        result[2] = vfpuMax(source[2], target[2]);
        result[3] = vfpuMax(source[3], target[3]);
        retainInvalidSwizzleST(result, size);
        applyPrefixD(result, size);
        writeVector(vd, size, result);
        eatPrefixes();
        return true;
    }
    case 0x02:   // vbfy1
    case 0x03: { // vbfy2
        readVector(vs, size, source);
        readVector(vs, size, target);
        if (operation == 0x03) {
            // The source prefix forces the negation of the last two lanes.
            applyPrefixST(source, size,
                          rewritePrefix(kVfpuSourcePrefix, 0,
                                        0x000C0000u));
            // The target prefix forces the swizzle.
            applyPrefixST(target, size,
                          rewritePrefix(kVfpuDestPrefix, kAnySwizzle, 0x4Eu));
        } else {
            applyPrefixST(source, size,
                          rewritePrefix(kVfpuSourcePrefix, 0,
                                        0x000A0000u));
            applyPrefixST(target, size,
                          rewritePrefix(kVfpuDestPrefix, kAnySwizzle, 0xB1u));
        }
        for (u32 i = 0; i < 4; ++i) {
            result[i] = source[i] + target[i];
        }
        applyPrefixD(result, size);
        writeVector(vd, size, result);
        eatPrefixes();
        return true;
    }
    case 0x04: { // vocp
        readVector(vs, size, source);
        // The source prefix forces the negation.
        applyPrefixST(source, size,
                      rewritePrefix(kVfpuSourcePrefix, 0, 0x000F0000u));
        // The target prefix forces the constant one.
        applyPrefixST(target, size,
                      rewritePrefix(kVfpuDestPrefix, kAnySwizzle,
                                    makeConstants(kVfpuConstOne, kVfpuConstOne,
                                                  kVfpuConstOne, kVfpuConstOne)));
        for (u32 i = 0; i < count; ++i) {
            result[i] = std::isnan(source[i]) ? std::fabs(source[i])
                                              : target[i] + source[i];
        }
        retainInvalidSwizzleST(result, size);
        applyPrefixD(result, size);
        writeVector(vd, size, result);
        eatPrefixes();
        return true;
    }
    case 0x06: { // vfad
        readVector(vs, size, source);
        applySwizzleS(source, VectorSize::kQuad);
        readVector(vt, size, target);
        applyPrefixST(target, VectorSize::kQuad,
                      rewritePrefix(kVfpuDestPrefix, 0xFFu,
                                    makeConstants(kVfpuConstOne, kVfpuConstOne,
                                                  kVfpuConstOne, kVfpuConstOne)));
        float sum = vfpuDot(source, target);
        applyPrefixD(&sum, VectorSize::kSingle);
        writeVector(vd, VectorSize::kSingle, &sum);
        eatPrefixes();
        return true;
    }
    case 0x07: { // vavg
        readVector(vs, size, source);
        applySwizzleS(source, VectorSize::kQuad);
        readVector(vt, size, target);
        // The target prefix forces the constant that divides the sum by
        // the number of lanes.
        u32 constant = kVfpuConstZero;
        switch (size) {
        case VectorSize::kSingle: constant = kVfpuConstZero; break;
        case VectorSize::kPair: constant = kVfpuConstHalf; break;
        case VectorSize::kTriple: constant = kVfpuConstThird; break;
        default: constant = kVfpuConstFourth; break;
        }
        applyPrefixST(target, VectorSize::kQuad,
                      rewritePrefix(kVfpuDestPrefix, kAnySwizzle | 0xF00u,
                                    makeConstants(constant, constant, constant,
                                                  constant)));
        float sum = vfpuDot(source, target);
        applyPrefixD(&sum, VectorSize::kSingle);
        writeVector(vd, VectorSize::kSingle, &sum);
        eatPrefixes();
        return true;
    }
    case 0x08: { // vsrt3
        readVector(vs, size, source);
        applySwizzleS(source, size);
        readVector(vs, size, target);
        applyPrefixST(target, size,
                      rewritePrefix(kVfpuDestPrefix, 0xFFu, 0xB1u));
        result[0] = vfpuMax(source[0], target[0]);
        result[1] = vfpuMin(target[1], source[1]);
        result[2] = vfpuMax(source[2], target[2]);
        result[3] = vfpuMin(target[3], source[3]);
        retainInvalidSwizzleST(result, size);
        applyPrefixD(result, size);
        writeVector(vd, size, result);
        eatPrefixes();
        return true;
    }
    case 0x09: { // vsrt4
        readVector(vs, size, source);
        applySwizzleS(source, size);
        readVector(vs, size, target);
        applyPrefixST(target, size,
                      rewritePrefix(kVfpuDestPrefix, 0xFFu, 0x1Bu));
        result[0] = vfpuMax(source[0], target[0]);
        result[1] = vfpuMax(source[1], target[1]);
        result[2] = vfpuMin(target[2], source[2]);
        result[3] = vfpuMin(target[3], target[3]);
        retainInvalidSwizzleST(result, size);
        applyPrefixD(result, size);
        writeVector(vd, size, result);
        eatPrefixes();
        return true;
    }
    case 0x0A: { // vsgn
        readVector(vs, size, source);
        readVector(vt, size, target);
        // The target prefix forces the constant zero.
        applyPrefixST(target, size,
                      rewritePrefix(kVfpuDestPrefix, kAnySwizzle,
                                    makeConstants(kVfpuConstZero, kVfpuConstZero,
                                                  kVfpuConstZero, kVfpuConstZero)));
        // The lanes the operation does not cover take the zero as well.
        for (u32 i = count; i < 4; ++i) {
            source[i] = target[i];
        }
        applySwizzleS(source, VectorSize::kQuad);
        for (u32 i = 0; i < count; ++i) {
            float difference = source[i];
            if (!std::isnan(difference) && !std::isnan(target[i])) {
                difference = difference - target[i];
            }
            u32 bits;
            std::memcpy(&bits, &difference, sizeof(bits));
            if ((bits & 0x7F800000u) == 0) {
                result[i] = 0.0f;
            } else if ((bits >> 31) == 0) {
                result[i] = 1.0f;
            } else {
                result[i] = -1.0f;
            }
        }
        applyPrefixD(result, size);
        writeVector(vd, size, result);
        eatPrefixes();
        return true;
    }
    case 0x10: { // vmfvc
        const u32 index = (instruction >> 8) & 0x7F;
        const u32 value = index < kVfpuControlCount ? control_[index] : 0;
        registers_.i[vectorOffset(vd)] = value;
        return true;
    }
    case 0x11: { // vmtvc
        const u32 index = instruction & 0x7F;
        if (index < kVfpuControlCount) {
            u32 mask = 0;
            if (controlMask(index, &mask)) {
                control_[index] = (registers_.i[vectorOffset(vs)] & mask) |
                                  controlSetBits(index);
            }
        }
        return true;
    }
    default:
        return false;
    }
}

} // namespace psp
} // namespace gameport
