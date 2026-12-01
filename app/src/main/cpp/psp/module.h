// module.h - loads a PSP module (ET_SCE / ET_EXEC ELF) into the emulated
// address space.
//
// A PSP module is a fully linked ELF with no symbol table. Everything the
// loader needs is in the program headers, the section table and the module
// info structure:
//
//   * The loadable segments are copied to `baseAddress + p_vaddr`.
//   * Relocations are applied with the PSP's own convention, where the
//     relocation entry names the segment of the location to patch and the
//     segment the target is relative to (see elf.h).
//   * The module info names the import table, whose records point at the
//     NID array and the import stubs of every library the module uses.

#ifndef GAMEPORT_PSP_MODULE_H
#define GAMEPORT_PSP_MODULE_H

#include <string>
#include <vector>

#include "psp/elf.h"
#include "psp/memory.h"
#include "psp/types.h"

namespace gameport {
namespace psp {

// The PSP SDK's PspModuleInfo structure.
struct ModuleInfo {
    u16 attributes = 0;
    u16 version = 0;
    std::string name;
    u32 gp = 0;
    u32 libent = 0;
    u32 libentEnd = 0;
    u32 libstub = 0;
    u32 libstubEnd = 0;
    u32 infoAddress = 0; // runtime address of the structure itself

    bool isKernel() const { return (attributes & 0x1000) != 0; }
    bool isVsh() const { return (attributes & 0x0800) != 0; }
    std::string mode() const {
        if (isKernel()) {
            return "kernel";
        }
        return isVsh() ? "vsh" : "user";
    }
};

// The PSP SDK's SceLibStubEntry: one record per imported library.
struct ImportLibrary {
    std::string name;
    u16 version = 0;
    u16 flags = 0;
    u32 numVars = 0;
    u32 numFuncs = 0;
    u32 nidAddress = 0;   // runtime address of the NID array
    u32 stubAddress = 0;  // runtime address of the first import stub
    u32 recordAddress = 0; // runtime address of the record itself
    std::vector<u32> nids;
};

struct LoadedModule {
    u32 baseAddress = 0;
    u32 entryPoint = 0;
    ModuleInfo info;
    std::vector<ImportLibrary> imports;
    u32 relocationCount = 0;
    u32 appliedRelocations = 0;
    u32 importStubCount = 0;

    // Every imported symbol in one flat list, in the order the import table
    // presents them. The index into these lists is the index the module
    // loader uses when it turns a stub into a syscall trap.
    std::vector<u32> importStubs;
    std::vector<u32> importNids;

    u32 totalImportedSymbols() const {
        u32 total = 0;
        for (const ImportLibrary &library : imports) {
            total += library.numFuncs;
        }
        return total;
    }
};

// The base address the PSP firmware uses for a user mode executable.
constexpr u32 kUserModuleBase = 0x08804000;
// The base address for a kernel mode module.
constexpr u32 kKernelModuleBase = 0x08000000;

class ModuleLoader {
  public:
    // Loads `data` (the whole module image) at `baseAddress`.
    //
    // When `baseAddress` is zero the base is chosen from the module's
    // attributes: user modules go to 0x08804000, kernel modules to
    // 0x08000000.
    bool load(Memory &memory, const u8 *data, size_t size, u32 baseAddress,
              LoadedModule *out, std::string *error);

  private:
    bool loadSegments(Memory &memory, const ElfFile &elf, u32 baseAddress,
                      std::string *error);
    bool applyRelocations(Memory &memory, const ElfFile &elf, u32 baseAddress,
                          u32 *applied, std::string *error);
    bool readModuleInfo(Memory &memory, const ElfFile &elf, u32 baseAddress,
                        ModuleInfo *out, std::string *error);
    bool readImportTable(Memory &memory, const ElfFile &elf, u32 baseAddress,
                         const ModuleInfo &info, std::vector<ImportLibrary> *out,
                         std::string *error);
};

// Replaces the import stubs of a loaded module with a syscall trap, so that
// the CPU core can hand the call to the host.
//
// The trap is the `syscall` instruction with the import index in its code
// field; the index is offset by kHleSyscallBase so that it cannot be
// confused with a real syscall.
//
// Returns the number of stubs that were patched.
u32 patchImportStubs(Memory &memory, const LoadedModule &module);

} // namespace psp
} // namespace gameport

#endif // GAMEPORT_PSP_MODULE_H
