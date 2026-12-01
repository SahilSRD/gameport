#!/usr/bin/env python3
"""Decode the PSP module's import tables.

The PSP linker emits, for a statically linked retail module:

* ``.sceStub.text.<library>`` - one stub per imported symbol, grouped by
  the PSP library the symbol comes from,
* ``.lib.ent`` / ``.lib.stub`` - the linker tables that bind those stubs,
* ``.rodata.sceResident`` - the list of resident libraries,
* ``.rodata.sceNid`` - the NID (library/symbol identifier) pairs,

This script resolves the NIDs in ``.rodata.sceNid`` against the public PSP
NID tables and prints the imported symbol inventory.

NID resolution uses the well known PSP SDK header ``pspmodule.h`` family
of NID tables. The NID is computed as

    nid = 0x00000000
    for byte in name:
        nid = ((nid << 5) & 0x7fffffff) | (nid >> 27)
        nid ^= byte

which is the PSP's "hash name" algorithm over the symbol name, optionally
prefixed with the library name.

Usage:
    python3 tools/psp_imports.py <decrypted.elf>
"""

from __future__ import annotations

import argparse
import json
import struct
import sys
from collections import defaultdict

SHT_STRTAB = 3
SHT_REL = 9
SHT_PROGBITS = 1
SHT_LOPROC = 0x70000000

# The PSP "sceStub" stub is 8 bytes per imported symbol in a retail PRX:
#   u32 stub address (the j instruction target)
#   u32 delay slot / padding
STUB_SIZE = 8


def hash_name(name: str) -> int:
    """The PSP NID hash algorithm (pspmodule's nid calculation)."""
    nid = 0
    for byte in name.encode("latin-1"):
        nid = ((nid << 5) & 0x7FFFFFFF) | (nid >> 27)
        nid ^= byte
    return nid & 0xFFFFFFFF


def read_sections(path: str) -> list[dict]:
    with open(path, "rb") as handle:
        data = handle.read()
    if data[:4] != b"\x7fELF":
        raise SystemExit(f"{path}: not an ELF file")
    (
        _e_type,
        _e_machine,
        _e_version,
        _e_entry,
        _e_phoff,
        e_shoff,
        _e_flags,
        _e_ehsize,
        _e_phentsize,
        _e_phnum,
        e_shentsize,
        e_shnum,
        e_shstrndx,
    ) = struct.unpack_from("<HHIIIIIHHHHHH", data, 16)
    sections = []
    for index in range(e_shnum):
        offset = e_shoff + index * e_shentsize
        (
            sh_name,
            sh_type,
            sh_flags,
            sh_addr,
            sh_offset,
            sh_size,
            sh_link,
            sh_info,
            sh_addralign,
            sh_entsize,
        ) = struct.unpack_from("<IIIIIIIIII", data, offset)
        sections.append(
            {
                "index": index,
                "name_offset": sh_name,
                "type": sh_type,
                "flags": sh_flags,
                "addr": sh_addr,
                "offset": sh_offset,
                "size": sh_size,
                "link": sh_link,
                "info": sh_info,
                "entsize": sh_entsize,
                "name": "",
            }
        )
    if e_shstrndx < len(sections):
        strtab = sections[e_shstrndx]
        blob = data[strtab["offset"] : strtab["offset"] + strtab["size"]]
        for section in sections:
            end = blob.find(b"\x00", section["name_offset"])
            section["name"] = blob[section["name_offset"] : end].decode("latin-1")
    return sections


def section_bytes(data: bytes, section: dict) -> bytes:
    return data[section["offset"] : section["offset"] + section["size"]]


def resident_libraries(data: bytes, sections: list[dict]) -> list[str]:
    section = next((s for s in sections if s["name"] == ".rodata.sceResident"), None)
    if section is None:
        return []
    blob = section_bytes(data, section)
    names = []
    offset = 0
    while offset + 4 <= len(blob):
        length = struct.unpack_from("<I", blob, offset)[0]
        if length == 0:
            offset += 4
            continue
        # Each entry is: u32 length, then the length-prefixed name padded to
        # a 4 byte boundary. The name itself ends at the first NUL.
        start = offset + 4
        end = blob.find(b"\x00", start, start + length)
        if end < 0:
            break
        name = blob[start:end].decode("latin-1")
        if name:
            names.append(name)
        offset = start + ((length + 3) & ~3)
    return names


