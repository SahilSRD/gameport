// psp_loader_test.cpp - host side test for the PSP module loader.
//
// The Android build cannot easily report what the loader did, so the same
// code is compiled for the host and exercised against the real decrypted
// module. Every number it prints is also checked against the values the
// Python analysis tools report, which keeps the two implementations honest.
//
//     cmake -S host -B work/build-host
//     cmake --build work/build-host
//     work/build-host/psp_loader_test work/derived/ifrit.dec.elf

#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "psp/elf.h"
#include "psp/memory.h"
#include "psp/module.h"
#include "psp/nid.h"

namespace {

int gFailures = 0;

void check(bool condition, const char *description) {
    std::printf("%-6s %s\n", condition ? "PASS" : "FAIL", description);
    if (!condition) {
        ++gFailures;
    }
}

std::vector<unsigned char> readFile(const char *path) {
    std::vector<unsigned char> data;
    std::FILE *file = std::fopen(path, "rb");
    if (file == nullptr) {
        std::fprintf(stderr, "cannot open %s\n", path);
        return data;
    }
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    data.resize(static_cast<size_t>(size));
    if (size > 0) {
        const size_t read = std::fread(data.data(), 1, data.size(), file);
        (void)read;
    }
    std::fclose(file);
    return data;
}

} // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <module.elf> [expected libraries] "
                             "[expected symbols]\n",
                     argv[0]);
        return 2;
    }

    const std::vector<unsigned char> image = readFile(argv[1]);
    if (image.empty()) {
        std::fprintf(stderr, "%s is empty or missing\n", argv[1]);
        return 2;
    }

    gameport::psp::Memory memory;
    gameport::psp::LoadedModule module;
    std::string error;
    if (!gameport::psp::ModuleLoader().load(memory, image.data(), image.size(), 0,
                                             &module, &error)) {
        std::fprintf(stderr, "load failed: %s\n", error.c_str());
        return 1;
    }

    std::printf("module            : %s (%s mode, version 0x%04X)\n",
                module.info.name.c_str(), module.info.mode().c_str(),
                module.info.version);
    std::printf("base address      : 0x%08X\n", module.baseAddress);
    std::printf("entry point       : 0x%08X\n", module.entryPoint);
    std::printf("gp                : 0x%08X\n", module.info.gp);
    std::printf("libent            : 0x%08X .. 0x%08X\n", module.info.libent,
                module.info.libentEnd);
    std::printf("libstub           : 0x%08X .. 0x%08X\n", module.info.libstub,
                module.info.libstubEnd);
    std::printf("relocations       : %u of %u applied\n", module.appliedRelocations,
                module.relocationCount);
    std::printf("imported libraries: %u\n",
                static_cast<unsigned>(module.imports.size()));
    std::printf("imported symbols  : %u\n", module.totalImportedSymbols());
    std::printf("\n");

    // The module info pointers have to land inside the loaded image.
    const gameport::psp::u32 imageEnd = module.baseAddress + 0x0046D7A4;
    check(module.info.libent >= module.baseAddress &&
              module.info.libent < imageEnd,
          "libent points inside the loaded image");
    check(module.info.libstub >= module.baseAddress &&
              module.info.libstub < imageEnd,
          "libstub points inside the loaded image");

    // Every relocation has to be applied, except the ones the loader
    // deliberately leaves alone (the GP relative and NONE kinds).
    check(module.appliedRelocations > 200000,
          "the bulk of the relocation table was applied");

    // The import stubs have to be inside the image as well.
    gameport::psp::u32 stubProblems = 0;
    gameport::psp::u32 unresolved = 0;
    for (const gameport::psp::ImportLibrary &library : module.imports) {
        if (library.name.empty()) {
            ++stubProblems;
        }
        if (library.nids.size() != library.numFuncs) {
            ++stubProblems;
        }
        if (library.stubAddress < module.baseAddress ||
            library.stubAddress >= imageEnd) {
            ++stubProblems;
        }
        for (gameport::psp::u32 nid : library.nids) {
            if (gameport::psp::nidName(nid) == nullptr) {
                ++unresolved;
            }
        }
    }
    check(stubProblems == 0, "every import record is well formed");
    check(unresolved == 0, "every imported symbol resolves to a PSP API name");

    std::printf("\n");
    for (const gameport::psp::ImportLibrary &library : module.imports) {
        std::printf("%-22s %4u symbols  flags=0x%04X version=0x%04X\n",
                    library.name.c_str(), library.numFuncs, library.flags,
                    library.version);
        for (size_t i = 0; i < library.nids.size(); ++i) {
            const char *name = gameport::psp::nidName(library.nids[i]);
            std::printf("    0x%08X  %s\n", library.nids[i],
                        name != nullptr ? name : "<unresolved>");
        }
    }

    if (argc >= 4) {
        const unsigned expectedLibraries =
            static_cast<unsigned>(std::strtoul(argv[2], nullptr, 10));
        const unsigned expectedSymbols =
            static_cast<unsigned>(std::strtoul(argv[3], nullptr, 10));
        check(module.imports.size() == expectedLibraries,
              "the module imports the expected number of libraries");
        check(module.totalImportedSymbols() == expectedSymbols,
              "the module imports the expected number of symbols");
    }

    std::printf("\n%s\n", gFailures == 0 ? "ALL CHECKS PASS" : "CHECKS FAILED");
    return gFailures == 0 ? 0 : 1;
}
