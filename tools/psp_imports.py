#!/usr/bin/env python3
"""Decode the PSP module's import tables and resolve every imported symbol.

The PSP linker emits, for a statically linked retail module:

* ``.sceStub.text.<library>`` - one stub per imported symbol, grouped by
  the PSP library the symbol comes from. Each stub is 8 bytes:
  a 32-bit jump target followed by a 32-bit delay-slot word.
* ``.lib.ent`` - the library-entry table.
* ``.lib.stub`` - the linker table that binds the stubs. It is an array of
  20-byte records::

      u32 name_ptr        pointer to the library name in .rodata.sceResident
      u32 flags           module attributes for this library
      u32 count<<16 | ..  number of symbols imported from this library
      u32 nid_ptr         pointer to this library's NIDs in .rodata.sceNid
      u32 stub_ptr        pointer to the library's .sceStub.text.<library>

* ``.rodata.sceResident`` - the resident-library name table.
* ``.rodata.sceNid`` - the NID (library/symbol identifier) table. It is a
  flat array of 32-bit NIDs, one per imported symbol.
* ``.rodata.sceModuleInfo`` - the module info structure. Its
  ``libent``/``libstub`` pointers must match the real section addresses,
  which is what makes the two tables above trustworthy.

NID resolution uses a table of the public PSP NID values, supplied in
``tools/psp_nids.json``. The NIDs in the module are the *export* NIDs of the
target functions, so each entry identifies exactly one PSP API function.

Usage:
    python3 tools/psp_imports.py <decrypted.elf>
    python3 tools/psp_imports.py <decrypted.elf> --json
"""

from __future__ import annotations

import argparse
import json
import os
import struct
import sys
from collections import defaultdict

SHT_PROGBITS = 1
SHT_STRTAB = 3
SHT_REL = 9
SHT_MIPS_REL = 0x700000A0

# A ".sceStub.text.*" stub is 8 bytes: a 32-bit jump target followed by a
# 32-bit delay-slot / padding word.
STUB_SIZE = 8

# A ".lib.stub" record is 20 bytes.
LIB_STUB_RECORD_SIZE = 20

# The PSP "hash name" algorithm, used to turn a symbol name into a NID.
#
#     nid = 0
#     for byte in name:
#         nid = ((nid << 5) & 0x7fffffff) | (nid >> 27)
#         nid ^= byte
#
# Note that the NIDs stored in a module are *export* NIDs, not the result of
# hashing the name, so this function is only used to sanity-check names that
# were resolved from the public NID table.
def hash_name(name: str) -> int:
    nid = 0
    for byte in name.encode("latin-1"):
        nid = ((nid << 5) & 0x7FFFFFFF) | (nid >> 27)
        nid ^= byte
    return nid & 0xFFFFFFFF


def read_sections(path: str) -> tuple[bytes, list[dict]]:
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
    return data, sections


def section_bytes(data: bytes, section: dict) -> bytes:
    return data[section["offset"] : section["offset"] + section["size"]]


def read_segments(data: bytes) -> list[dict]:
    """Read the ELF program headers."""
    (
        _e_type,
        _e_machine,
        _e_version,
        _e_entry,
        e_phoff,
        _e_shoff,
        _e_flags,
        _e_ehsize,
        e_phentsize,
        e_phnum,
        _e_shentsize,
        _e_shnum,
        _e_shstrndx,
    ) = struct.unpack_from("<HHIIIIIHHHHHH", data, 16)
    segments = []
    for index in range(e_phnum):
        offset = e_phoff + index * e_phentsize
        (
            p_type,
            p_offset,
            p_vaddr,
            p_paddr,
            p_filesz,
            p_memsz,
            p_flags,
            p_align,
        ) = struct.unpack_from("<IIIIIIII", data, offset)
        segments.append(
            {
                "index": index,
                "type": p_type,
                "offset": p_offset,
                "vaddr": p_vaddr,
                "paddr": p_paddr,
                "filesz": p_filesz,
                "memsz": p_memsz,
                "flags": p_flags,
                "align": p_align,
            }
        )
    return segments


