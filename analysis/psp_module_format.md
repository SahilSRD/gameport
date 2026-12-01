# The PSP module format

This document describes the ELF layout of the modules on the disc, the
relocation model they use, and the import tables that bind them to the
firmware. Everything here was derived from the retail image and verified
against it; `tools/verify_relocations.py` re-derives the numbers.

The engine module itself is documented in
[`ifrit_engine.md`](ifrit_engine.md); the helper modules are in
[`psp_modules.md`](psp_modules.md).

---

## 1. Why a PSP module is not a normal ELF

A PSP module is an ELF32 little-endian image, but it differs from an
ordinary executable in four ways that matter to a loader:

| | Normal ELF | PSP module |
|---|---|---|
| `e_type` | `ET_EXEC` (2) | `ET_SCE` (0xFFA0) |
| Symbol table | present | **absent** |
| Relocation target | a symbol index | a **segment index** |
| `r_offset` | an absolute address | an offset **within a segment** |

The absence of a symbol table is the important one. The PSP's linker
resolves every internal reference at link time, so the only things left to
relocate are references *between* modules — and those are described by
naming a segment rather than a symbol.

### 1.1 The relocation entry

```
u32 r_offset     offset within the segment named by bits 8..15
u32 r_info       type | segment | segment
```

```
 31           24 23           16 15            8 7             4 3             0
+---------------+---------------+----------------+---------------+---------------+
|    unused     | source segment| target segment |    unused     |     type      |
+---------------+---------------+----------------+---------------+---------------+
```

* **type** (bits 0..3) — the usual MIPS relocation type.
* **target segment** (bits 8..15) — the index of the `PT_LOAD` segment that
  holds the location to patch.
* **source segment** (bits 16..23) — the index of the `PT_LOAD` segment the
  target address is *relative to*.

Because the two segment fields are separate, the "symbol index" a normal
ELF would carry is not lost: it is encoded in the pair of segments. The
main module only ever uses four combinations, and each one has a meaning:

| Bits 16..23 / 8..15 | Meaning | Where it is used |
|---|---|---|
| 0 / 0 | target in segment 0 | code, read-only data |
| 0 / 1 | target in segment 1 | code, read-only data |
| 1 / 0 | target in segment 0 | `.data`, `.cplinit`, `.linkonce.d` |
| 1 / 1 | target in segment 1 | `.linkonce.d` |

The values look like "symbol indices" 0, 1, 256 and 257 if the entry is
read as `r_info = (symbol << 8) | type`, which is how the module was first
misread. They are not.

---

## 2. Applying a relocation

Let `S` be the runtime address of the *source* segment and `P` the runtime
address of the location to patch. Both are `base + p_vaddr` of the segment
the relocation names.

| Type | Rule |
|---|---|
| `R_MIPS_32` (2) | `word += S` |
| `R_MIPS_26` (4) | `word = (word & 0xFC000000) \| (((word & 0x03FFFFFF) + (S >> 2)) & 0x03FFFFFF)` |
| `R_MIPS_HI16` (5) | see below |
| `R_MIPS_LO16` (6) | `word = (word & 0xFFFF0000) \| (((word & 0xFFFF) + S) & 0xFFFF)` |

The `R_MIPS_26` rule deserves a note. The instruction's 26-bit field holds
the target as an offset **from the start of the source segment**, not a
PC-relative offset, so the loader rebases it into the field. The MIPS
`jal` then adds the PC back in.

### 2.1 The HI16/LO16 pair

A `lui`/`addiu` pair is split across two relocations. The high half is
rebuilt from the `lui` immediate, the **signed** low half of the matching
`addiu`, and the segment base:

```
full = (lui_immediate << 16) + (s16)addiu_immediate + S
lui  = (full >> 16) & 0xFFFF
```

The low half is then written by the `LO16` relocation itself as
`(addiu_immediate + S) & 0xFFFF`, which agrees with the pair.

A `HI16` pairs with the **next** `LO16` relocation in the same section,
skipping any intervening `HI16`s — the usual MIPS rule.

The signedness matters. In the main module the `lui` immediate is `0x0046`
and the `addiu` immediate is `0xEA44`; `0xEA44` is negative as a signed
16-bit value, so the pair computes `0x00460000 - 0x15BC = 0x0045EA44`,
which is the start of the `.data` section plus 0x44. Reading the low half
as unsigned would give an address 0x2E8 bytes too high.

---

## 3. The main module's numbers

