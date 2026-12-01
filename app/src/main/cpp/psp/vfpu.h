// vfpu.h - the Allegrex vector unit.
//
// The PSP's CPU has a vector unit alongside the FPU: 128 vector registers
// of four floats each, arranged as eight 4x4 matrices, plus a set of
// "prefix" registers that control how the source and destination vectors
// are swizzled, saturated and negated.
//
// A vector register is addressed by a seven bit number:
//
//   bits 0..1  column
//   bits 2..4  matrix
//   bit  5     transpose flag
//   bit  6     row
//
// The registers are stored in the order the hardware keeps them, so that a
// matrix is contiguous in memory:
//
//   matrix * 16 + column * 4 + row
//
// The control registers are:
//
//   0  the source prefix, set by vpfxs
//   1  the destination prefix, set by vpfxt
//   2  the destination mask, set by vpfxd
//   3  the condition code, set by vcmp and tested by bvf and bvt
//   4  the infinite value flag
//   5, 6 reserved
//   7  the revision
//   8..15 the random number generator state
//
// A source or destination prefix packs four fields:
//
//   bits 0..7   the swizzle: which lane of the source goes to each lane
//   bits 8..11  the absolute value mask
//   bits 12..15 the constant mask
//   bits 16..19 the negation mask
//
// The default source and destination prefix is 0xE4, which passes every lane
// through unchanged.
//
// A destination prefix packs two fields instead:
//
//   bits 0..7   the saturation mode of each lane
//   bits 8..11  the write mask: a set bit keeps the lane's old value
//
// The semantics follow PPSSPP's Core/MIPS/InterpreterVFPU.cpp, which is the
// reference the game's own code was written against.

#ifndef GAMEPORT_PSP_VFPU_H
#define GAMEPORT_PSP_VFPU_H

#include "psp/types.h"

namespace gameport {
namespace psp {

class Cpu;

// The size of a vector operation.
enum class VectorSize : u32 {
    kSingle = 1,
    kPair = 2,
    kTriple = 3,
    kQuad = 4,
};

// The size of a matrix operation.
enum class MatrixSize : u32 {
    k1x1 = 1,
    k2x2 = 2,
    k3x3 = 3,
    k4x4 = 4,
};

// The control register indices.
enum VfpuControl : u32 {
    kVfpuSourcePrefix = 0,
    kVfpuDestPrefix = 1,
    kVfpuDestMask = 2,
    kVfpuCondition = 3,
    kVfpuInfinite = 4,
    kVfpuReserved5 = 5,
    kVfpuReserved6 = 6,
    kVfpuRevision = 7,
    kVfpuRandomState = 8,
    kVfpuControlCount = 16,
};

// The constants the vector unit's prefix can substitute for a lane.
enum VfpuConstant : u32 {
    kVfpuConstZero = 0,
    kVfpuConstOne = 1,
    kVfpuConstTwo = 2,
    kVfpuConstHalf = 3,
    kVfpuConstThree = 4,
    kVfpuConstThird = 5,
    kVfpuConstFourth = 6,
    kVfpuConstSixth = 7,
};

class Vfpu {
  public:
    Vfpu();

    // Executes a VFPU instruction. Returns false when the encoding is not
    // implemented, which makes the CPU stop with a diagnostic.
    bool execute(Cpu &cpu, u32 instruction, u32 address);

    // The vector register file. The same storage is seen as floats by the
    // vector operations and as words by lv.s, sv.s and the move
    // instructions.
    union {
        float f[128];
        u32 i[128];
    } registers_;

    // The control registers.
    u32 control_[kVfpuControlCount] = {};

    // Reads a vector register.
    void readVector(u32 reg, VectorSize size, float *out) const;

    // Writes a vector register, honouring the destination write mask.
    void writeVector(u32 reg, VectorSize size, const float *in);

    // Reads and writes a matrix of vectors.
    void readMatrix(u32 reg, MatrixSize size, float *out) const;
    void writeMatrix(u32 reg, MatrixSize size, const float *in);

    // The number of lanes an operation touches.
    static u32 laneCount(VectorSize size) { return static_cast<u32>(size); }

  private:
    bool executeCop2(Cpu &cpu, u32 instruction, u32 address);
    bool executeArithmetic(Cpu &cpu, u32 instruction, u32 address);
    bool executeCompare(Cpu &cpu, u32 instruction, u32 address);
    bool executeLoadStoreSingle(Cpu &cpu, u32 instruction, u32 address);
    bool executeLoadStoreQuad(Cpu &cpu, u32 instruction, u32 address);
    bool executePrefix(Cpu &cpu, u32 instruction, u32 address);
    bool executeRotate(Cpu &cpu, u32 instruction, u32 address);

    // The two operand families of the 0x34 opcode.
    bool executeVectorGroup(Cpu &cpu, u32 instruction, u32 address);
    bool executeVectorVector(Cpu &cpu, u32 instruction, u32 address);
    bool executeConversion(Cpu &cpu, u32 instruction, u32 address);
    bool executeCompareConvert(Cpu &cpu, u32 instruction, u32 address);
    bool executeConstant(Cpu &cpu, u32 instruction, u32 address);
    bool executeFloatToInt(Cpu &cpu, u32 instruction, u32 address);
    bool executeIntToFloat(Cpu &cpu, u32 instruction, u32 address);
    bool executeConditionalMove(Cpu &cpu, u32 instruction, u32 address);

    // The prefixes.
    void applyPrefixST(float *values, VectorSize size, u32 prefix,
                       float invalid = 0.0f) const;
    void applySwizzleS(float *values, VectorSize size, float invalid = 0.0f) const;
    void applySwizzleT(float *values, VectorSize size, float invalid = 0.0f) const;
    void applyPrefixD(float *values, VectorSize size, bool onlyWriteMask = false) const;
    void retainInvalidSwizzleST(float *values, VectorSize size) const;
    void eatPrefixes();
    u32 rewritePrefix(u32 control, u32 remove, u32 add) const;

    // The destination write mask, from the D prefix.
    u32 writeMask() const;
    bool laneMasked(u32 lane) const;

    // Writes a vector without letting the write mask get in the way, the
    // way the hardware's loads do.
    void writeLoadedVector(u32 reg, const float *values);
};

} // namespace psp
} // namespace gameport

#endif // GAMEPORT_PSP_VFPU_H