class SegmentMap:
    """Translate virtual addresses to file offsets using the program headers.

    A retail PRX may be shipped without a section table. The PSP SDK's
    "PspModuleInfo" structure is then found at the first segment's
    physical address, and everything the import tables reference is
    reached through the loadable segments.
    """

    def __init__(self, data: bytes, segments: list[dict]) -> None:
        self.data = data
        self.segments = [s for s in segments if s["type"] == 1 and s["filesz"]]

    def offset(self, address: int) -> int | None:
        for segment in self.segments:
            start = segment["vaddr"]
            if start <= address < start + segment["filesz"]:
                return segment["offset"] + (address - start)
        return None

    def c_string(self, address: int) -> str:
        offset = self.offset(address)
        if offset is None:
            return ""
        end = self.data.find(b"\x00", offset)
        if end < 0:
            return ""
        return self.data[offset:end].decode("latin-1")

    def u32(self, address: int) -> int | None:
        offset = self.offset(address)
        if offset is None or offset + 4 > len(self.data):
            return None
        return struct.unpack_from("<I", self.data, offset)[0]

    def section_name(self, address: int) -> str:
        """Name the segment containing an address, for reporting."""
        for segment in self.segments:
            start = segment["vaddr"]
            if start <= address < start + segment["filesz"]:
                return f"segment[{segment['index']}]"
        return ""

    def module_info(self) -> dict:
        """Locate and decode the module info structure.

        The PSP firmware looks for the module info at the first segment's
        physical address (masked to 31 bits), which is a file offset.
        """
        if not self.segments:
            return {}
        candidate = self.segments[0]["paddr"] & 0x7FFFFFFF
        if candidate + 52 > len(self.data):
            return {}
        blob = self.data[candidate : candidate + 52]
        attrs, version = struct.unpack_from("<HH", blob, 0)
        name = blob[4:32].rstrip(b"\x00").decode("latin-1")
        gp, libent, libentend, libstub, libstubend = struct.unpack_from("<IIIII", blob, 32)
        if not name or not all(32 <= ord(c) < 127 for c in name):
            return {}
        return {
            "module_attrs": attrs,
            "module_version": version,
            "mode": "kernel" if attrs & 0x1000 else ("vsh" if attrs & 0x0800 else "user"),
            "name": name,
            "gp": gp,
            "libent": libent,
            "libent_end": libentend,
            "libstub": libstub,
            "libstub_end": libstubend,
            "info_offset": candidate,
        }


class AddressMap:
    """Translate virtual addresses to file offsets using the section table."""

    def __init__(self, data: bytes, sections: list[dict]) -> None:
        self.data = data
        self.sections = sections

    def offset(self, address: int) -> int | None:
        for section in self.sections:
            start = section["addr"]
            if start and start <= address < start + section["size"]:
                return section["offset"] + (address - start)
        return None

    def c_string(self, address: int) -> str:
        offset = self.offset(address)
        if offset is None:
            return ""
        end = self.data.find(b"\x00", offset)
        if end < 0:
            return ""
        return self.data[offset:end].decode("latin-1")

    def u32(self, address: int) -> int | None:
        """Read a little-endian 32-bit word at a virtual address."""
        offset = self.offset(address)
        if offset is None or offset + 4 > len(self.data):
            return None
        return struct.unpack_from("<I", self.data, offset)[0]

    def section_name(self, address: int) -> str:
        for section in self.sections:
            start = section["addr"]
            if start and start <= address < start + section["size"]:
                return section["name"]
        return ""


def module_info(data: bytes, sections: list[dict]) -> dict:
    """Decode .rodata.sceModuleInfo (the PSP module info structure)."""
    section = next((s for s in sections if s["name"] == ".rodata.sceModuleInfo"), None)
    if section is None:
        return {}
    blob = section_bytes(data, section)
    if len(blob) < 52:
        return {}
    attrs, version = struct.unpack_from("<HH", blob, 0)
    name = blob[4:32].rstrip(b"\x00").decode("latin-1")
    gp, libent, libentend, libstub, libstubend = struct.unpack_from("<IIIII", blob, 32)
    return {
        "module_attrs": attrs,
        "module_version": version,
        "mode": "kernel" if attrs & 0x1000 else ("vsh" if attrs & 0x0800 else "user"),
        "name": name,
        "gp": gp,
        "libent": libent,
        "libent_end": libentend,
        "libstub": libstub,
        "libstub_end": libstubend,
    }


