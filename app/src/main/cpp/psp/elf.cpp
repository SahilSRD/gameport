// elf.cpp - ELF32 reader for PSP modules.

#include "psp/elf.h"

#include <cstring>

namespace gameport {
namespace psp {

namespace {

std::string readCString(const u8 *data, size_t size, size_t offset) {
    if (offset >= size) {
        return std::string();
    }
    const char *start = reinterpret_cast<const char *>(data + offset);
    size_t maxLength = size - offset;
    size_t length = 0;
    while (length < maxLength && start[length] != '\0') {
        ++length;
    }
    return std::string(start, length);
}

} // namespace

bool ElfFile::parse(const u8 *data, size_t size, std::string *error) {
    auto fail = [&](const char *message) {
        if (error != nullptr) {
            *error = message;
        }
        return false;
    };

    if (size < 52) {
        return fail("ELF image is too small");
    }
    if (std::memcmp(data, "\x7f" "ELF", 4) != 0) {
        return fail("not an ELF image");
    }
    if (data[4] != 1) {
        return fail("not a 32-bit ELF image");
    }
    if (data[5] != 1) {
        return fail("not a little-endian ELF image");
    }

    type_ = load16(data + 16);
    machine_ = load16(data + 18);
    entry_ = load32(data + 24);
    const u32 phoff = load32(data + 28);
    const u32 shoff = load32(data + 32);
    flags_ = load32(data + 36);
    const u16 phentsize = load16(data + 42);
    const u16 phnum = load16(data + 44);
    const u16 shentsize = load16(data + 46);
    const u16 shnum = load16(data + 48);
    const u16 shstrndx = load16(data + 50);

    if (type_ != kTypeExec && type_ != kTypeSce) {
        if (error != nullptr) {
            char buffer[64];
            std::snprintf(buffer, sizeof(buffer), "unexpected ELF type 0x%04x", type_);
            *error = buffer;
        }
        return false;
    }

    // Program headers.
    if (phnum > 0) {
        if (phentsize < 32 || static_cast<size_t>(phoff) + phnum * phentsize > size) {
            return fail("program headers are out of range");
        }
        for (u16 i = 0; i < phnum; ++i) {
            const u8 *p = data + phoff + i * phentsize;
            ElfSegment segment;
            segment.type = load32(p + 0);
            segment.offset = load32(p + 4);
            segment.vaddr = load32(p + 8);
            segment.paddr = load32(p + 12);
            segment.filesz = load32(p + 16);
            segment.memsz = load32(p + 20);
            segment.flags = load32(p + 24);
            segment.align = load32(p + 28);
            segments_.push_back(segment);
        }
    }

    // Section headers.
    if (shnum > 0) {
        if (shentsize < 40 || static_cast<size_t>(shoff) + shnum * shentsize > size) {
            return fail("section headers are out of range");
        }
        for (u16 i = 0; i < shnum; ++i) {
            const u8 *p = data + shoff + i * shentsize;
            ElfSection section;
            section.nameOffset = load32(p + 0);
            section.type = load32(p + 4);
            section.flags = load32(p + 8);
            section.address = load32(p + 12);
            section.offset = load32(p + 16);
            section.size = load32(p + 20);
            section.link = load32(p + 24);
            section.info = load32(p + 28);
            section.addralign = load32(p + 32);
            section.entrySize = load32(p + 36);
            sections_.push_back(section);
        }

        if (shstrndx < sections_.size()) {
            const ElfSection &strtab = sections_[shstrndx];
            if (static_cast<size_t>(strtab.offset) + strtab.size <= size) {
                for (ElfSection &section : sections_) {
                    section.name = readCString(data, size, strtab.offset + section.nameOffset);
                }
            }
        }
    }

    // Relocations. Each relocation section names the section it applies to
    // through sh_info, and the entries are read in file order because the
    // HI16/LO16 pairing depends on that order.
    for (u32 i = 0; i < sections_.size(); ++i) {
        const ElfSection &section = sections_[i];
        if (section.type != kSectionMipsRel) {
            continue;
        }
        if (static_cast<size_t>(section.offset) + section.size > size) {
            if (error != nullptr) {
                *error = "relocation section is out of range";
            }
            return false;
        }
        const u32 first = static_cast<u32>(relocations_.size());
        const u32 count = section.entrySize > 0 ? section.size / section.entrySize
                                                : section.size / 8;
        for (u32 r = 0; r < count; ++r) {
            const u8 *p = data + section.offset + r * 8;
            ElfRelocation relocation;
            relocation.offset = load32(p + 0);
            const u32 info = load32(p + 4);
            relocation.type = info & 0xF;
            relocation.targetSegment = (info >> 8) & 0xFF;
            relocation.sourceSegment = (info >> 16) & 0xFF;
            relocations_.push_back(relocation);
        }
        relocationGroups_.emplace_back(first, count);
        (void)section.info;
    }

    return true;
}

const ElfSection *ElfFile::findSection(const std::string &name) const {
    for (const ElfSection &section : sections_) {
        if (section.name == name) {
            return &section;
        }
    }
    return nullptr;
}

std::vector<ElfRelocation> ElfFile::relocationsFor(u32 sectionIndex) const {
    std::vector<ElfRelocation> result;
    u32 groupIndex = 0;
    for (const ElfSection &section : sections_) {
        if (section.type != kSectionMipsRel) {
            continue;
        }
        if (groupIndex >= relocationGroups_.size()) {
            break;
        }
        if (section.info == sectionIndex) {
            const auto &group = relocationGroups_[groupIndex];
            for (u32 r = 0; r < group.second; ++r) {
                result.push_back(relocations_[group.first + r]);
            }
        }
        ++groupIndex;
    }
    return result;
}

} // namespace psp
} // namespace gameport
