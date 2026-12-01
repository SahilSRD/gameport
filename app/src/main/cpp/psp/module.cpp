// module.cpp - PSP module loader.

#include "psp/module.h"

#include <cstdio>
#include <cstring>

namespace gameport {
namespace psp {

namespace {

// Reads a NUL-terminated string out of the emulated address space.
std::string readCString(Memory &memory, u32 address, u32 limit = 256) {
    std::string result;
    for (u32 i = 0; i < limit; ++i) {
        const u8 c = memory.read8(address + i);
        if (c == 0) {
            return result;
        }
        result.push_back(static_cast<char>(c));
    }
    return result;
}

} // namespace

bool ModuleLoader::applyRelocations(Memory &memory, const ElfFile &elf,
                                    u32 baseAddress, u32 *applied,
                                    std::string *error) {
    (void)baseAddress;
    *applied = 0;

    // The runtime address of every loadable segment.
    std::vector<u32> segmentAddress(elf.segments().size(), 0);
    std::vector<bool> segmentLoaded(elf.segments().size(), false);
    for (size_t i = 0; i < elf.segments().size(); ++i) {
        const ElfSegment &segment = elf.segments()[i];
        if (segment.type != kSegmentLoad) {
            continue;
        }
        segmentLoaded[i] = true;
        segmentAddress[i] = baseAddress + segment.vaddr;
    }

    // Relocations are applied section by section, because the HI16/LO16
    // pairing only looks at the relocations of the same section.
    u32 groupIndex = 0;
    for (const ElfSection &section : elf.sections()) {
        if (section.type != kSectionMipsRel) {
            continue;
        }
        if (groupIndex >= elf.relocationGroups().size()) {
            break;
        }
        const auto &group = elf.relocationGroups()[groupIndex++];
        const u32 first = group.first;
        const u32 count = group.second;

        // Read the original value of every relocation site first: the
        // HI16 handler needs the unmodified LO16 instruction.
        std::vector<u32> original(count, 0);
        for (u32 r = 0; r < count; ++r) {
            const ElfRelocation &relocation = elf.relocations()[first + r];
            if (relocation.targetSegment >= segmentAddress.size() ||
                !segmentLoaded[relocation.targetSegment]) {
                continue;
            }
            const u32 address =
                segmentAddress[relocation.targetSegment] + relocation.offset;
            original[r] = memory.read32(address);
        }

        // Index of the next relocation that can serve as the low half of a
        // HI16 pair. This mirrors the rule the PSP linker uses: a HI16
        // pairs with the next LO16 relocation, skipping other HI16s.
        std::vector<u32> nextLo(count + 1, UINT32_MAX);
        for (u32 r = count; r-- > 0;) {
            const ElfRelocation &relocation = elf.relocations()[first + r];
            const bool candidate =
                (relocation.type == kRMipsLo16 || relocation.type == kRMips16) &&
                relocation.targetSegment < segmentAddress.size() &&
                segmentLoaded[relocation.targetSegment];
            nextLo[r] = candidate ? r : nextLo[r + 1];
        }

        for (u32 r = 0; r < count; ++r) {
            const ElfRelocation &relocation = elf.relocations()[first + r];
            if (relocation.targetSegment >= segmentAddress.size() ||
                !segmentLoaded[relocation.targetSegment]) {
                continue;
            }
            const u32 address =
                segmentAddress[relocation.targetSegment] + relocation.offset;
            u32 value = original[r];

            u32 relocateTo = 0;
            if (relocation.sourceSegment < segmentAddress.size() &&
                segmentLoaded[relocation.sourceSegment]) {
                relocateTo = segmentAddress[relocation.sourceSegment];
            }

            switch (relocation.type) {
            case kRMips32: {
                // A full address: the addend is the value already stored.
                value += relocateTo;
                break;
            }
            case kRMips26: {
                // j / jal. The instruction holds the target as an offset
                // from the start of the referenced segment; the loader
                // rebases it into the instruction's 26-bit field.
                value = (value & 0xFC000000u) |
                        (((value & 0x03FFFFFFu) + (relocateTo >> 2)) & 0x03FFFFFFu);
                break;
            }
            case kRMipsHi16: {
                // The high half of a lui/addiu pair. The 32-bit value is
                // rebuilt from the high half, the signed low half of the
                // matching LO16 relocation, and the segment base.
                const u32 loIndex = nextLo[r + 1];
                if (loIndex == UINT32_MAX) {
                    // No pair found: leave the instruction alone rather
                    // than guessing a value.
                    continue;
                }
                s32 low = static_cast<s32>(static_cast<s16>(original[loIndex] & 0xFFFF));
                u32 full = (value & 0xFFFF) << 16;
                full += static_cast<u32>(low);
                full += relocateTo;
                // The instruction that consumes the low half is normally
                // an `addiu`, which sign extends its immediate. The high
                // half therefore has to be rounded up by one whenever the
                // low half is negative, otherwise the pair addresses a
                // location 64 KiB below the one the linker meant. This is
                // what the PSP firmware does.
                const s32 lowOut = static_cast<s32>(static_cast<s16>(full & 0xFFFF));
                const u32 rounded = full - static_cast<u32>(lowOut);
                const u16 high = static_cast<u16>(rounded >> 16);
                value = (value & 0xFFFF0000u) | high;
                break;
            }
            case kRMipsLo16: {
                // The low half of a pair, or a stand-alone 16-bit addend.
                value = (value & 0xFFFF0000u) |
                        (((value & 0xFFFF) + relocateTo) & 0xFFFF);
                break;
            }
            case kRMips16: {
                value = (value & 0xFFFF0000u) |
                        ((static_cast<u32>(static_cast<s32>(value & 0xFFFF) +
                                           static_cast<s32>(relocateTo)) &
                         0xFFFF));
                break;
            }
            case kRMipsGpRel16:
            case kRMipsNone:
            default:
                continue;
            }

            memory.write32(address, value);
            ++*applied;
        }
    }

    (void)error;
    return true;
}

bool ModuleLoader::readModuleInfo(Memory &memory, const ElfFile &elf,
                                   u32 baseAddress, ModuleInfo *out,
                                   std::string *error) {
    // The module info lives in the section the linker put it in. A retail
    // module may have no section table at all, in which case the firmware
    // finds it at the first segment's physical address, which is a *file*
    // offset rather than a virtual address.
    const ElfSection *section = elf.findSection(".rodata.sceModuleInfo");
    u32 address = 0;
    bool pointersAreRelative = false;
    if (section != nullptr) {
        address = baseAddress + section->address;
    } else {
        for (const ElfSegment &segment : elf.segments()) {
            if (segment.type != kSegmentLoad) {
                continue;
            }
            address = baseAddress + (segment.paddr & 0x7FFFFFFF);
            pointersAreRelative = true;
            break;
        }
    }
    if (address == 0) {
        if (error != nullptr) {
            *error = "module has no module info";
        }
        return false;
    }

    ModuleInfo info;
    info.infoAddress = address;
    info.attributes = memory.read16(address);
    info.version = memory.read16(address + 2);
    info.name = readCString(memory, address + 4, 28);
    info.gp = memory.read32(address + 32);
    info.libent = memory.read32(address + 36);
    info.libentEnd = memory.read32(address + 40);
    info.libstub = memory.read32(address + 44);
    info.libstubEnd = memory.read32(address + 48);

    if (pointersAreRelative) {
        // Without a relocation table the pointers inside the module info
        // are still module relative.
        info.gp += baseAddress;
        info.libent += baseAddress;
        info.libentEnd += baseAddress;
        info.libstub += baseAddress;
        info.libstubEnd += baseAddress;
    }

    if (info.name.empty()) {
        if (error != nullptr) {
            *error = "module info has no name";
        }
        return false;
    }

    *out = info;
    return true;
}

bool ModuleLoader::readImportTable(Memory &memory, const ElfFile &elf,
                                    u32 baseAddress, const ModuleInfo &info,
                                    std::vector<ImportLibrary> *out,
                                    std::string *error) {
    (void)elf;
    (void)baseAddress;
    out->clear();

    if (info.libstub == 0 || info.libstubEnd <= info.libstub) {
        // A module that imports nothing has an empty import table.
        return true;
    }

    u32 position = info.libstub;
    while (position + 12 <= info.libstubEnd) {
        ImportLibrary library;
        library.recordAddress = position;
        const u32 namePointer = memory.read32(position);
        library.version = memory.read16(position + 4);
        library.flags = memory.read16(position + 6);
        const u8 sizeWords = memory.read8(position + 8);
        library.numVars = memory.read8(position + 9);
        library.numFuncs = memory.read16(position + 10);
        library.nidAddress = memory.read32(position + 12);
        library.stubAddress = memory.read32(position + 16);

        if (sizeWords < 5) {
            // A nonsensical record size would loop forever.
            break;
        }

        library.name = readCString(memory, namePointer);
        for (u32 i = 0; i < library.numFuncs; ++i) {
            library.nids.push_back(memory.read32(library.nidAddress + i * 4));
        }
        out->push_back(std::move(library));

        position += sizeWords * 4;
    }

    if (error != nullptr && out->empty()) {
        *error = "import table could not be read";
    }
    return true;
}

bool ModuleLoader::load(Memory &memory, const u8 *data, size_t size,
                        u32 baseAddress, LoadedModule *out,
                        std::string *error) {
    ElfFile elf;
    if (!elf.parse(data, size, error)) {
        return false;
    }

    // The module info decides the mode, and the mode decides the base
    // address, so peek at it before choosing where to load the image.
    if (baseAddress == 0) {
        baseAddress = kUserModuleBase;
        const ElfSection *section = elf.findSection(".rodata.sceModuleInfo");
        if (section != nullptr) {
            const u16 attributes = load16(data + section->offset);
            if ((attributes & 0x1000) != 0) {
                baseAddress = kKernelModuleBase;
            }
        }
    }

    LoadedModule module;
    module.baseAddress = baseAddress;

    // The segments are copied with their file contents; the loader needs
    // the file data, which the ELF parser does not keep, so re-read the
    // segment contents here.
    for (const ElfSegment &segment : elf.segments()) {
        if (segment.type != kSegmentLoad) {
            continue;
        }
        const u32 destination = baseAddress + segment.vaddr;
        if (segment.filesz > 0) {
            if (static_cast<size_t>(segment.offset) + segment.filesz > size) {
                if (error != nullptr) {
                    *error = "segment data is out of range";
                }
                return false;
            }
            memory.writeBlock(destination, data + segment.offset, segment.filesz);
        }
        if (segment.memsz > segment.filesz) {
            memory.fill(destination + segment.filesz, 0, segment.memsz - segment.filesz);
        }
    }

    // The relocations have to be applied before the module info is read:
    // the pointers inside the module info are patched by them.
    u32 applied = 0;
    if (!applyRelocations(memory, elf, baseAddress, &applied, error)) {
        return false;
    }
    module.appliedRelocations = applied;
    module.relocationCount = static_cast<u32>(elf.relocations().size());

    if (!readModuleInfo(memory, elf, baseAddress, &module.info, error)) {
        return false;
    }

    if (!readImportTable(memory, elf, baseAddress, module.info, &module.imports,
                         error)) {
        return false;
    }
    module.importStubCount = module.totalImportedSymbols();

    // Flatten the import table so that every symbol has a stable index.
    for (const ImportLibrary &library : module.imports) {
        for (u32 i = 0; i < library.numFuncs; ++i) {
            module.importStubs.push_back(library.stubAddress + i * 8);
            module.importNids.push_back(library.nids[i]);
        }
    }
    module.entryPoint = baseAddress + elf.entry();

    *out = std::move(module);
    return true;
}

u32 patchImportStubs(Memory &memory, const LoadedModule &module) {
    u32 patched = 0;
    for (u32 index = 0; index < module.importStubs.size(); ++index) {
        const u32 address = module.importStubs[index];
        if (address == 0) {
            continue;
        }
        // The syscall instruction carries a twenty bit code in bits 6..25.
        const u32 code = kHleSyscallBase + index;
        const u32 instruction = 0x0000000Cu | (code << 6);
        memory.write32(address, instruction);
        // The second word of the stub was a nop and is never reached, but it
        // is cleared so that a stray jump into it cannot do anything.
        memory.write32(address + 4, 0);
        ++patched;
    }
    return patched;
}

} // namespace psp
} // namespace gameport