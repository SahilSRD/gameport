// memory.cpp - PSP address space implementation.

#include "psp/memory.h"

#include <cstring>

namespace gameport {
namespace psp {

Memory::Memory() {
    // The null page, the scratch pad and the kernel's view of the main
    // RAM. The scratch pad sits inside the kernel's address space, so the
    // kernel RAM is mapped around it.
    mapRegion(kNullPageBase, kNullPageSize, "null page");
    mapRegion(kScratchPadBase, kScratchPadSize, "scratchpad");
    mapRegion(kKernelBase, kKernelSize, "kernel");

    mapRegion(kUserBase, kUserSize, "user");

    // The scratch pad and the user RAM are also visible through windows
    // that only change the kernel and uncached flag bits. The game stages
    // its display lists in the uncached scratch pad.
    mapAlias(kScratchPadUncachedBase, kScratchPadSize, kScratchPadBase,
             "scratchpad uncached");
    mapAlias(kUserUncachedBase, kUserSize, kUserBase, "user uncached");
    mapAlias(kScratchPadKernelBase, kScratchPadSize, kScratchPadBase,
             "scratchpad kernel");
    mapAlias(kScratchPadKernelUncachedBase, kScratchPadSize, kScratchPadBase,
             "scratchpad kernel uncached");
    mapAlias(kUserKernelBase, kUserSize, kUserBase, "user kernel");
    mapAlias(kUserKernelUncachedBase, kUserSize, kUserBase,
             "user kernel uncached");

    // The VRAM and the windows that show the same memory.
    mapRegion(kVramBase, kVramSize, "vram");
    mapAlias(0x04200000, kVramSize, kVramBase, "vram mirror");
    mapAlias(0x04400000, kVramSize, kVramBase, "vram mirror");
    mapAlias(0x04600000, kVramSize, kVramBase, "vram mirror");
    mapAlias(0x44000000, kVramSize, kVramBase, "vram uncached");
    mapAlias(0x44200000, kVramSize, kVramBase, "vram uncached");
    mapAlias(0x44400000, kVramSize, kVramBase, "vram uncached");
    mapAlias(0x44600000, kVramSize, kVramBase, "vram uncached");

    mapRegion(kIopBase, kIopSize, "iop");
}

void Memory::mapRegion(u32 base, u32 size, const std::string &name) {
    MemoryRegion region;
    region.base = base;
    region.size = size;
    region.name = name;
    region.bytes = std::make_shared<std::vector<u8>>(size, 0);
    regions_.push_back(std::move(region));
}

void Memory::mapAlias(u32 base, u32 size, u32 targetBase, const std::string &name) {
    const MemoryRegion *target = find(targetBase);
    if (target == nullptr) {
        return;
    }
    MemoryRegion region;
    region.base = base;
    region.size = size;
    region.name = name;
    region.bytes = target->bytes;
    regions_.push_back(std::move(region));
}

const MemoryRegion *Memory::regionAt(u32 address) const { return find(address); }

const MemoryRegion *Memory::find(u32 address) const {
    for (const MemoryRegion &region : regions_) {
        if (address >= region.base && address - region.base < region.size) {
            return &region;
        }
    }
    return nullptr;
}

MemoryRegion *Memory::findMutable(u32 address) {
    for (MemoryRegion &region : regions_) {
        if (address >= region.base && address - region.base < region.size) {
            return &region;
        }
    }
    return nullptr;
}

void Memory::noteFault(u32 address) const {
    ++faults_;
    if (faultAddresses_.size() < 64) {
        for (u32 seen : faultAddresses_) {
            if (seen == address) {
                return;
            }
        }
        faultAddresses_.push_back(address);
    }
}

u8 *Memory::hostPointer(u32 address) {
    MemoryRegion *region = findMutable(address);
    if (region == nullptr) {
        return nullptr;
    }
    return region->bytes->data() + (address - region->base);
}

const u8 *Memory::hostPointer(u32 address) const {
    const MemoryRegion *region = find(address);
    if (region == nullptr) {
        return nullptr;
    }
    return region->bytes->data() + (address - region->base);
}

u8 Memory::read8(u32 address, bool *fault) const {
    const MemoryRegion *region = find(address);
    if (region == nullptr) {
        noteFault(address);
        if (fault != nullptr) {
            *fault = true;
        }
        return 0;
    }
    return (*region->bytes)[address - region->base];
}

u16 Memory::read16(u32 address, bool *fault) const {
    const MemoryRegion *region = find(address);
    if (region == nullptr || address - region->base + 2 > region->size) {
        noteFault(address);
        if (fault != nullptr) {
            *fault = true;
        }
        return 0;
    }
    return load16(region->bytes->data() + (address - region->base));
}

u32 Memory::read32(u32 address, bool *fault) const {
    const MemoryRegion *region = find(address);
    if (region == nullptr || address - region->base + 4 > region->size) {
        noteFault(address);
        if (fault != nullptr) {
            *fault = true;
        }
        return 0;
    }
    return load32(region->bytes->data() + (address - region->base));
}

void Memory::write8(u32 address, u8 value, bool *fault) {
    MemoryRegion *region = findMutable(address);
    if (region == nullptr) {
        noteFault(address);
        if (fault != nullptr) {
            *fault = true;
        }
        return;
    }
    (*region->bytes)[address - region->base] = value;
    if (writeObserver_) {
        writeObserver_(address, value, 1);
    }
}

void Memory::write16(u32 address, u16 value, bool *fault) {
    MemoryRegion *region = findMutable(address);
    if (region == nullptr || address - region->base + 2 > region->size) {
        noteFault(address);
        if (fault != nullptr) {
            *fault = true;
        }
        return;
    }
    gameport::psp::store16(region->bytes->data() + (address - region->base), value);
    if (writeObserver_) {
        writeObserver_(address, value, 2);
    }
}

void Memory::write32(u32 address, u32 value, bool *fault) {
    MemoryRegion *region = findMutable(address);
    if (region == nullptr || address - region->base + 4 > region->size) {
        noteFault(address);
        if (fault != nullptr) {
            *fault = true;
        }
        return;
    }
    gameport::psp::store32(region->bytes->data() + (address - region->base), value);
    if (writeObserver_) {
        writeObserver_(address, value, 4);
    }
}

u64 Memory::read64(u32 address, bool *fault) const {
    const MemoryRegion *region = find(address);
    if (region == nullptr || address - region->base + 8 > region->size) {
        noteFault(address);
        if (fault != nullptr) {
            *fault = true;
        }
        return 0;
    }
    const u8 *bytes = region->bytes->data() + (address - region->base);
    return static_cast<u64>(load32(bytes)) |
           (static_cast<u64>(load32(bytes + 4)) << 32);
}

void Memory::write64(u32 address, u64 value, bool *fault) {
    MemoryRegion *region = findMutable(address);
    if (region == nullptr || address - region->base + 8 > region->size) {
        noteFault(address);
        if (fault != nullptr) {
            *fault = true;
        }
        return;
    }
    u8 *bytes = region->bytes->data() + (address - region->base);
    store32(bytes, static_cast<u32>(value));
    store32(bytes + 4, static_cast<u32>(value >> 32));
    if (writeObserver_) {
        writeObserver_(address, static_cast<u32>(value), 4);
        writeObserver_(address + 4, static_cast<u32>(value >> 32), 4);
    }
}

void Memory::readBlock(u32 address, void *destination, u32 size) const {
    u8 *out = static_cast<u8 *>(destination);
    while (size > 0) {
        const MemoryRegion *region = find(address);
        if (region == nullptr) {
            noteFault(address);
            std::memset(out, 0, size);
            return;
        }
        u32 offset = address - region->base;
        u32 chunk = region->size - offset;
        if (chunk > size) {
            chunk = size;
        }
        std::memcpy(out, region->bytes->data() + offset, chunk);
        out += chunk;
        address += chunk;
        size -= chunk;
    }
}

void Memory::writeBlock(u32 address, const void *source, u32 size) {
    const u8 *in = static_cast<const u8 *>(source);
    while (size > 0) {
        MemoryRegion *region = findMutable(address);
        if (region == nullptr) {
            noteFault(address);
            return;
        }
        u32 offset = address - region->base;
        u32 chunk = region->size - offset;
        if (chunk > size) {
            chunk = size;
        }
        std::memcpy(region->bytes->data() + offset, in, chunk);
        in += chunk;
        address += chunk;
        size -= chunk;
    }
}

void Memory::fill(u32 address, u8 value, u32 size) {
    while (size > 0) {
        MemoryRegion *region = findMutable(address);
        if (region == nullptr) {
            noteFault(address);
            return;
        }
        u32 offset = address - region->base;
        u32 chunk = region->size - offset;
        if (chunk > size) {
            chunk = size;
        }
        std::memset(region->bytes->data() + offset, value, chunk);
        address += chunk;
        size -= chunk;
    }
}

void Memory::copy(u32 destination, u32 source, u32 size) {
    // Overlapping copies are possible, so go through a bounce buffer.
    std::vector<u8> bounce(size);
    readBlock(source, bounce.data(), size);
    writeBlock(destination, bounce.data(), size);
}

} // namespace psp
} // namespace gameport
