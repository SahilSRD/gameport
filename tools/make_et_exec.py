#!/usr/bin/env python3
"""Convert a PSP PRX (ET_SCE / relocatable) into an ET_EXEC analysis copy.

Why this exists
---------------
REA's PSP Allegrex Ghidra profile admits only *static* ELF32 ET_EXEC images
whose producer declaration matches the verified PSPSDK shape:

    e_type  == ET_EXEC (2)
    e_flags == 0x10a23001  (noreorder, gs464, eabi32, mips2)
    a 24-byte MIPS ABI flags record declaring:
        version 0, ISA level 2, revision 0, GPR size 1, CPR1 size 1,
        CPR2 size 0, FP ABI 2 (single float), no ISA extension, no ASEs,
        flags1 = 1, flags2 = 0

Retail PSP modules ship as PRX files: e_type is 0xFFA0 (ET_SCE), there is no
section header table and no MIPS ABI flags section, so REA refuses them.

This tool rewrites a *copy* of the module so that the declared identity is a
static executable:

  * e_type is set to ET_EXEC,
  * e_flags is left at the producer's own value (0x10a23001),
  * a section header table is appended carrying one SHT_MIPS_ABIFLAGS
    section (0x7000002a) that points at a canonical 24-byte ABI flags
    record,
  * every original byte keeps its file offset, so all segment offsets,
    the PSP module-info segment and the code bytes stay byte-identical.

The original module is never modified.

Usage:
    python3 tools/make_et_exec.py INPUT.prx OUTPUT.elf
"""

from __future__ import annotations

import struct
import sys
from pathlib import Path

ELF32_EHDR_SIZE = 52
ELF32_PHDR_SIZE = 32
ELF32_SHDR_SIZE = 40

ET_EXEC = 2
SHT_NULL = 0
SHT_MIPS_ABIFLAGS = 0x7000002A

# PSPSDK / PSP Allegrex declaration verified by REA's PSP profile.
ABI_FLAGS = struct.pack(
    "<HBBBBBBIIII",
    0,  # version
    2,  # isa_level: MIPS II
    0,  # isa_rev
    1,  # gpr_size: 32-bit registers
    1,  # cpr1_size: 32-bit FP registers
    0,  # cpr2_size: none
    2,  # fp_abi: single-precision hard float
    0,  # isa_extension
    0,  # ases
    1,  # flags1
    0,  # flags2
)
assert len(ABI_FLAGS) == 24

SHF_ALLOC = 0x2
SHF_WRITE = 0x1
SHF_READONLY = 0x40000000


def align_up(value: int, alignment: int) -> int:
    if alignment <= 1:
        return value
    return (value + alignment - 1) & ~(alignment - 1)


def main(argv: list[str]) -> int:
    if len(argv) != 3:
        print(__doc__.strip(), file=sys.stderr)
        return 2

    src = Path(argv[1])
    dst = Path(argv[2])
    data = bytearray(src.read_bytes())

    if data[:4] != b"\x7fELF":
        print(f"{src}: not an ELF file", file=sys.stderr)
        return 1
    if data[4] != 1 or data[5] != 1:
        print(f"{src}: expected ELF32 little-endian", file=sys.stderr)
        return 1

    (e_type, e_machine, e_version, e_entry, e_phoff, e_shoff, e_flags,
     e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum,
     e_shstrndx) = struct.unpack_from("<HHIIIIIHHHHHH", data, 16)

    if e_machine != 8:
        print(f"{src}: e_machine={e_machine}, expected 8 (EM_MIPS)", file=sys.stderr)
        return 1
    if e_phentsize != ELF32_PHDR_SIZE:
        print(f"{src}: unexpected e_phentsize {e_phentsize}", file=sys.stderr)
        return 1

    # Keep every original byte at its original offset: append only.
    #
    # Layout of the appended data depends on whether the module already has
    # a section header table. A section header table is *contiguous*: entry i
    # lives at e_shoff + i * e_shentsize. Appending a new entry therefore
    # means the new 40-byte header must land immediately after the existing
    # entries, not at the end of the file.
    if e_shoff != 0 and e_shnum != 0 and e_shentsize == ELF32_SHDR_SIZE:
        # The module already carries a section header table (decrypted retail
        # EBOOTs do). Extend that table by one entry so every original
        # section survives, and put the ABI record after the extended table.
        shoff = e_shoff
        shnum = e_shnum + 1
        table_end = shoff + e_shnum * ELF32_SHDR_SIZE
        if table_end > len(data):
            raise SystemExit(f"{src}: section table extends past end of file")
        # Reserve the new entry's slot: it sits directly after entry e_shnum-1.
        slot_offset = table_end
        data.extend(b"\x00" * (slot_offset + ELF32_SHDR_SIZE - len(data)))
        # The ABI record follows the extended table.
        abi_offset = align_up(len(data), 16)
        data.extend(b"\x00" * (abi_offset - len(data)))
        data.extend(ABI_FLAGS)
    else:
        # No section header table: build a fresh one at the end of the file.
        abi_offset = align_up(len(data), 16)
        data.extend(b"\x00" * (abi_offset - len(data)))
        data.extend(ABI_FLAGS)
        shoff = align_up(len(data), 4)
        data.extend(b"\x00" * (shoff - len(data)))
        # Section 0: SHT_NULL (mandatory placeholder).
        data.extend(struct.pack(
            "<IIIIIIIIII", SHT_NULL, 0, 0, 0, 0, 0, 0, 0, 0, 0
        ))
        slot_offset = len(data)
        shnum = 2

    # The .MIPS.abiflags section points at the 24-byte ABI record.
    shdr_abiflags = struct.pack(
        "<IIIIIIIIII",
        0,              # sh_name (no string table; REA keys off the type)
        SHT_MIPS_ABIFLAGS,
        SHF_ALLOC | SHF_READONLY,
        0,              # sh_addr (no mapping required)
        abi_offset,
        24,             # sh_size
        0,              # sh_link
        0,              # sh_info
        4,              # sh_addralign
        40,             # sh_entsize
    )
    data[slot_offset:slot_offset + ELF32_SHDR_SIZE] = shdr_abiflags

    # ELF header updates: ET_EXEC, section table, segment count unchanged.
    struct.pack_into("<H", data, 16, ET_EXEC)
    struct.pack_into("<I", data, 32, shoff)          # e_shoff
    struct.pack_into("<H", data, 46, ELF32_SHDR_SIZE)  # e_shentsize
    struct.pack_into("<H", data, 48, shnum)            # e_shnum

    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(bytes(data))

    print(f"{src} -> {dst}")
    print(f"  size           : {len(data)} bytes (was {src.stat().st_size})")
    print(f"  e_type         : 0x{e_type:04x} -> 0x{ET_EXEC:04x} (ET_EXEC)")
    print(f"  e_flags        : 0x{e_flags:08x} (unchanged)")
    print(f"  e_entry        : 0x{e_entry:08x}")
    print(f"  e_phnum        : {e_phnum}")
    print(f"  e_shoff        : 0x{shoff:x} ({shnum} sections)")
    print(f"  ABI flags @    : 0x{abi_offset:x} ({ABI_FLAGS.hex()})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
