// regression_tests.cpp - asset-free host regression tests for gameport fixes.
//
// Exercises GE rendering/readback/texture/pixel-format fixes, fractional
// virtual clock accumulation, kWaiting scheduler timeouts and wakeups, and
// HLE API correctness without requiring proprietary game files.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "core/game_runtime.h"
#include "psp/cpu.h"
#include "psp/ge.h"
#include "psp/hle.h"
#include "psp/memory.h"

namespace {

using gameport::core::GameRuntime;
using gameport::psp::Cpu;
using gameport::psp::GeContext;
using gameport::psp::HleContext;
using gameport::psp::HleEventFlag;
using gameport::psp::HlePlatform;
using gameport::psp::HleRegistry;
using gameport::psp::HleSemaphore;
using gameport::psp::HleThread;
using gameport::psp::IoDirent;
using gameport::psp::IoStat;
using gameport::psp::Memory;
using gameport::psp::kGeFormat4444;
using gameport::psp::kGeFormat5551;
using gameport::psp::kGeFormat565;
using gameport::psp::kGeFormat8888;
using gameport::psp::kGeFormatClut4;
using gameport::psp::kPspErrorInvalidHandle;
using gameport::psp::kPspErrorNotFound;
using gameport::psp::kPspErrorWaitTimeout;
using gameport::psp::kPspOk;
using gameport::psp::kRegA0;
using gameport::psp::kRegA1;
using gameport::psp::kRegA2;
using gameport::psp::kRegV0;
using gameport::psp::s32;
using gameport::psp::s64;
using gameport::psp::u16;
using gameport::psp::u32;
using gameport::psp::u64;
using gameport::psp::u8;

int gFailures = 0;

void check(bool condition, const char *message, int line) {
    if (!condition) {
        std::fprintf(stderr, "FAIL [line %d]: %s\n", line, message);
        ++gFailures;
    }
}

#define CHECK(cond, msg) check((cond), (msg), __LINE__)

inline u32 cmd(u8 op, u32 data) {
    return (static_cast<u32>(op) << 24) | (data & 0x00FFFFFFu);
}

inline u32 f24(float value) {
    u32 bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return (bits >> 8) & 0x00FFFFFFu;
}

void writeList(Memory &memory, u32 address, const std::vector<u32> &words) {
    for (size_t i = 0; i < words.size(); ++i) {
        memory.write32(address + static_cast<u32>(i * 4), words[i]);
    }
}

// Minimal HlePlatform stub for GameRuntime clock tests.
class NullPlatform : public HlePlatform {
  public:
    void log(const std::string &) override {}
    int open(const std::string &, u32, u32) override { return -1; }
    int close(int) override { return 0; }
    s32 read(int, void *, u32) override { return 0; }
    s32 write(int, const void *, u32) override { return 0; }
    s32 seek(int, s64, u32) override { return 0; }
    int stat(const std::string &, IoStat *) override { return -1; }
    int mkdir(const std::string &) override { return -1; }
    int rmdir(const std::string &) override { return -1; }
    int remove(const std::string &) override { return -1; }
    int rename(const std::string &, const std::string &) override { return -1; }
    int dopen(const std::string &) override { return -1; }
    int dread(int, IoDirent *) override { return -1; }
    int dclose(int) override { return 0; }
    s64 time() override { return 0; }
    u32 ticks() override { return 0; }
    bool fileInfo(int, u32 *, u64 *) override { return false; }
};

void writeLE16(std::vector<u8> &buf, size_t off, u16 v) {
    buf[off + 0] = static_cast<u8>(v & 0xFF);
    buf[off + 1] = static_cast<u8>((v >> 8) & 0xFF);
}

void writeLE32(std::vector<u8> &buf, size_t off, u32 v) {
    buf[off + 0] = static_cast<u8>(v & 0xFF);
    buf[off + 1] = static_cast<u8>((v >> 8) & 0xFF);
    buf[off + 2] = static_cast<u8>((v >> 16) & 0xFF);
    buf[off + 3] = static_cast<u8>((v >> 24) & 0xFF);
}

// Builds a minimal PSP-compatible ET_EXEC MIPS32 ELF containing an infinite jump loop.
std::vector<u8> makeSpinElf() {
    constexpr u32 kBase = 0x08804000u; // ModuleLoader::kUserModuleBase
    constexpr u32 kCodeOffset = 0x100u;
    constexpr u32 kInfoOffset = 0x120u;
    constexpr u32 kShstrOffset = 0x160u;
    constexpr u32 kShdrOffset = 0x1A0u;
    const char shstr[] = "\0.rodata.sceModuleInfo\0.shstrtab\0";
    std::vector<u8> elf(kShdrOffset + 3 * 40, 0);

    // ELF header
    elf[0] = 0x7F;
    elf[1] = 'E';
    elf[2] = 'L';
    elf[3] = 'F';
    elf[4] = 1; // ELFCLASS32
    elf[5] = 1; // ELFDATA2LSB
    elf[6] = 1; // EV_CURRENT
    writeLE16(elf, 16, 2);           // ET_EXEC
    writeLE16(elf, 18, 8);           // EM_MIPS
    writeLE32(elf, 20, 1);           // EV_CURRENT
    writeLE32(elf, 24, 0);           // e_entry (module-relative)
    writeLE32(elf, 28, 52);          // e_phoff
    writeLE32(elf, 32, kShdrOffset); // e_shoff
    writeLE16(elf, 40, 52);          // e_ehsize
    writeLE16(elf, 42, 32);          // e_phentsize
    writeLE16(elf, 44, 1);           // e_phnum
    writeLE16(elf, 46, 40);          // e_shentsize
    writeLE16(elf, 48, 3);           // e_shnum
    writeLE16(elf, 50, 2);           // e_shstrndx

    // Program header (PT_LOAD) covering code + module info.
    writeLE32(elf, 52 + 0, 1);           // p_type = PT_LOAD
    writeLE32(elf, 52 + 4, kCodeOffset); // p_offset
    writeLE32(elf, 52 + 8, 0);           // p_vaddr (module-relative)
    writeLE32(elf, 52 + 12, kInfoOffset - kCodeOffset); // p_paddr
    writeLE32(elf, 52 + 16, 0x60);       // p_filesz
    writeLE32(elf, 52 + 20, 0x60);       // p_memsz
    writeLE32(elf, 52 + 24, 5);          // PF_R | PF_X
    writeLE32(elf, 52 + 28, 16);         // p_align

    // Code at kBase: nop; j kBase; nop
    writeLE32(elf, kCodeOffset + 0, 0x00000000u);
    writeLE32(elf, kCodeOffset + 4, 0x08000000u | ((kBase >> 2) & 0x03FFFFFFu));
    writeLE32(elf, kCodeOffset + 8, 0x00000000u);

    // SceModuleInfo (attributes=0, version=0x0100, name="testmod", empty libent/libstub)
    writeLE16(elf, kInfoOffset + 0, 0x0000);
    writeLE16(elf, kInfoOffset + 2, 0x0100);
    std::memcpy(elf.data() + kInfoOffset + 4, "testmod", 7);

    // .shstrtab bytes
    std::memcpy(elf.data() + kShstrOffset, shstr, sizeof(shstr));

    // Section 1: .rodata.sceModuleInfo
    const u32 sh1 = kShdrOffset + 40;
    writeLE32(elf, sh1 + 0, 1);                         // sh_name
    writeLE32(elf, sh1 + 4, 1);                         // SHT_PROGBITS
    writeLE32(elf, sh1 + 8, 2);                         // SHF_ALLOC
    writeLE32(elf, sh1 + 12, kInfoOffset - kCodeOffset);// sh_addr
    writeLE32(elf, sh1 + 16, kInfoOffset);              // sh_offset
    writeLE32(elf, sh1 + 20, 52);                       // sh_size

    // Section 2: .shstrtab
    const u32 sh2 = kShdrOffset + 80;
    writeLE32(elf, sh2 + 0, 23);           // sh_name
    writeLE32(elf, sh2 + 4, 3);            // SHT_STRTAB
    writeLE32(elf, sh2 + 16, kShstrOffset);// sh_offset
    writeLE32(elf, sh2 + 20, sizeof(shstr));

    return elf;
}

void testThroughModeTrianglesAndClearReset() {
    Memory memory;
    GeContext ge(memory);
    ge.setDisplaySize(64, 64);
    ge.setDisplayFramebuffer(Memory::kVramBase, 64, kGeFormat8888);

    // Through-mode triangle: color ABGR8888 (bit 2..4 = 7), position s16 (bit 7..8 = 2), through (bit 23).
    const u32 vtype = (7u << 2) | (2u << 7) | (1u << 23);
    const u32 vaddr = 0x08810000u;
    // 3 vertices: color (u32 ABGR), x(s16), y(s16), z(s16), pad(s16) => 12 bytes/vertex.
    auto putVert = [&](u32 idx, u32 abgr, s32 x, s32 y, s32 z) {
        const u32 base = vaddr + idx * 12;
        memory.write32(base + 0, abgr);
        memory.write16(base + 4, static_cast<u16>(static_cast<int16_t>(x)));
        memory.write16(base + 6, static_cast<u16>(static_cast<int16_t>(y)));
        memory.write16(base + 8, static_cast<u16>(static_cast<int16_t>(z)));
        memory.write16(base + 10, 0);
    };
    putVert(0, 0xFF0000FFu, 2, 2, 0);   // red
    putVert(1, 0xFF0000FFu, 30, 2, 0);
    putVert(2, 0xFF0000FFu, 2, 30, 0);

    // Clear rectangle vertices (2 verts) covering whole 64x64 with black.
    const u32 clearAddr = 0x08810100u;
    memory.write32(clearAddr + 0, 0xFF000000u);
    memory.write16(clearAddr + 4, 0);
    memory.write16(clearAddr + 6, 0);
    memory.write16(clearAddr + 8, 0);
    memory.write16(clearAddr + 10, 0);
    memory.write32(clearAddr + 12, 0xFF000000u);
    memory.write16(clearAddr + 16, 64);
    memory.write16(clearAddr + 18, 64);
    memory.write16(clearAddr + 20, 0);
    memory.write16(clearAddr + 22, 0);

    const u32 listAddr = 0x08810200u;
    writeList(memory, listAddr, {
        cmd(0x9C, 0),                        // FRAMEBUFPTR = VRAM + 0
        cmd(0x9D, 64),                       // FRAMEBUFWIDTH = 64
        cmd(0xD2, kGeFormat8888),            // PIXELFORMAT = 8888
        cmd(0xD4, 0),                        // SCISSOR1 (0,0)
        cmd(0xD5, (63u << 10) | 63u),        // SCISSOR2 (63,63)
        cmd(0xD3, 0x000000),                 // CLEARMODE off
        cmd(0x12, vtype),                    // VERTEXTYPE through
        cmd(0x10, 0x080000),                 // BASE 0x08000000
        cmd(0x01, vaddr & 0x00FFFFFFu),      // VADDR
        cmd(0x04, (3u << 16) | 3u),          // PRIM triangles, 3 verts
        cmd(0x0F, 0),
        cmd(0x0C, 0),
    });
    ge.runList(listAddr);

    std::vector<u8> pixels;
    ge.readDisplayFramebuffer(&pixels);
    const size_t sampleOff = (5 * 64 + 5) * 4;
    CHECK(pixels.size() == 64 * 64 * 4, "framebuffer size matches 64x64 RGBA");
    CHECK(pixels[sampleOff + 0] == 255 && pixels[sampleOff + 1] == 0 &&
              pixels[sampleOff + 2] == 0,
          "through-mode red triangle actually rasterizes");
    CHECK(ge.normalDrawnSinceLastClear_, "normal draw latched flag");

    // Trailing clear within the same frame is skipped.
    const u32 clearListAddr = 0x08810300u;
    writeList(memory, clearListAddr, {
        cmd(0xD3, 0x000301),                 // CLEARMODE rgb+alpha on
        cmd(0x12, vtype),
        cmd(0x10, 0x080000),
        cmd(0x01, clearAddr & 0x00FFFFFFu),
        cmd(0x04, (6u << 16) | 2u),          // PRIM rectangles, 2 verts
        cmd(0xD3, 0),
        cmd(0x0C, 0),
    });
    ge.runList(clearListAddr);
    ge.readDisplayFramebuffer(&pixels);
    CHECK(pixels[sampleOff + 0] == 255, "trailing clear in same frame is skipped");

    // New frame boundary resets normalDrawnSinceLastClear_, so clear runs again.
    ge.setDisplayFramebuffer(Memory::kVramBase, 64, kGeFormat8888);
    CHECK(!ge.normalDrawnSinceLastClear_, "setDisplayFramebuffer resets clear latch");
    ge.runList(clearListAddr);
    ge.readDisplayFramebuffer(&pixels);
    CHECK(pixels[sampleOff + 0] == 0 && pixels[sampleOff + 1] == 0 &&
              pixels[sampleOff + 2] == 0,
          "clear runs on next frame after setDisplayFramebuffer");
}

void testPixelFormatsAndDualBufferReadback() {
    Memory memory;
    GeContext ge(memory);
    ge.setDisplaySize(4, 1);

    // 1. BGR565: R=[4:0], G=[10:5], B=[15:11]
    memory.write16(Memory::kVramBase + 0, 0x001Fu); // R=255
    memory.write16(Memory::kVramBase + 2, 0x07E0u); // G=255
    memory.write16(Memory::kVramBase + 4, 0xF800u); // B=255
    memory.write16(Memory::kVramBase + 6, 0x0000u); // black
    ge.setDisplayFramebuffer(Memory::kVramBase, 4, kGeFormat565);
    std::vector<u8> out;
    ge.readDisplayFramebuffer(&out);
    CHECK(out[0] == 255 && out[1] == 0 && out[2] == 0, "BGR565 red channel");
    CHECK(out[4] == 0 && out[5] == 255 && out[6] == 0, "BGR565 green channel");
    CHECK(out[8] == 0 && out[9] == 0 && out[10] == 255, "BGR565 blue channel");

    // 2. ABGR1555: R=[4:0], G=[9:5], B=[14:10], A=[15]
    memory.write16(Memory::kVramBase + 0, 0x801Fu);
    memory.write16(Memory::kVramBase + 2, 0x83E0u);
    memory.write16(Memory::kVramBase + 4, 0x7C00u); // alpha 0, blue 255
    ge.setDisplayFramebuffer(Memory::kVramBase, 4, kGeFormat5551);
    ge.readDisplayFramebuffer(&out);
    CHECK(out[0] == 255 && out[3] == 255, "ABGR1555 red + alpha=1");
    CHECK(out[5] == 255 && out[7] == 255, "ABGR1555 green + alpha=1");
    CHECK(out[10] == 255 && out[11] == 0, "ABGR1555 blue + alpha=0");

    // 3. ABGR4444: R=[3:0], G=[7:4], B=[11:8], A=[15:12]
    memory.write16(Memory::kVramBase + 0, 0xF00Fu);
    memory.write16(Memory::kVramBase + 2, 0x80F0u);
    memory.write16(Memory::kVramBase + 4, 0xFF00u);
    ge.setDisplayFramebuffer(Memory::kVramBase, 4, kGeFormat4444);
    ge.readDisplayFramebuffer(&out);
    CHECK(out[0] == 255 && out[3] == 255, "ABGR4444 red");
    CHECK(out[5] == 255 && out[7] == 8 * 17, "ABGR4444 green + alpha");
    CHECK(out[10] == 255 && out[11] == 255, "ABGR4444 blue");

    // 4. Dual-buffer readback prefers displayFramebuffer_ and reports both counts.
    const u32 dispAddr = Memory::kVramBase + 0x1000u;
    const u32 renderAddr = Memory::kVramBase + 0x2000u;
    memory.fill(dispAddr, 0, 16);
    memory.fill(renderAddr, 0, 16);
    memory.write32(dispAddr + 0, 0xFF00FF00u);   // 1 green pixel in display
    memory.write32(renderAddr + 0, 0xFF0000FFu); // 2 red pixels in render
    memory.write32(renderAddr + 4, 0xFF0000FFu);

    const u32 listAddr = 0x08811000u;
    writeList(memory, listAddr, {
        cmd(0x9C, 0x2000u),
        cmd(0x9D, 4),
        cmd(0xD2, kGeFormat8888),
        cmd(0x0C, 0),
    });
    ge.runList(listAddr);
    ge.setDisplayFramebuffer(dispAddr, 4, kGeFormat8888);
    ge.readDisplayFramebuffer(&out);
    CHECK(ge.lastReadSource() == 1, "readback prefers display framebuffer");
    CHECK(out[0] == 0 && out[1] == 255 && out[2] == 0, "readback returns display pixel");
    CHECK(ge.lastDisplayNonBlackPixels() == 1, "display non-black pixel count == 1");
    CHECK(ge.lastRenderNonBlackPixels() == 2, "render non-black pixel count == 2");

    // 5. No framebuffer set => empty output instead of silent black frame.
    GeContext emptyGe(memory);
    emptyGe.readDisplayFramebuffer(&out);
    CHECK(out.empty(), "missing framebuffer yields empty output");
    CHECK(emptyGe.lastReadSource() == 0, "missing framebuffer reports source 0");
}

void testTextureSampling8888Clut4AndWrap() {
    Memory memory;
    GeContext ge(memory);
    ge.setDisplaySize(16, 16);
    ge.setDisplayFramebuffer(Memory::kVramBase, 16, kGeFormat8888);

    // 4x1 ABGR8888 texture: red, green, blue, white.
    const u32 tex8888 = 0x08820000u;
    memory.write32(tex8888 + 0, 0xFF0000FFu);  // (0,0) red
    memory.write32(tex8888 + 4, 0xFF00FF00u);  // (1,0) green
    memory.write32(tex8888 + 8, 0xFFFF0000u);  // (2,0) blue
    memory.write32(tex8888 + 12, 0xFFFFFFFFu); // (3,0) white

    // Through-mode textured rectangle helper (tex float32, pos s16, through).
    const u32 vtype = (3u << 0) | (2u << 7) | (1u << 23);
    const u32 vaddr = 0x08820100u;
    auto drawRectUv = [&](float u0, float u1, u32 texAddr, u32 format, u32 wrapMode) {
        // Struct layout for tex=float32(3), pos=s16(2): u(4), v(4), x(2), y(2), z(2), pad(2) = 16 bytes
        auto put = [&](u32 idx, float u, float v, s32 x, s32 y) {
            const u32 base = vaddr + idx * 16;
            u32 ub = 0, vb = 0;
            std::memcpy(&ub, &u, 4);
            std::memcpy(&vb, &v, 4);
            memory.write32(base + 0, ub);
            memory.write32(base + 4, vb);
            memory.write16(base + 8, static_cast<u16>(static_cast<int16_t>(x)));
            memory.write16(base + 10, static_cast<u16>(static_cast<int16_t>(y)));
            memory.write16(base + 12, 0);
            memory.write16(base + 14, 0);
        };
        put(0, u0, 0.0f, 0, 0);
        put(1, u1, 1.0f, 4, 4);
        const u32 listAddr = 0x08820200u;
        writeList(memory, listAddr, {
            cmd(0x9C, 0),
            cmd(0x9D, 16),
            cmd(0xD2, kGeFormat8888),
            cmd(0xD4, 0),
            cmd(0xD5, (15u << 10) | 15u),
            cmd(0xD3, 0),
            cmd(0x55, 0xFFFFFFu), // material ambient white
            cmd(0x58, 0xFFu),     // material alpha 255
            cmd(0x1E, 1),         // texture enable
            cmd(0xC3, format),
            cmd(0xC6, 0),         // nearest filter
            cmd(0xC7, wrapMode),  // wrap mode (0=repeat, 0x101=clamp)
            cmd(0xA0, texAddr & 0x00FFFFFFu),
            cmd(0xA8, ((texAddr >> 8) & 0x0F0000u) | 16u),
            cmd(0xB8, (0u << 8) | 2u), // height=2^0=1, width=2^2=4
            cmd(0x12, vtype),
            cmd(0x10, 0x080000),
            cmd(0x01, vaddr & 0x00FFFFFFu),
            cmd(0x04, (6u << 16) | 2u),
            cmd(0x0C, 0),
        });
        ge.runList(listAddr);
    };

    // Sample texel (1,0) via u in [0.25, 0.50] => green (tests 8888 stride = 4).
    std::vector<u8> out;
    drawRectUv(0.3f, 0.35f, tex8888, kGeFormat8888, 0);
    ge.readDisplayFramebuffer(&out);
    CHECK(out[(1 * 16 + 1) * 4 + 0] == 0 && out[(1 * 16 + 1) * 4 + 1] == 255 &&
              out[(1 * 16 + 1) * 4 + 2] == 0,
          "8888 texture samples texel (1,0) at byte offset 4");

    // Repeat wrap: u in [1.3, 1.35] wraps to [0.3, 0.35] => green.
    drawRectUv(1.3f, 1.35f, tex8888, kGeFormat8888, 0);
    ge.readDisplayFramebuffer(&out);
    CHECK(out[(1 * 16 + 1) * 4 + 1] == 255 && out[(1 * 16 + 1) * 4 + 0] == 0,
          "repeat wrap maps u=1.3 to texel (1,0)");

    // Clamp wrap: u in [1.5, 1.6] clamps to texel (3,0) => white.
    drawRectUv(1.5f, 1.6f, tex8888, kGeFormat8888, 0x0101u);
    ge.readDisplayFramebuffer(&out);
    CHECK(out[(1 * 16 + 1) * 4 + 0] == 255 && out[(1 * 16 + 1) * 4 + 1] == 255 &&
              out[(1 * 16 + 1) * 4 + 2] == 255,
          "clamp wrap maps u=1.5 to rightmost texel");

    // CLUT4 odd-x nibble test: byte 0 = 0x21 (even=1 green, odd=2 blue), byte 1 = 0x00.
    const u32 texClut4 = 0x08820400u;
    const u32 clutAddr = 0x08820500u;
    memory.write8(texClut4 + 0, 0x21u);
    memory.write8(texClut4 + 1, 0x00u);
    memory.write32(clutAddr + 0, 0xFF000000u); // 0: black
    memory.write32(clutAddr + 4, 0xFF00FF00u); // 1: green
    memory.write32(clutAddr + 8, 0xFFFF0000u); // 2: blue

    const u32 clutList = 0x08820600u;
    writeList(memory, clutList, {
        cmd(0xC5, 3), // CLUT format ABGR8888
        cmd(0xB0, clutAddr & 0x00FFFFFFu),
        cmd(0xB1, (clutAddr >> 8) & 0x0F0000u),
        cmd(0x0C, 0),
    });
    ge.runList(clutList);
    // u=0.35 on width=4 lands on x=1 (odd nibble => index 2 => blue).
    drawRectUv(0.30f, 0.35f, texClut4, kGeFormatClut4, 0);
    ge.readDisplayFramebuffer(&out);
    CHECK(out[(1 * 16 + 1) * 4 + 0] == 0 && out[(1 * 16 + 1) * 4 + 1] == 0 &&
              out[(1 * 16 + 1) * 4 + 2] == 255,
          "CLUT4 odd-x reads high nibble of byte 0 (blue)");
}

void testZeroStrideAndStalledListCount() {
    Memory memory;
    GeContext ge(memory);
    ge.setDisplaySize(16, 16);
    ge.setDisplayFramebuffer(Memory::kVramBase, 16, kGeFormat8888);

    // Zero stride must not divide by zero.
    const u32 vaddr = 0x08830000u;
    memory.write32(vaddr + 0, 0xFFFFFFFFu);
    memory.write16(vaddr + 4, 1);
    memory.write16(vaddr + 6, 1);
    memory.write16(vaddr + 8, 0);
    memory.write16(vaddr + 10, 0);
    const u32 vtype = (7u << 2) | (2u << 7) | (1u << 23);
    const u32 listAddr = 0x08830100u;
    writeList(memory, listAddr, {
        cmd(0x9C, 0),
        cmd(0x9D, 0), // stride = 0
        cmd(0x12, vtype),
        cmd(0x10, 0x080000),
        cmd(0x01, vaddr & 0x00FFFFFFu),
        cmd(0x04, (0u << 16) | 1u), // PRIM points, 1 vert
        cmd(0x0C, 0),
    });
    ge.runList(listAddr);
    CHECK(ge.drawCount() == 1, "zero-stride draw returns safely without crashing");

    // Stalled list counter.
    const u32 stallList = 0x08830200u;
    writeList(memory, stallList, {
        cmd(0x00, 0), // NOP at stallList + 0
        cmd(0x0C, 0), // END at stallList + 4
    });
    const int id = ge.enqueueList(stallList, stallList + 4, 0, 0);
    CHECK(ge.stalledListCount() == 1, "list stopped at stall address increments stalledListCount");
    ge.updateStall(id, 0);
    CHECK(ge.stalledListCount() == 0, "completing stalled list clears stalledListCount");
}

void testFractionalClockAccumulator() {
    NullPlatform platform;
    GameRuntime runtime;
    std::vector<u8> elf = makeSpinElf();
    CHECK(runtime.initialize(&platform, elf), "GameRuntime loads synthetic spin ELF");
    CHECK(runtime.clockMs() == 0, "initial virtual clock is 0");

    // Android starts guestBudget_ at 250000 (< 333000): previously truncated to 0 forever.
    runtime.runSlice(250000);
    CHECK(runtime.clockMs() == 0, "250k executed instructions leaves clock at 0 ms");
    runtime.runSlice(100000); // total = 350k => +1 ms, remainder 17k
    CHECK(runtime.clockMs() == 1, "350k cumulative instructions advances clock to 1 ms");
    runtime.runSlice(320000); // total = 337k => +1 ms, remainder 4k
    CHECK(runtime.clockMs() == 2, "670k cumulative instructions advances clock to 2 ms");
}

void testSchedulerAndHleFixes() {
    Memory memory;
    Cpu cpu(memory);
    HleRegistry registry;
    HleContext ctx;
    ctx.memory = &memory;
    ctx.cpu = &cpu;

    auto t1 = std::make_unique<HleThread>();
    t1->id = 1;
    t1->priority = 0x20;
    t1->state = HleThread::kRunnable;
    t1->hasState = true;
    auto t2 = std::make_unique<HleThread>();
    t2->id = 2;
    t2->priority = 0x20;
    t2->state = HleThread::kRunnable;
    t2->hasState = true;
    HleThread *p1 = t1.get();
    HleThread *p2 = t2.get();
    ctx.threads.push_back(std::move(t1));
    ctx.threads.push_back(std::move(t2));
    ctx.currentThread = p1;

    // 1. apiGetModuleIdByAddress returns 0x1000 inside module range and NotFound outside.
    auto getModByAddr = registry.find("sceKernelGetModuleIdByAddress");
    CHECK(getModByAddr != nullptr, "sceKernelGetModuleIdByAddress registered");
    cpu.setReg(kRegA0, 0x08805000u);
    getModByAddr(cpu, ctx);
    CHECK(cpu.reg(kRegV0) == 0x1000u, "GetModuleIdByAddress returns 0x1000 for valid address");
    cpu.setReg(kRegA0, 0x09000000u);
    getModByAddr(cpu, ctx);
    CHECK(cpu.reg(kRegV0) == kPspErrorNotFound, "GetModuleIdByAddress returns NotFound outside range");

    // 2. apiCtrlReadBufferPositive clears count * 16 bytes.
    auto ctrlRead = registry.find("sceCtrlReadBufferPositive");
    CHECK(ctrlRead != nullptr, "sceCtrlReadBufferPositive registered");
    const u32 ctrlBuf = 0x08840000u;
    memory.fill(ctrlBuf, 0xAAu, 64);
    cpu.setReg(kRegA0, ctrlBuf);
    cpu.setReg(kRegA1, 2); // 2 * 16 = 32 bytes
    ctrlRead(cpu, ctx);
    bool clearedOk = true;
    for (u32 i = 0; i < 32; ++i) {
        if (memory.read8(ctrlBuf + i) != 0) clearedOk = false;
    }
    CHECK(clearedOk, "apiCtrlReadBufferPositive zeroes full 32 bytes for count=2");
    CHECK(memory.read8(ctrlBuf + 32) == 0xAAu, "apiCtrlReadBufferPositive preserves bytes past count*16");

    // 3. apiWaitThreadEnd woken by apiExitThread.
    auto waitThreadEnd = registry.find("sceKernelWaitThreadEnd");
    auto exitThread = registry.find("sceKernelExitThread");
    cpu.setReg(kRegA0, 2);
    cpu.setReg(kRegA1, 0);
    waitThreadEnd(cpu, ctx);
    CHECK(p1->state == HleThread::kWaiting && p1->waitingOnThreadId == 2,
          "thread 1 waits on thread 2");
    CHECK(ctx.currentThread == p2, "scheduler switched to thread 2");
    cpu.setReg(kRegA0, 0);
    exitThread(cpu, ctx);
    CHECK(p1->state == HleThread::kRunnable, "exitThread wakes waiter thread 1");
    CHECK(ctx.currentThread == p1 && cpu.reg(kRegV0) == kPspOk,
          "woken waiter resumes with kPspOk");

    // 4. kWaiting timeout on WaitThreadEnd.
    auto t3 = std::make_unique<HleThread>();
    t3->id = 3;
    t3->priority = 0x30;
    t3->state = HleThread::kRunnable;
    t3->hasState = true;
    ctx.threads.push_back(std::move(t3));
    const u32 timeoutAddr = 0x08840100u;
    memory.write32(timeoutAddr, 5000u); // 5 ms
    ctx.clock = 10;
    cpu.setReg(kRegA0, 3);
    cpu.setReg(kRegA1, timeoutAddr);
    waitThreadEnd(cpu, ctx);
    CHECK(p1->state == HleThread::kWaiting && p1->wakeTime == 15,
          "WaitThreadEnd sets wakeTime = clock + 5 ms");
    ctx.clock = 15;
    ctx.wakeExpiredThreads();
    CHECK(p1->state == HleThread::kRunnable &&
              p1->cpuState.gpr[kRegV0] == kPspErrorWaitTimeout,
          "wakeExpiredThreads wakes kWaiting thread with timeout error");

    // 5. apiWaitSema missing handle, zero timeout, timeout cleanup, and signal wakeup.
    auto waitSema = registry.find("sceKernelWaitSema");
    auto signalSema = registry.find("sceKernelSignalSema");
    ctx.currentThread = p1;
    p1->state = HleThread::kRunnable;
    cpu.setReg(kRegA0, 0x9999u);
    cpu.setReg(kRegA1, 1);
    cpu.setReg(kRegA2, 0);
    waitSema(cpu, ctx);
    CHECK(cpu.reg(kRegV0) == kPspErrorInvalidHandle && p1->state == HleThread::kRunnable,
          "WaitSema on missing handle returns error without blocking");

    HleSemaphore sem;
    sem.id = 0x555u;
    sem.count = 0;
    ctx.semaphores.push_back(sem);
    memory.write32(timeoutAddr, 0);
    cpu.setReg(kRegA0, sem.id);
    cpu.setReg(kRegA1, 1);
    cpu.setReg(kRegA2, timeoutAddr);
    waitSema(cpu, ctx);
    CHECK(cpu.reg(kRegV0) == kPspErrorWaitTimeout && p1->state == HleThread::kRunnable,
          "WaitSema with 0 us timeout returns immediately");

    memory.write32(timeoutAddr, 4000u); // 4 ms
    ctx.clock = 20;
    cpu.setReg(kRegA0, sem.id);
    cpu.setReg(kRegA1, 1);
    cpu.setReg(kRegA2, timeoutAddr);
    waitSema(cpu, ctx);
    CHECK(p1->state == HleThread::kWaiting && p1->waitingOnSema &&
              ctx.semaphores[0].waiting.size() == 1,
          "WaitSema queues waiter with pointer timeout");
    ctx.clock = 24;
    ctx.wakeExpiredThreads();
    CHECK(p1->state == HleThread::kRunnable && !p1->waitingOnSema &&
              ctx.semaphores[0].waiting.empty() &&
              p1->cpuState.gpr[kRegV0] == kPspErrorWaitTimeout,
          "WaitSema timeout wakes thread and cleans waiter list");

    ctx.currentThread = p1;
    p1->state = HleThread::kRunnable;
    cpu.setReg(kRegA0, sem.id);
    cpu.setReg(kRegA1, 1);
    cpu.setReg(kRegA2, 0); // infinite
    waitSema(cpu, ctx);
    CHECK(p1->state == HleThread::kWaiting && ctx.semaphores[0].waiting.size() == 1,
          "WaitSema infinite waits on semaphore");
    cpu.setReg(kRegA0, sem.id);
    cpu.setReg(kRegA1, 1);
    signalSema(cpu, ctx);
    CHECK(p1->state == HleThread::kRunnable && ctx.semaphores[0].waiting.empty(),
          "SignalSema wakes waiter and removes it from waiting list");

    // 6. PSMF video stub completes cleanly after 3 updates with $a1 == 0.
    auto psmfCreate = registry.find("scePsmfPlayerCreate");
    auto psmfStart = registry.find("scePsmfPlayerStart");
    auto psmfUpdate = registry.find("scePsmfPlayerUpdate");
    auto psmfStatus = registry.find("scePsmfPlayerGetCurrentStatus");
    cpu.setReg(kRegA0, 0);
    cpu.setReg(kRegA1, 0);
    psmfCreate(cpu, ctx);
    const u32 playerId = cpu.reg(kRegV0);
    cpu.setReg(kRegA0, playerId);
    psmfStart(cpu, ctx);
    for (int i = 0; i < 3; ++i) {
        cpu.setReg(kRegA0, playerId);
        cpu.setReg(kRegA1, 0);
        psmfUpdate(cpu, ctx);
    }
    const u32 statusAddr = 0x08840200u;
    cpu.setReg(kRegA0, playerId);
    cpu.setReg(kRegA1, statusAddr);
    psmfStatus(cpu, ctx);
    CHECK(memory.read32(statusAddr) == 3u, "PSMF player completes after 3 updates with timestamp=0");
}

} // namespace

int main() {
    testThroughModeTrianglesAndClearReset();
    testPixelFormatsAndDualBufferReadback();
    testTextureSampling8888Clut4AndWrap();
    testZeroStrideAndStalledListCount();
    testFractionalClockAccumulator();
    testSchedulerAndHleFixes();

    if (gFailures != 0) {
        std::fprintf(stderr, "%d regression test(s) FAILED\n", gFailures);
        return 1;
    }
    std::printf("All gameport host regression tests PASSED\n");
    return 0;
}
