// api_common.h - helpers shared by the PSP API implementations.

#ifndef GAMEPORT_PSP_API_COMMON_H
#define GAMEPORT_PSP_API_COMMON_H

#include <string>

#include "psp/cpu.h"
#include "psp/hle.h"
#include "psp/memory.h"

namespace gameport {
namespace psp {

// Reads a NUL-terminated string out of the guest's memory.
std::string readPspString(Memory &memory, u32 address, u32 limit = 1024);

// The n-th argument of a PSP call.
//
// The PSP does not use the standard MIPS convention for library calls.
// The first four arguments arrive in $a0 to $a3 and the next four in
// $t0 to $t3; only the ninth argument and beyond are passed on the
// stack. This is what the reference emulator does, and the game's own
// start-up code depends on it: it hands sceKernelCreateThread its
// thread attributes in $t0 and its option pointer in $t1.
u32 argument(Cpu &cpu, u32 index);

// A 64-bit argument.
//
// The PSP's calling convention puts the second word of a 64-bit value in
// an even numbered register, so a value that follows a single word
// argument skips a register to keep the pair aligned. The game relies on
// this: it hands sceIoLseek its offset in $a2 and $a3 and the "whence"
// in $t0, leaving $a1 alone.
//
// The pair is named by its first register, so `argument64(cpu, kRegA2)`
// reads $a2 and $a3.
u64 argument64(Cpu &cpu, u32 firstRegister);

// Leaves the result of a PSP call in $v0.
//
// The PSP's kernel clears the second return register as well, so that a
// call that returns a 64-bit value can be told apart from one that does
// not.
inline void returnValue(Cpu &cpu, s32 value) {
    cpu.setReg(kRegV0, static_cast<u32>(value));
    cpu.setReg(kRegV1, 0);
}

// Leaves a 64-bit result in $v0 and $v1.
inline void returnValue64(Cpu &cpu, u64 value) {
    cpu.setReg(kRegV0, static_cast<u32>(value));
    cpu.setReg(kRegV1, static_cast<u32>(value >> 32));
}

// Leaves a pointer in $v0.
inline void returnPointer(Cpu &cpu, u32 value) {
    cpu.setReg(kRegV0, value);
    cpu.setReg(kRegV1, 0);
}

} // namespace psp
} // namespace gameport

#endif // GAMEPORT_PSP_API_COMMON_H
