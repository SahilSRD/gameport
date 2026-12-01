// types.h - fixed-width types used by the PSP runtime.
//
// The PSP is a 32-bit little-endian machine; the port runs on 64-bit ARM
// but the emulated address space is always 32 bits wide, so every address
// and every word moved through the CPU core is a uint32_t.

#ifndef GAMEPORT_PSP_TYPES_H
#define GAMEPORT_PSP_TYPES_H

#include <cstddef>
#include <cstdint>

namespace gameport {
namespace psp {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using s8 = std::int8_t;
using s16 = std::int16_t;
using s32 = std::int32_t;
using u64 = std::uint64_t;
using s64 = std::int64_t;

// PSP byte order is little-endian. The helpers below are deliberately
// byte-at-a-time so that they work regardless of the host's endianness.
inline u16 load16(const u8 *p) {
    return static_cast<u16>(p[0]) | static_cast<u16>(p[1]) << 8;
}

inline u32 load32(const u8 *p) {
    return static_cast<u32>(p[0]) | static_cast<u32>(p[1]) << 8 |
           static_cast<u32>(p[2]) << 16 | static_cast<u32>(p[3]) << 24;
}

inline void store16(u8 *p, u16 v) {
    p[0] = static_cast<u8>(v);
    p[1] = static_cast<u8>(v >> 8);
}

inline void store32(u8 *p, u32 v) {
    p[0] = static_cast<u8>(v);
    p[1] = static_cast<u8>(v >> 8);
    p[2] = static_cast<u8>(v >> 16);
    p[3] = static_cast<u8>(v >> 24);
}

// The syscall codes at or above this value are calls into the HLE host.
//
// The module loader replaces every import stub with a `syscall` instruction
// whose code is `kHleSyscallBase + index`, where the index is the position
// of the imported symbol in the module's import table. The offset keeps the
// trap apart from the game's own use of the instruction.
constexpr u32 kHleSyscallBase = 0x1000;

} // namespace psp
} // namespace gameport

#endif // GAMEPORT_PSP_TYPES_H
