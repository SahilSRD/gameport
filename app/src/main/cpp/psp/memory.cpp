// memory.cpp - PSP address space implementation.

#include "psp/memory.h"

#include <cstring>

namespace gameport {
namespace psp {

Memory::Memory() {
    mapRegion(kKernelBase, kKernelSize, "kernel");
    mapRegion(kScratchPadBase, kScratchPadSize, "scratchpad");
    mapRegion(kUserBase, kUserSize, "user");
    mapRegion(kVramBase, kVramSize, "vram");
    mapRegion(kIopBase, kIopSize, "iop");
}

void Memory::mapRegion(u32 base, u32 size, const std::string &name) {
    MemoryRegion region;
    region.base = base;
    region.size = size;
    region.name = name;
    region.bytes.assign(size, 0);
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

u8 *Memory::hostPointer(u32 address) {
    MemoryRegion *region = findMutable(address);
    if (region == nullptr) {
        return nullptr;
    }
    return region->bytes.data() + (address - region->base);
}

const u8 *Memory::hostPointer(u32 address) const {
    const MemoryRegion *region = find(address);
    if (region == nullptr) {
        return nullptr;
    }
    return region->bytes.data() + (address - region->base);
}

u8 Memory::read8(u32 address, bool *fault) const {
    const MemoryRegion *region = find(address);
    if (region == nullptr) {
        noteFault();
        if (fault != nullptr) {
            *fault = true;
        }
        return 0;
    }
    return region->bytes[address - region->base];
}

u16 Memory::read16(u32 address, bool *fault) const {
    const MemoryRegion *region = find(address);
    if (region == nullptr || address - region->base + 2 > region->size) {
        noteFault();
        if (fault != nullptr) {
            *fault = true;
        }
        return 0;
    }
    return load16(region->bytes.data() + (address - region->base));
}

u32 Memory::read32(u32 address, bool *fault) const {
    const MemoryRegion *region = find(address);
    if (region == nullptr || address - region->base + 4 > region->size) {
        noteFault();
        if (fault != nullptr) {
            *fault = true;
        }
        return 0;
    }
    return load32(region->bytes.data() + (address - region->base));
}

void Memory::write8(u32 address, u8 value, bool *fault) {
    MemoryRegion *region = findMutable(address);
    if (region == nullptr) {
        noteFault();
        if (fault != nullptr) {
            *fault = true;
        }
        return;
    }
    region->bytes[address - region->base] = value;
}

void Memory::write16(u32 address, u16 value, bool *fault) {
    MemoryRegion *region = findMutable(address);
    if (region == nullptr || address - region->base + 2 > region->size) {
        noteFault();
        if (fault != nullptr) {
            *fault = true;
        }
        return;
    }
    gameport::psp::store16(region->bytes.data() + (address - region->base), value);
}

void Memory::write32(u32 address, u32 value, bool *fault) {
    MemoryRegion *region = findMutable(address);
    if (region == nullptr || address - region->base + 4 > region->size) {
        noteFault();
        if (fault != nullptr) {
            *fault = true;
        }
        return;
    }
    gameport::psp::store32(region->bytes.data() + (address - region->base), value);
}

void Memory::readBlock(u32 address, void *destination, u32 size) const {
    u8 *out = static_cast<u8 *>(destination);
    while (size > 0) {
        const MemoryRegion *region = find(address);
        if (region == nullptr) {
            noteFault();
            std::memset(out, 0, size);
            return;
        }
        u32 offset = address - region->base;
        u32 chunk = region->size - offset;
        if (chunk > size) {
            chunk = size;
        }
        std::memcpy(out, region->bytes.data() + offset, chunk);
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
            noteFault();
            return;
        }
        u32 offset = address - region->base;
        u32 chunk = region->size - offset;
        if (chunk > size) {
            chunk = size;
        }
        std::memcpy(region->bytes.data() + offset, in, chunk);
        in += chunk;
        address += chunk;
        size -= chunk;
    }
}

void Memory::fill(u32 address, u8 value, u32 size) {
    while (size > 0) {
        MemoryRegion *region = findMutable(address);
        if (region == nullptr) {
            noteFault();
            return;
        }
        u32 offset = address - region->base;
        u32 chunk = region->size - offset;
        if (chunk > size) {
            chunk = size;
        }
        std::memset(region->bytes.data() + offset, value, chunk);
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
