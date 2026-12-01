#!/usr/bin/env python3
"""Survey the VFPU instructions the game module uses.

Decodes every Allegrex vector instruction in the module's .text section and
groups them by encoding, so that the C++ implementation can be written
against the set the game actually executes.
"""

import collections
import struct
import sys


def section_bytes(data, name):
    (e_shoff,) = struct.unpack_from("<I", data, 0x20)
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 0x2E)
    shstr_hdr = struct.unpack_from("<IIIIII", data, e_shoff + e_shstrndx * e_shentsize)
    shstr_off = shstr_hdr[4]
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        sh_name, sh_type, sh_flags, sh_addr, sh_offset, sh_size = struct.unpack_from(
            "<IIIIII", data, off)
        end = shstr_off + sh_name
        nm = data[end:data.index(b"\0", end)].decode("ascii", "replace")
        if nm == name:
            return data[sh_offset:sh_offset + sh_size], sh_addr
    raise SystemExit("section %s not found" % name)


def sext(v, bits):
    v &= (1 << bits) - 1
    return v - (1 << bits) if v & (1 << (bits - 1)) else v


def vec_size(op):
    # bit 7 is the low bit of the size, bit 14 the high bit.
    return ((op >> 7) & 1) + ((op >> 14) & 2) + 1


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "work/derived/ifrit.dec.elf"
    data = open(path, "rb").read()
    text, text_addr = section_bytes(data, ".text")
    print("text at 0x%08X, %d bytes" % (text_addr, len(text)))

    groups = collections.Counter()
    examples = {}
    for i in range(0, len(text) - 3, 4):
        (op,) = struct.unpack_from("<I", text, i)
        opcode = op >> 26
        if opcode in (0x12, 0x1B, 0x32, 0x34, 0x35, 0x36, 0x37, 0x3A, 0x3C, 0x3D, 0x3E, 0x3F):
            if opcode == 0x12:
                cop = (op >> 21) & 0x1F
                key = ("cop2", "cop%d" % cop, "rt=%d" % ((op >> 16) & 0x1F))
            elif opcode == 0x34:
                key = ("vfpu", "rs=%d" % ((op >> 21) & 0x1F),
                       "rt=%d" % ((op >> 16) & 0x1F), "size=%d" % vec_size(op))
            elif opcode == 0x37:
                key = ("vpfx/viim", "group=%d" % ((op >> 23) & 7),
                       "which=%d" % ((op >> 24) & 3))
            elif opcode == 0x1B:
                key = ("vcmp", "cond=%d" % (op & 0xF), "size=%d" % vec_size(op))
            elif opcode == 0x3C:
                key = ("vrot", "rs=%d" % ((op >> 21) & 0x1F),
                       "imm=0x%x" % ((op >> 16) & 0x1F))
            else:
                key = ("op%02X" % opcode, "rs=%d" % ((op >> 21) & 0x1F),
                       "bit1=%d" % ((op >> 1) & 1))
            groups[key] += 1
            examples.setdefault(key, (text_addr + i, op))

    for key, count in sorted(groups.items(), key=lambda kv: -kv[1]):
        addr, op = examples[key]
        print("%-12s %-10s %-10s %-10s count=%-6d example @0x%08X op=0x%08X"
              % (key[0], key[1], key[2], key[3] if len(key) > 3 else "",
                 count, addr, op))


if __name__ == "__main__":
    main()