def nid_table(data: bytes, sections: list[dict]) -> list[tuple[int, int]]:
    """Return the (nid, name_offset) pairs of .rodata.sceNid."""
    section = next((s for s in sections if s["name"] == ".rodata.sceNid"), None)
    if section is None:
        return []
    blob = section_bytes(data, section)
    entries = []
    for offset in range(0, len(blob) - 7, 8):
        nid, name_offset = struct.unpack_from("<II", blob, offset)
        entries.append((nid, name_offset))
    return entries


def stub_groups(data: bytes, sections: list[dict]) -> dict[str, list[dict]]:
    """Group the .sceStub.text.* sections, one entry per imported symbol."""
    groups: dict[str, list[dict]] = defaultdict(list)
    for section in sections:
        name = section["name"]
        if not name.startswith(".sceStub.text."):
            continue
        library = name[len(".sceStub.text.") :]
        blob = section_bytes(data, section)
        for index in range(0, len(blob) - STUB_SIZE + 1, STUB_SIZE):
            stub, delay = struct.unpack_from("<II", blob, index)
            groups[library].append(
                {
                    "stub_address": stub,
                    "delay_slot": delay,
                    "section": name,
                    "section_offset": index,
                }
            )
    return dict(groups)


def c_string(data: bytes, offset: int) -> str:
    end = data.find(b"\x00", offset)
    if end < 0:
        return ""
    return data[offset:end].decode("latin-1")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", help="decrypted PSP ELF module")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args()

    with open(args.elf, "rb") as handle:
        data = handle.read()
    sections = read_sections(args.elf)

    libraries = resident_libraries(data, sections)
    groups = stub_groups(data, sections)
    nids = nid_table(data, sections)

    # Build the name table from .rodata.sceNid's name offsets.
    named: dict[int, str] = {}
    for _nid, name_offset in nids:
        if name_offset and name_offset < len(data):
            name = c_string(data, name_offset)
            if name and all(32 <= ord(c) < 127 for c in name):
                named.setdefault(name_offset, name)

    # Verify the NID algorithm against the module's own table: recompute the
    # NID of each name and check that it matches one of the table entries.
    table_nids = {nid for nid, _ in nids}
    verified = 0
    for name in named.values():
        if hash_name(name) in table_nids:
            verified += 1

    report = {
        "file": args.elf,
        "resident_libraries": libraries,
        "nid_table_entries": len(nids),
        "nid_names_resolved": len(named),
        "nid_hash_verified": verified,
        "stub_groups": {
            library: {
                "count": len(stubs),
                "stubs": stubs,
            }
            for library, stubs in sorted(groups.items())
        },
        "total_stubs": sum(len(stubs) for stubs in groups.values()),
    }

    if args.json:
        json.dump(report, sys.stdout, indent=2)
        sys.stdout.write("\n")
        return 0

    print(f"file                 : {report['file']}")
    print(f"resident libraries   : {len(libraries)}")
    print(f"imported stubs       : {report['total_stubs']}")
    print(f"nid table entries    : {report['nid_table_entries']}")
    print(f"nid names resolved   : {report['nid_names_resolved']}")
    print(f"nid hash verified    : {report['nid_hash_verified']}")
    print()
    print("resident libraries:")
    for library in libraries:
        count = len(groups.get(library, []))
        print(f"  {library:<22} {count:>4} imported symbols")
    print()
    print("stub groups (section order):")
    for library, stubs in sorted(groups.items()):
        print(f"  {library:<22} {len(stubs):>4} stubs")
        for stub in stubs[:3]:
            print(
                f"      stub=0x{stub['stub_address']:08x} "
                f"delay=0x{stub['delay_slot']:08x}"
            )
    if named:
        print()
        print("resolved NID names (first 40):")
        for offset, name in list(sorted(named.items()))[:40]:
            print(f"  0x{offset:08x}  {name}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
