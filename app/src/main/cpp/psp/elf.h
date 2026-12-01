// elf.h - a minimal ELF32 reader for PSP modules.
//
// The PSP's modules are ELF32 little-endian, but they differ from a normal
// ELF in two important ways:
//
//  1. e_type is ET_SCE (0xFFA0) rather than ET_EXEC or ET_DYN.
//  2. There is no symbol table. Instead, the relocation entries carry the
//     *segment index* of both the location to patch and the target:
//
//         r_info bits  0.. 3 : relocation type
//         r_info bits  8..15 : index of the segment holding the location
//         r_info bits 16..23 : index of the segment the target is relative to
//
//     and r_offset is an offset *within* that segment, not an absolute
//     address. The "symbol index" a normal ELF would carry is therefore
//     split into the two segment fields.

#ifndef GAMEPORT_PSP_ELF_H
#define GAMEPORT_PSP_ELF_H

#include <string>
#include <vector>

#include "psp/types.h"

namespace gameport {
namespace psp {

// ELF constants used by the loader.
constexpr u32 kSectionNull = 0;
constexpr u32 kSectionProgram = 1;
constexpr u32 kSectionSymtab = 2;
constexpr u32 kSectionStrtab = 3;
constexpr u32 kSectionNobits = 8;
constexpr u32 kSectionMipsReginfo = 0x70000000;
constexpr u32 kSectionMipsRel = 0x700000A0;

constexpr u32 kSegmentLoad = 1;

constexpr u16 kTypeExec = 2;
constexpr u16 kTypeSce = 0xFFA0;

// Relocation types.
constexpr u32 kRMipsNone = 0;
constexpr u32 kRMips16 = 1;
constexpr u32 kRMips32 = 2;
constexpr u32 kRMips26 = 4;
constexpr u32 kRMipsHi16 = 5;
constexpr u32 kRMipsLo16 = 6;
constexpr u32 kRMipsGpRel16 = 7;

struct ElfSection {
    u32 nameOffset = 0;
    u32 type = 0;
    u32 flags = 0;
    u32 address = 0;
    u32 offset = 0;
    u32 size = 0;
    u32 link = 0;
    u32 info = 0;
    u32 addralign = 0;
    u32 entrySize = 0;
    std::string name;
};

struct ElfSegment {
    u32 type = 0;
    u32 offset = 0;
    u32 vaddr = 0;
    u32 paddr = 0;
    u32 filesz = 0;
    u32 memsz = 0;
    u32 flags = 0;
    u32 align = 0;
};

struct ElfRelocation {
    u32 offset = 0;       // offset within `targetSegment`
    u32 type = 0;         // relocation type
    u32 targetSegment = 0; // segment holding the location to patch
    u32 sourceSegment = 0; // segment the target address is relative to
};

class ElfFile {
  public:
    // Parses the header, program headers and section headers. Returns false
    // and fills `error` when the image is not a usable ELF32 module.
    bool parse(const u8 *data, size_t size, std::string *error);

    u16 type() const { return type_; }
    u32 flags() const { return flags_; }
    u32 entry() const { return entry_; }
    const std::vector<ElfSegment> &segments() const { return segments_; }
    const std::vector<ElfSection> &sections() const { return sections_; }
    const std::vector<ElfRelocation> &relocations() const { return relocations_; }

    // Returns the relocation sections in the order they appear in the file,
    // which is the order the HI16/LO16 pairing depends on.
    const std::vector<std::pair<u32, u32>> &relocationGroups() const {
        return relocationGroups_;
    }

    // Looks up a section by name; returns nullptr when absent.
    const ElfSection *findSection(const std::string &name) const;

    // The relocation entries that apply to `sectionIndex`, in file order.
    std::vector<ElfRelocation> relocationsFor(u32 sectionIndex) const;

  private:
    u16 type_ = 0;
    u16 machine_ = 0;
    u32 flags_ = 0;
    u32 entry_ = 0;
    std::vector<ElfSegment> segments_;
    std::vector<ElfSection> sections_;
    std::vector<ElfRelocation> relocations_;
    // (first relocation index, count) per relocation section.
    std::vector<std::pair<u32, u32>> relocationGroups_;
};

} // namespace psp
} // namespace gameport

#endif // GAMEPORT_PSP_ELF_H
