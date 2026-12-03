// memory.h - the PSP's address space.
//
// The PSP exposes several physically distinct RAM regions through one flat
// 32-bit address space. The port models them as separate blocks so that a
// wild pointer cannot scribble over a neighbouring region.
//
//   0x00000000 - 0x0000FFFF   the null page         (64 KiB)
//   0x00010000 - 0x0001FFFF   scratch pad           (64 KiB)
//   0x00020000 - 0x007FFFFF   kernel RAM            (8 MiB)
//   0x04000000 - 0x041FFFFF   VRAM                  (2 MiB)
//   0x04200000, 0x04400000, 0x04600000 the VRAM's other mirrors
//   0x44000000 - 0x447FFFFF   the same VRAM, uncached
//   0x08000000 - 0x09FFFFFF   user RAM              (32 MiB)
//   0x70000000 - 0x7000FFFF   IOP RAM               (64 KiB)
//
// The PSP's address space has two flag bits: bit 31 marks the kernel's
// view of a region and bit 30 marks the uncached view of a region. The
// windows that only differ in those bits show the same bytes, so they are
// mapped as aliases:
//
//   0x40010000 - 0x4001FFFF   scratch pad, uncached
//   0x48000000 - 0x49FFFFFF   user RAM, uncached
//   0x80010000 - 0x8001FFFF   scratch pad, kernel
//   0x88000000 - 0x89FFFFFF   user RAM, kernel
//   0xC0010000 - 0xC001FFFF   scratch pad, kernel and uncached
//   0xC8000000 - 0xC9FFFFFF   user RAM, kernel and uncached
//
// Reads and writes outside a mapped region are faults: the CPU core turns
// them into a "memory access exception" instead of letting the host process
// crash.

#ifndef GAMEPORT_PSP_MEMORY_H
#define GAMEPORT_PSP_MEMORY_H

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "psp/types.h"

namespace gameport {
namespace psp {

struct MemoryRegion {
    u32 base = 0;
    u32 size = 0;
    // The backing storage. Several regions can share one block, which is
    // how the VRAM's mirrors work.
    std::shared_ptr<std::vector<u8>> bytes;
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
    u64 read64(u32 address, bool *fault = nullptr) const;
    void write8(u32 address, u8 value, bool *fault = nullptr);
    void write16(u32 address, u16 value, bool *fault = nullptr);
    void write32(u32 address, u32 value, bool *fault = nullptr);
    void write64(u32 address, u64 value, bool *fault = nullptr);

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

    // Maps another window onto the storage of an existing region, the way
    // the VRAM's mirrors work.
    void mapAlias(u32 base, u32 size, u32 targetBase, const std::string &name);

    const MemoryRegion *regionAt(u32 address) const;

    // Diagnostics.
    u64 faultCount() const { return faults_; }
    void resetFaults() { faults_ = 0; }

    // The addresses of the first few unmapped accesses, which is what the
    // host test prints when the guest walks off into memory that is not
    // there.
    const std::vector<u32> &faultAddresses() const { return faultAddresses_; }

    // A write observer, used by the host test to watch what the guest
    // writes into a region of memory.
    using WriteObserver = std::function<void(u32 address, u32 value, u32 size)>;
    void setWriteObserver(WriteObserver observer) {
        writeObserver_ = std::move(observer);
    }

    // Scratch pad helpers (used by the graphics stubs).
    static constexpr u32 kScratchPadBase = 0x00010000;
    static constexpr u32 kScratchPadSize = 0x00010000;
    // The uncached and kernel windows onto the same bytes.
    static constexpr u32 kScratchPadUncachedBase = 0x40010000;
    static constexpr u32 kScratchPadKernelBase = 0x80010000;
    static constexpr u32 kScratchPadKernelUncachedBase = 0xC0010000;
    static constexpr u32 kUserBase = 0x08000000;
    // The PSP's user partition is 32 MiB in the kernel's view; the game's
    // module is loaded at 0x08804000 and the free memory above it is what
    // the game's own allocator is built on.
    static constexpr u32 kUserSize = 0x02000000;
    static constexpr u32 kUserUncachedBase = 0x48000000;
    static constexpr u32 kUserKernelBase = 0x88000000;
    static constexpr u32 kUserKernelUncachedBase = 0xC8000000;
    static constexpr u32 kNullPageBase = 0x00000000;
    static constexpr u32 kNullPageSize = 0x00010000;
    static constexpr u32 kKernelBase = 0x00020000;
    static constexpr u32 kKernelSize = 0x007E0000;
    static constexpr u32 kVramBase = 0x04000000;
    static constexpr u32 kVramSize = 0x00200000;
    static constexpr u32 kIopBase = 0x70000000;
    static constexpr u32 kIopSize = 0x00010000;

  private:
    const MemoryRegion *find(u32 address) const;
    MemoryRegion *findMutable(u32 address);
    void noteFault(u32 address) const;

    std::vector<MemoryRegion> regions_;
    mutable u64 faults_ = 0;
    mutable std::vector<u32> faultAddresses_;
    WriteObserver writeObserver_;
};

} // namespace psp
} // namespace gameport

#endif // GAMEPORT_PSP_MEMORY_H