| | |
|---|---|
| Size | 6,337,748 bytes |
| `e_type` / `e_flags` | `0xFFA0` / `0x10A23001` |
| Entry point | `0x1700` (module relative) |
| Program headers | 3 |
| Sections | 53 |
| Relocations | **211,662** |

| Relocation type | Count |
|---|---|
| `R_MIPS_LO16` | 68,976 |
| `R_MIPS_26` | 55,481 |
| `R_MIPS_32` | 55,242 |
| `R_MIPS_HI16` | 31,963 |

| Section | Relocations |
|---|---|
| `.text` | 156,420 |
| `.rodata` | 51,132 |
| `.data` | 3,400 |
| `.linkonce.d` | 583 |
| `.lib.stub` | 69 |
| `.cplinit` | 45 |
| `.rodata.sceResident` | 6 |
| `.rodata.sceModuleInfo` | 4 |
| `.eh_frame` | 2 |
| `.lib.ent` | 1 |

### 3.1 Program headers

| # | Type | File offset | `p_vaddr` | `p_paddr` | `p_filesz` | `p_memsz` | Flags |
|---|---|---|---|---|---|---|---|
| 0 | `PT_LOAD` | `0x100` | `0x0` | `0x41A870` | `0x46B8DC` | `0x46B8DC` | 7 (rwx) |
| 1 | `PT_LOAD` | `0x46B9E0` | `0x46B8E0` | `0x0` | `0x186C` | `0x5E2C0` | 6 (rw-) |
| 2 | `PT_MIPS_REGINFO` | `0x46D250` | `0x0` | `0x0` | `0x19D670` | `0x0` | 0 |

Segment 0 holds the code and the read-only data and starts at virtual
address 0, so every address in the module is a module-relative offset.
Segment 1 holds the writable data and the `.bss`.

The module's first segment has `p_paddr = 0x41A870`, which is the **file
offset** of the module info structure. That is how a module without a
section table is located: the firmware reads the module info from the
first segment's physical address.

---

## 4. The import table

The `.lib.stub` section is the authority on what a module imports. Each
record is the PSP SDK's `SceLibStubEntry`:

```
u32 name          pointer to the library name
u16 version       library version
u16 flags         module attributes
u8  size          record size in 32-bit words (5, 6 or 7)
u8  numVars       imported variables
u16 numFuncs      imported functions
u32 nidData       pointer to the NID array
u32 firstSymAddr  address of the first import stub
u32 varData       pointer to the variable relocation list   (size >= 6)
u32 extra                                          (size >= 7)
```

The record size is **variable**, so the table cannot be walked with a
fixed stride: `size` says how many 32-bit words the record occupies.

The library name comes from the record's `name` pointer, not from the name
of the stub section. The game module has one `.sceStub.text.<library>`
section per library, but the updater keeps every stub in a single
combined `.sceStub.text` section.

The NIDs are read at `nidData + i * 4`. The game module keeps all 216 of
them in `.rodata.sceNid`, but the updater interleaves three libraries'
NID arrays into `.rodata.sceResident` instead, so the NID array has to be
located through the record rather than through a fixed section.

The import stubs are 8 bytes each, at `firstSymAddr + i * 8`. In the
retail image they all contain the same placeholder:

```
03e00008    jr $ra
00000000    nop
```

The loader replaces them with a call into the host implementation.

---

## 5. Reproducing this

```bash
python3 tools/verify_relocations.py work/derived/ifrit.dec.elf
```

```
module            : work/derived/ifrit.dec.elf
image             : 0x08804000 .. 0x08CCDBA0
relocation groups : 10
relocations       : 211662
applied           : 211662
jal targets       : 55481 checked, 0 outside the image
lui/addiu pairs   : 31963 checked, 0 outside the image
data pointers     : 55242 checked, 0 outside the image
module info       : libent=0x08C1E588 libstub=0x08C1E5A0
```

Every `jal` target, every `lui`/`addiu` pair and every data pointer lands
inside the loaded image, which is what confirms the model.

The C++ loader in `app/src/main/cpp/psp/module.cpp` implements the same
rules, and `host/psp_loader_test.cpp` checks it against the real module:

```bash
cmake -S host -B work/build-host -G Ninja \
      -DCMAKE_C_COMPILER=clang-21 -DCMAKE_CXX_COMPILER=clang++-21
cmake --build work/build-host
work/build-host/psp_loader_test work/derived/ifrit.dec.elf 23 216
```