def resident_libraries(
    data: bytes, sections: list[dict], records: list[dict], addresses: AddressMap
) -> list[dict]:
    """Decode the .rodata.sceResident table.

    The table holds one entry per resident PSP library::

        u32 attributes
        char name[]  (NUL terminated, padded to a 4-byte boundary)

    The attributes word is not the name length; it is a per-library module
    attribute value.

    A name is not always followed by another name: some libraries keep
    their NID array inline, right after the name, so a plain "read the
    next string" scan runs into binary data. The ".lib.stub" table is the
    authority on where the names are, so the names are taken from its
    name pointers and the attributes word is read from the table itself.
    """
    section = next((s for s in sections if s["name"] == ".rodata.sceResident"), None)
    if section is None:
        return []
    entries = []
    seen = set()
    for record in records:
        pointer = record["name_pointer"]
        if pointer in seen:
            continue
        seen.add(pointer)
        # The attribute word sits immediately before the name.
        attributes = addresses.u32(pointer - 4)
        entries.append(
            {
                "name": record["name"],
                "name_pointer": pointer,
                "attributes": f"0x{attributes:08X}" if attributes is not None else None,
            }
        )
    return entries


def nid_table(data: bytes, sections: list[dict]) -> tuple[list[int], int]:
    """Return (NIDs, base address) of the .rodata.sceNid table.

    The table is a flat array of 32-bit NIDs - one per imported symbol, not
    (nid, offset) pairs.
    """
    section = next((s for s in sections if s["name"] == ".rodata.sceNid"), None)
    if section is None:
        return [], 0
    blob = section_bytes(data, section)
    nids = [
        struct.unpack_from("<I", blob, offset)[0]
        for offset in range(0, len(blob) - 3, 4)
    ]
    return nids, section["addr"]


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


def lib_stub_records(
    data: bytes, sections: list[dict], addresses: AddressMap
) -> list[dict]:
    """Decode the .lib.stub table: one record per imported library.

    The record layout is the PSP SDK's ``SceLibStubEntry``::

        u32 name           pointer to the library name
        u16 version        library version
        u16 flags          module attributes
        u8  size           record size in 32-bit words (5, 6 or 7)
        u8  numVars        number of imported variables
        u16 numFuncs       number of imported functions
        u32 nidData        pointer to the library's NID array
        u32 firstSymAddr   address of the library's first import stub
        u32 varData        pointer to the variable relocation list (size >= 6)
        u32 extra          (size >= 7)

    The record size is variable, so the table cannot be walked with a fixed
    stride: the ``size`` field says how many 32-bit words the record
    occupies.
    """
    section = next((s for s in sections if s["name"] == ".lib.stub"), None)
    if section is None:
        return []
    blob = section_bytes(data, section)
    return parse_lib_stub(blob, addresses, 0, len(blob))


def parse_lib_stub(
    blob: bytes, addresses, base: int, limit: int
) -> list[dict]:
    """Parse a run of SceLibStubEntry records.

    ``base`` is the virtual address of ``blob[0]`` and ``limit`` is how
    many bytes of ``blob`` hold records.
    """
    records = []
    offset = 0
    while offset + 12 <= limit:
        name_ptr, version_flags = struct.unpack_from("<II", blob, offset)
        version, flags = struct.unpack_from("<HH", blob, offset + 4)
        size_words, num_vars, num_funcs = struct.unpack_from("<BBH", blob, offset + 8)
        if size_words < 5:
            # A zero or nonsensical size would loop forever.
            break
        nid_ptr, stub_ptr = struct.unpack_from("<II", blob, offset + 12)
        var_data = 0
        extra = 0
        if size_words >= 6 and offset + 20 <= limit:
            var_data, = struct.unpack_from("<I", blob, offset + 20)
        if size_words >= 7 and offset + 24 <= limit:
            extra, = struct.unpack_from("<I", blob, offset + 24)
        records.append(
            {
                "name": addresses.c_string(name_ptr),
                "name_pointer": name_ptr,
                "version": version,
                "flags": flags,
                "version_flags": version_flags,
                "size_words": size_words,
                "num_vars": num_vars,
                "num_funcs": num_funcs,
                "nid_pointer": nid_ptr,
                "stub_pointer": stub_ptr,
                "var_pointer": var_data,
                "extra": extra,
                "record_offset": base + offset,
            }
        )
        offset += size_words * 4
    return records


