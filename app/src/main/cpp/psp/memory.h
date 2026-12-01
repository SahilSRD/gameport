// memory.h - the PSP's address space.
//
// The PSP exposes several physically distinct RAM regions through one flat
// 32-bit address space. The port models them as separate blocks so that a
// wild pointer cannot scribble over a neighbouring region.
//
//   0x00000000 - 0x007FFFFF   kernel RAM        (8 MiB)
//   0x04000000 - 0x0400FFFF   scratch pad        (64 KiB)
//   0x08000000 - 0x08FFFFFF   user RAM           (16 MiB)
//   0x09000000 - 0x091FFFFF   VRAM               (2 MiB)
//   0x70000000 - 0x7000FFFF   IOP RAM            (64 KiB)
//
// Reads and writes outside a mapped region are faults: the CPU core turns
// them into a "memory access exception" instead of letting the host process
// crash.

#ifndef GAMEPORT_PSP_MEMORY_H
#define GAMEPORT_PSP_MEMORY_H

#include <cstdint>
#include <string>
#include <vector>

#include "psp/types.h"

namespace gameport {
namespace psp {

struct MemoryRegion {
    u32 base = 0;
    u32 size = 0;
    std::vector<u8> bytes;
    std::string name;
};

class Memory {
  public:
    Memory();

    // True when the address is backed by a mapped region.
    bool mapped(u32 address) const { return find(address) != nullptr; }

    // Byte accessors. `fault` is set when the address is not mapped; the
    // value returned is then zero so callers can keep going deterministically.
    u8 read8(u32 address, bool *fault = nullptr) const;
    u16 read16(u32 address, bool *fault = nullptr) const;
    u32 read32(u32 address, bool *fault = nullptr) const;
    void write8(u32 address, u8 value, bool *fault = nullptr);
    void write16(u32 address, u16 value, bool *fault = nullptr);
    void write32(u32 address, u32 value, bool *fault = nullptr);

    // Bulk access, used by the module loader and by the file I/O stubs.
    void readBlock(u32 address, void *destination, u32 size) const;
    void writeBlock(u32 address, const void *source, u32 size);
    void fill(u32 address, u8 value, u32 size);

    // Copies `size` bytes between two PSP addresses.
    void copy(u32 destination, u32 source, u32 size);

    // Direct pointer to the backing storage, or nullptr when unmapped.
    u8 *hostPointer(u32 address);
    const u8 *hostPointer(u32 address) const;

    // Region bookkeeping.
    void mapRegion(u32 base, u32 size, const std::string &name);
    const MemoryRegion *regionAt(u32 address) const;

    // Diagnostics.
    u64 faultCount() const { return faults_; }
    void resetFaults() { faults_ = 0; }

    // Scratch pad helpers (used by the graphics stubs).
    static constexpr u32 kScratchPadBase = 0x04000000;
    static constexpr u32 kScratchPadSize = 0x00010000;
    static constexpr u32 kUserBase = 0x08000000;
    static constexpr u32 kUserSize = 0x01000000;
    static constexpr u32 kKernelBase = 0x00000000;
    static constexpr u32 kKernelSize = 0x00800000;
    static constexpr u32 kVramBase = 0x09000000;
    static constexpr u32 kVramSize = 0x00200000;
    static constexpr u32 kIopBase = 0x70000000;
    static constexpr u32 kIopSize = 0x00010000;

  private:
    const MemoryRegion *find(u32 address) const;
    MemoryRegion *findMutable(u32 address);
    void noteFault() const { ++faults_; }

    std::vector<MemoryRegion> regions_;
    mutable u64 faults_ = 0;
};

} // namespace psp
} // namespace gameport

#endif // GAMEPORT_PSP_MEMORY_H
