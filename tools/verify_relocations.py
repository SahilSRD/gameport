#!/usr/bin/env python3
"""Verify the PSP relocation model against the real module.

The PSP's ELF relocations are unusual: there is no symbol table, and the
relocation entry names the *segment* of the location to patch and the
segment the target is relative to::

    r_info bits  0.. 3 : relocation type
    r_info bits  8..15 : index of the segment holding the location
    r_info bits 16..23 : index of the segment the target is relative to

``r_offset`` is an offset *within* that segment, not an absolute address.

This script re-implements the relocation model independently of the C++
loader in app/src/main/cpp/psp/module.cpp and then checks that the result
is sane:

  * every ``jal``/``j`` target lands inside the loaded image;
  * every lui/addiu pair computes an address inside the loaded image;
  * every pointer in the data sections points inside the loaded image.

Usage:
    python3 tools/verify_relocations.py work/derived/ifrit.dec.elf
"""

from __future__ import annotations

import argparse
import collections
import os
import struct
import sys

R_MIPS_32 = 2
R_MIPS_26 = 4
R_MIPS_HI16 = 5
R_MIPS_LO16 = 6
R_MIPS_GPREL16 = 7

BASE = 0x08804000


def load32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def load16(data, offset):
    return struct.unpack_from("<H", data, offset)[0]


class Module:
    def __init__(self, path: str) -> None:
        with open(path, "rb") as handle:
            self.data = handle.read()
        header = struct.unpack_from("<HHIIIIIHHHHHH", self.data, 16)
        self.entry = header[3]
        self.phoff, self.shoff = header[4], header[5]
        self.phentsize, self.phnum = header[8], header[9]
        self.shentsize, self.shnum, self.shstrndx = header[10], header[11], header[12]

        self.segments = []
        for i in range(self.phnum):
            base = self.phoff + i * self.phentsize
            p_type, offset, vaddr, paddr, filesz, memsz, flags, align = \
                struct.unpack_from("<IIIIIIII", self.data, base)
            self.segments.append(dict(type=p_type, offset=offset, vaddr=vaddr,
                                      paddr=paddr, filesz=filesz, memsz=memsz,
                                      flags=flags, align=align))

        self.sections = []
        for i in range(self.shnum):
            base = self.shoff + i * self.shentsize
            fields = struct.unpack_from("<IIIIIIIIII", self.data, base)
            self.sections.append(dict(index=i, nameoff=fields[0], type=fields[1],
                                      flags=fields[2], addr=fields[3],
                                      offset=fields[4], size=fields[5],
                                      link=fields[6], info=fields[7],
                                      align=fields[8], entsize=fields[9]))
        if self.shstrndx < len(self.sections):
            strtab = self.sections[self.shstrndx]
            blob = self.data[strtab["offset"]:strtab["offset"] + strtab["size"]]
            for section in self.sections:
                end = blob.find(b"\x00", section["nameoff"])
                section["name"] = blob[section["nameoff"]:end].decode("latin-1")
        else:
            for section in self.sections:
                section["name"] = ""

        # The image the module occupies once loaded.
        self.segment_address = [0] * len(self.segments)
        self.segment_loaded = [False] * len(self.segments)
        image_end = BASE
        for index, segment in enumerate(self.segments):
            if segment["type"] != 1:
                continue
            self.segment_loaded[index] = True
            self.segment_address[index] = BASE + segment["vaddr"]
            image_end = max(image_end, BASE + segment["vaddr"] + segment["memsz"])
        self.image_end = image_end

        self.memory = bytearray(self.image_end - BASE)
        for index, segment in enumerate(self.segments):
            if segment["type"] != 1 or segment["filesz"] == 0:
                continue
            start = segment["offset"]
            destination = self.segment_address[index] - BASE
            self.memory[destination:destination + segment["filesz"]] = \
                self.data[start:start + segment["filesz"]]


class Relocation:
    __slots__ = ("offset", "type", "target", "source")

    def __init__(self, offset, rtype, target, source):
        self.offset = offset
        self.type = rtype
        self.target = target
        self.source = source


def read_relocations(module):
    """Returns (section index, [relocations]) for every relocation section."""
    groups = []
    for section in module.sections:
        if section["type"] != 0x700000A0:
            continue
        count = section["size"] // 8
        relocations = []
        for i in range(count):
            base = section["offset"] + i * 8
            r_offset = load32(module.data, base)
            info = load32(module.data, base + 4)
            relocations.append(Relocation(r_offset, info & 0xF,
                                          (info >> 8) & 0xFF,
                                          (info >> 16) & 0xFF))
        groups.append((section["info"], relocations))
    return groups