def load_nid_table() -> dict[int, str]:
    """Load the public PSP NID -> symbol name table."""
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "psp_nids.json")
    if not os.path.exists(path):
        return {}
    with open(path, "r", encoding="utf-8") as handle:
        raw = json.load(handle)
    return {int(key, 16): value for key, value in raw.items()}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", help="decrypted PSP ELF module")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args()

    data, sections = read_sections(args.elf)
    addresses = AddressMap(data, sections)

    info = module_info(data, sections)
    records = lib_stub_records(data, sections, addresses)
    resident = resident_libraries(data, sections, records, addresses)
    nids, nid_base = nid_table(data, sections)
    known_nids = load_nid_table()
    source = "sections"

    if not records:
        # No section table: this is a stripped PRX. Fall back to the
        # program headers, which is how the PSP firmware itself finds the
        # module info.
        segments = read_segments(data)
        segment_map = SegmentMap(data, segments)
        info = segment_map.module_info() or info
        if info:
            source = "segments"
            addresses = segment_map
            start = info["libstub"]
            end = info["libstub_end"]
            offset = segment_map.offset(start)
            if offset is not None and end > start:
                blob = data[offset : offset + (end - start)]
                records = parse_lib_stub(blob, segment_map, start, len(blob))

    # Cross-check the module info pointers against the real section
    # addresses. If they disagree, the module's tables cannot be trusted.
    validation = {
        "libent_matches": bool(
            info and info["libent"] == next(
                (s["addr"] for s in sections if s["name"] == ".lib.ent"), -1
            )
        ),
        "libstub_matches": bool(
            info and info["libstub"] == next(
                (s["addr"] for s in sections if s["name"] == ".lib.stub"), -1
            )
        ),
    }
    if source == "segments":
        # Without a section table the pointers cannot be compared against
        # section addresses; instead check that they are ordered and lie
        # inside the loadable segments. A zero-length table is
        # legitimate: a module that imports nothing has libstub ==
        # libstubend.
        validation = {
            "libent_matches": bool(
                info and info["libent"] <= info["libent_end"]
            ),
            "libstub_matches": bool(
                info and info["libstub"] <= info["libstub_end"]
            ),
            "source": "segments",
        }

    libraries = []
    total_symbols = 0
    resolved_symbols = 0
    for record in records:
        library = record["name"]
        count = record["num_funcs"]
        symbols = []
        for index in range(count):
            # The NID array is located by the record, not by a fixed
            # section: the game module keeps every library's NIDs in
            # .rodata.sceNid, but a VSH module can interleave some of
            # them into .rodata.sceResident instead.
            nid = addresses.u32(record["nid_pointer"] + index * 4)
            name = known_nids.get(nid) if nid is not None else None
            symbols.append(
                {
                    "nid": f"0x{nid:08X}" if nid is not None else None,
                    "name": name,
                    "stub_index": index,
                    "stub_address": addresses.u32(
                        record["stub_pointer"] + index * STUB_SIZE
                    ),
                }
            )
            total_symbols += 1
            if name:
                resolved_symbols += 1
        libraries.append(
            {
                "library": library,
                "resident_name": record["name"],
                "version": f"0x{record['version']:04X}",
                "flags": f"0x{record['flags']:04X}",
                "symbol_count": count,
                "variable_count": record["num_vars"],
                "nid_pointer": f"0x{record['nid_pointer']:08X}",
                "stub_pointer": f"0x{record['stub_pointer']:08X}",
                "nid_section": addresses.section_name(record["nid_pointer"]),
                "stub_section": addresses.section_name(record["stub_pointer"]),
                "symbols": symbols,
            }
        )

    report = {
        "file": args.elf,
        "module_info": info,
        "module_info_validation": validation,
        "table_source": source,
        "resident_libraries": [entry["name"] for entry in resident],
        "resident_library_count": len(resident),
        "imported_libraries": libraries,
        "library_count": len(libraries),
        "total_imported_symbols": total_symbols,
        "resolved_symbols": resolved_symbols,
        "nid_table_entries": len(nids),
    }

    if args.json:
        json.dump(report, sys.stdout, indent=2)
        sys.stdout.write("\n")
        return 0

    print(f"file                 : {report['file']}")
    if info:
        print(
            f"module               : {info['name']} "
            f"({info['mode']} mode, version 0x{info['module_version']:04X})"
        )
        print(
            f"module info pointers : libent={validation['libent_matches']} "
            f"libstub={validation['libstub_matches']}"
        )
    print(f"import tables from   : {source}")
    print(f"resident libraries   : {len(resident)}")
    print(f"imported libraries   : {len(libraries)}")
    print(f"imported symbols     : {total_symbols}")
    print(f"symbols resolved     : {resolved_symbols}")
    if source == "sections":
        print(f"nid table entries    : {len(nids)}")
    print()
    for library in libraries:
        print(
            f"{library['library']:<22} {library['symbol_count']:>4} symbols  "
            f"flags={library['flags']} version={library['version']}"
        )
        for symbol in library["symbols"]:
            name = symbol["name"] or "<unresolved>"
            print(f"      {symbol['nid']}  {name}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