def apply_relocations(module, groups):
    """Applies the relocations and returns the statistics."""
    stats = collections.Counter()
    pairs = []

    for section_index, relocations in groups:
        original = []
        for relocation in relocations:
            if relocation.target >= len(module.segment_loaded) or \
                    not module.segment_loaded[relocation.target]:
                original.append(None)
                continue
            address = module.segment_address[relocation.target] + relocation.offset
            original.append(load32(module.memory, address - BASE))

        # The next relocation that can serve as the low half of a HI16 pair.
        next_lo = [None] * (len(relocations) + 1)
        for i in range(len(relocations) - 1, -1, -1):
            relocation = relocations[i]
            candidate = relocation.type in (R_MIPS_LO16, 1) and \
                relocation.target < len(module.segment_loaded) and \
                module.segment_loaded[relocation.target]
            next_lo[i] = i if candidate else next_lo[i + 1]

        for index, relocation in enumerate(relocations):
            if relocation.target >= len(module.segment_loaded) or \
                    not module.segment_loaded[relocation.target]:
                continue
            address = module.segment_address[relocation.target] + relocation.offset
            value = original[index]
            relocate_to = 0
            if relocation.source < len(module.segment_loaded) and \
                    module.segment_loaded[relocation.source]:
                relocate_to = module.segment_address[relocation.source]

            if relocation.type == R_MIPS_32:
                value = (value + relocate_to) & 0xFFFFFFFF
            elif relocation.type == R_MIPS_26:
                value = (value & 0xFC000000) | \
                    (((value & 0x03FFFFFF) + (relocate_to >> 2)) & 0x03FFFFFF)
            elif relocation.type == R_MIPS_HI16:
                partner = next_lo[index + 1]
                if partner is None:
                    stats["hi16_unpaired"] += 1
                    continue
                low = struct.unpack("<h", struct.pack("<H", original[partner] & 0xFFFF))[0]
                full = ((value & 0xFFFF) << 16) + (low & 0xFFFFFFFF) + relocate_to
                full &= 0xFFFFFFFF
                value = (value & 0xFFFF0000) | ((full >> 16) & 0xFFFF)
                pairs.append((address, full))
            elif relocation.type == R_MIPS_LO16:
                value = (value & 0xFFFF0000) | \
                    (((value & 0xFFFF) + relocate_to) & 0xFFFF)
            elif relocation.type == R_MIPS_GPREL16:
                continue
            else:
                stats["unknown_type_%d" % relocation.type] += 1
                continue

            struct.pack_into("<I", module.memory, address - BASE, value)
            stats["applied"] += 1

    stats["pairs"] = pairs
    return stats


def main() -> int:
    global BASE

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", nargs="?", default="work/derived/ifrit.dec.elf")
    parser.add_argument("--base", type=lambda v: int(v, 0), default=BASE)
    args = parser.parse_args()

    BASE = args.base

    module = Module(args.elf)
    groups = read_relocations(module)
    total = sum(len(relocations) for _, relocations in groups)
    print("module            : %s" % args.elf)
    print("image             : 0x%08X .. 0x%08X" % (BASE, module.image_end))
    print("relocation groups : %d" % len(groups))
    print("relocations       : %d" % total)

    stats = apply_relocations(module, groups)
    print("applied           : %d" % stats["applied"])
    if stats["hi16_unpaired"]:
        print("unpaired HI16     : %d" % stats["hi16_unpaired"])
    for key, value in sorted(stats.items()):
        if key.startswith("unknown_type"):
            print("%-18s: %d" % (key, value))

    failures = 0

    # 1. Every jal/j target has to land inside the image.
    jal_total = 0
    jal_bad = 0
    for section_index, relocations in groups:
        for relocation in relocations:
            if relocation.type != R_MIPS_26:
                continue
            address = module.segment_address[relocation.target] + relocation.offset
            instruction = load32(module.memory, address - BASE)
            field = instruction & 0x03FFFFFF
            target = ((address + 4) & 0xF0000000) | (field << 2)
            jal_total += 1
            if not (BASE <= target < module.image_end):
                jal_bad += 1
                if jal_bad <= 5:
                    print("  jal at 0x%08X targets 0x%08X, outside the image"
                          % (address, target))
    print("jal targets       : %d checked, %d outside the image"
          % (jal_total, jal_bad))
    if jal_bad:
        failures += 1

    # 2. Every lui/addiu pair has to compute an address inside the image.
    pairs = stats["pairs"]
    pair_bad = 0
    for address, full in pairs:
        if not (BASE <= full < module.image_end):
            pair_bad += 1
            if pair_bad <= 5:
                print("  lui at 0x%08X computes 0x%08X, outside the image"
                      % (address, full))
    print("lui/addiu pairs   : %d checked, %d outside the image"
          % (len(pairs), pair_bad))
    if pair_bad:
        failures += 1

    # 3. The pointers in the data sections have to point inside the image.
    pointer_total = 0
    pointer_bad = 0
    for section_index, relocations in groups:
        section = module.sections[section_index]
        for relocation in relocations:
            if relocation.type != R_MIPS_32:
                continue
            address = module.segment_address[relocation.target] + relocation.offset
            value = load32(module.memory, address - BASE)
            pointer_total += 1
            if value != 0 and not (BASE <= value < module.image_end):
                pointer_bad += 1
                if pointer_bad <= 5:
                    print("  pointer at 0x%08X is 0x%08X, outside the image"
                          % (address, value))
    print("data pointers     : %d checked, %d outside the image"
          % (pointer_total, pointer_bad))
    if pointer_bad:
        failures += 1

    # 4. The module info pointers have to be absolute now.
    info = module.sections[34]
    info_address = module.segment_address[0] + info["addr"]
    libent = load32(module.memory, info_address - BASE + 36)
    libstub = load32(module.memory, info_address - BASE + 44)
    print("module info       : libent=0x%08X libstub=0x%08X" % (libent, libstub))
    if not (BASE <= libent < module.image_end and BASE <= libstub < module.image_end):
        print("  the module info pointers are not absolute")
        failures += 1

    print()
    if failures:
        print("%d CHECK GROUP(S) FAILED" % failures)
        return 1
    print("ALL CHECKS PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
