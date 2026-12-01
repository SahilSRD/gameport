#!/usr/bin/env python3
"""Static inventory of the decrypted PSP game module.

Reads the ELF section/program headers and the relocation tables of a
decrypted PSP module and reports, without running any code:

* the module's layout (segments, sections, ABI declarations),
* the imported PSP libraries and their NIDs / stub groups,
* the relocation entries, grouped by target section, which reveal the
  module's references into data and into the PSP kernel stubs,
* the printable strings in .rodata, grouped by category.

This complements REA/Ghidra decompilation: the relocation table is the
most reliable ground truth for "what does this module call", and it is
readable without a decompiler.

Usage:
    python3 tools/psp_module_inventory.py <decrypted.elf> [--strings]
"""

from __future__ import annotations

import argparse
import json
import struct
import sys
from collections import defaultdict

SHT_PROGBITS = 1
SHT_STRTAB = 3
SHT_RELA = 4
SHT_NOBITS = 8
SHT_REL = 9
SHT_MIPS_ABIFLAGS = 0x7000002A
SHT_LOPROC = 0x70000000

# The PSP SDK emits relocations in SHT_MIPS_REL sections (0x700000a0), not in
# the generic SHT_REL (9) sections that a stock MIPS toolchain produces. A
# decoder that only accepts SHT_REL therefore sees no relocations at all in a
# retail PSP module.
SHT_MIPS_REL = 0x700000A0
SHT_MIPS_RELA = 0x700000A1
RELOCATION_SECTION_TYPES = (SHT_REL, SHT_RELA, SHT_MIPS_REL, SHT_MIPS_RELA)

PT_LOAD = 1

R_MIPS_32 = 2
R_MIPS_26 = 4
R_MIPS_HI16 = 5
R_MIPS_LO16 = 6
R_MIPS_GPREL16 = 7

REL_NAMES = {
    R_MIPS_32: "R_MIPS_32",
    R_MIPS_26: "R_MIPS_26",
    R_MIPS_HI16: "R_MIPS_HI16",
    R_MIPS_LO16: "R_MIPS_LO16",
    R_MIPS_GPREL16: "R_MIPS_GPREL16",
}

PSP_LIB_NAMES = {
    "sceGe_user": "Graphics Engine (sceGe)",
    "sceDisplay": "Display (sceDisplay)",
    "sceCtrl": "Controller (sceCtrl)",
    "sceMpeg": "MPEG (sceMpeg)",
    "scePsmfPlayer": "PSMF video player (scePsmfPlayer)",
    "sceAtrac3plus": "ATRAC3+ audio (sceAtrac3plus)",
    "sceAudio": "Audio output (sceAudio)",
    "sceRtc": "Real-time clock (sceRtc)",
    "sceUmdUser": "UMD (sceUmdUser)",
    "sceUtility": "Utility (sceUtility)",
    "sceUsb": "USB (sceUsb)",
    "scePower": "Power (scePower)",
    "sceImpose": "Impose / dialogs (sceImpose)",
    "sceSasCore": "SAS audio engine (sceSasCore)",
    "IoFileMgrForUser": "File I/O (IoFileMgrForUser)",
    "Kernel_Library": "Kernel services (Kernel_Library)",
    "LoadExecForUser": "Module loading (LoadExecForUser)",
    "ModuleMgrForUser": "Module management (ModuleMgrForUser)",
    "StdioForUser": "Standard I/O (StdioForUser)",
    "SysMemUserForUser": "Memory allocation (SysMemUserForUser)",
    "ThreadManForUser": "Threads and semaphores (ThreadManForUser)",
    "UtilsForUser": "Utility routines (UtilsForUser)",
    "sceSuspendForUser": "Power ticks (sceSuspendForUser)",
}


class Elf32:
    """Minimal little-endian ELF32 reader."""

    def __init__(self, path: str) -> None:
        with open(path, "rb") as handle:
            self.data = handle.read()
        self.path = path
        if self.data[:4] != b"\x7fELF":
            raise SystemExit(f"{path}: not an ELF file")
        if self.data[4] != 1:
            raise SystemExit(f"{path}: not ELF32")
        if self.data[5] != 1:
            raise SystemExit(f"{path}: not little endian")
        (
            self.e_type,
            self.e_machine,
            self.e_version,
            self.e_entry,
            self.e_phoff,
            self.e_shoff,
            self.e_flags,
            self.e_ehsize,
            self.e_phentsize,
            self.e_phnum,
            self.e_shentsize,
            self.e_shnum,
            self.e_shstrndx,
        ) = struct.unpack_from("<HHIIIIIHHHHHH", self.data, 16)
        self.sections = [self._section(i) for i in range(self.e_shnum)]

    def _section(self, index: int) -> dict:
        offset = self.e_shoff + index * self.e_shentsize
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
        ) = struct.unpack_from("<IIIIIIIIII", self.data, offset)
        return {
            "index": index,
            "name_offset": sh_name,
            "type": sh_type,
            "flags": sh_flags,
            "addr": sh_addr,
            "offset": sh_offset,
            "size": sh_size,
            "link": sh_link,
            "info": sh_info,
            "addralign": sh_addralign,
            "entsize": sh_entsize,
            "name": "",
        }

    def resolve_names(self) -> None:
        if self.e_shstrndx >= len(self.sections):
            return
        strtab = self.sections[self.e_shstrndx]
        blob = self.data[strtab["offset"] : strtab["offset"] + strtab["size"]]
        for section in self.sections:
            end = blob.find(b"\x00", section["name_offset"])
            section["name"] = blob[section["name_offset"] : end].decode("latin-1")

    def segment(self, index: int) -> dict:
        offset = self.e_phoff + index * self.e_phentsize
        p_type, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_flags, p_align = struct.unpack_from(
            "<IIIIIIII", self.data, offset
        )
        return {
            "type": p_type,
            "offset": p_offset,
            "vaddr": p_vaddr,
            "filesz": p_filesz,
            "memsz": p_memsz,
            "flags": p_flags,
            "align": p_align,
        }

    def section_data(self, section: dict) -> bytes:
        if section["type"] == SHT_NOBITS:
            return b""
        return self.data[section["offset"] : section["offset"] + section["size"]]

    def section_name(self, address: int) -> str:
        """Return the name of the section containing a virtual address."""
        for section in self.sections:
            start = section["addr"]
            if start and start <= address < start + section["size"]:
                return section["name"]
        return ""

    def section_containing(self, address: int) -> dict | None:
        """Return the section containing a virtual address, or None."""
        for section in self.sections:
            start = section["addr"]
            if start and start <= address < start + section["size"]:
                return section
        return None

    def file_offset(self, address: int) -> int | None:
        """Translate a virtual address into a file offset."""
        section = self.section_containing(address)
        if section is None:
            return None
        return section["offset"] + (address - section["addr"])

    def c_string(self, address: int) -> str:
        """Read a NUL-terminated string at a virtual address."""
        for section in self.sections:
            start = section["addr"]
            if not start or not (start <= address < start + section["size"]):
                continue
            offset = section["offset"] + (address - start)
            end = self.data.find(b"\x00", offset)
            if end < 0:
                return ""
            return self.data[offset:end].decode("latin-1")
        return ""


def mips_abi_flags(elf: Elf32) -> dict | None:
    for section in elf.sections:
        if section["type"] != SHT_MIPS_ABIFLAGS:
            continue
        blob = elf.section_data(section)
        if len(blob) < 24:
            return None
        version, isa_level, isa_revision, gpr_size, cpr1_size, cpr2_size, fp_abi = struct.unpack_from(
            "<BBBBBBBB", blob, 0
        )
        isa_extension, ases, flags1, flags2 = struct.unpack_from("<BBBB", blob, 8)
        return {
            "version": version,
            "isa_level": isa_level,
            "isa_revision": isa_revision,
            "gpr_size": gpr_size,
            "cpr1_size": cpr1_size,
            "cpr2_size": cpr2_size,
            "fp_abi": fp_abi,
            "isa_extension": isa_extension,
            "ases": ases,
            "flags1": flags1,
            "flags2": flags2,
        }
    return None


# A ".sceStub.text.*" stub is 8 bytes: a 32-bit jump target followed by a
# 32-bit delay-slot / padding word.
STUB_SIZE = 8

# A ".lib.stub" record is the PSP SDK's SceLibStubEntry. The record size is
# variable - the "size" field says how many 32-bit words it occupies - so
# the table cannot be walked with a fixed stride.
LIB_STUB_RECORD_SIZE = 20


def imported_libraries(elf: Elf32) -> list[dict]:
    """Group the imported symbols by PSP library.

    The ".lib.stub" table is the authority. Its records are the PSP SDK's
    SceLibStubEntry::

        u32 name           pointer to the library name
        u16 version        library version
        u16 flags          module attributes
        u8  size           record size in 32-bit words (5, 6 or 7)
        u8  numVars        number of imported variables
        u16 numFuncs       number of imported functions
        u32 nidData        pointer to the library's NID array
        u32 firstSymAddr   address of the library's first import stub

    The record size is variable, so the table cannot be walked with a
    fixed stride.

    Each record's stubs live at "firstSymAddr + i * 8". A module may put
    them in one section per library (".sceStub.text.sceGe_user") or in a
    single combined ".sceStub.text" section, so the grouping follows the
    record's pointer rather than the section name.
    """
    groups: dict[str, dict] = {}
    lib_stub = next((s for s in elf.sections if s["name"] == ".lib.stub"), None)
    if lib_stub is not None:
        blob = elf.section_data(lib_stub)
        offset = 0
        while offset + 12 <= len(blob):
            name_ptr, version_flags = struct.unpack_from("<II", blob, offset)
            version, flags = struct.unpack_from("<HH", blob, offset + 4)
            size_words, num_vars, num_funcs = struct.unpack_from("<BBH", blob, offset + 8)
            if size_words < 5:
                break
            nid_ptr, stub_ptr = struct.unpack_from("<II", blob, offset + 12)
            library = elf.c_string(name_ptr)
            entry = groups.setdefault(
                library,
                {
                    "library": library,
                    "section": elf.section_name(stub_ptr),
                    "bytes": 0,
                    "stubs": 0,
                    "stub_list": [],
                    "flags": None,
                },
            )
            entry["version"] = f"0x{version:04X}"
            entry["flags"] = f"0x{flags:04X}"
            entry["version_flags"] = f"0x{version_flags:08X}"
            entry["symbol_count"] = num_funcs
            entry["variable_count"] = num_vars
            entry["nid_pointer"] = f"0x{nid_ptr:08X}"
            entry["stub_pointer"] = f"0x{stub_ptr:08X}"
            # Read this library's stubs from the address the record gives.
            for index in range(num_funcs):
                address = stub_ptr + index * STUB_SIZE
                section = elf.section_containing(address)
                if section is None:
                    continue
                file_offset = elf.file_offset(address)
                if file_offset is None or file_offset + STUB_SIZE > len(elf.data):
                    continue
                stub, delay = struct.unpack_from("<II", elf.data, file_offset)
                entry["stub_list"].append(
                    {"stub_address": stub, "delay_slot": delay, "at": f"0x{address:08X}"}
                )
                entry["bytes"] += STUB_SIZE
                entry["stubs"] += 1
            offset += size_words * 4
    else:
        # No ".lib.stub" table: fall back to the stub sections themselves.
        for section in elf.sections:
            name = section["name"]
            if name != ".sceStub.text" and not name.startswith(".sceStub.text."):
                continue
            library = name[len(".sceStub.text.") :] if name != ".sceStub.text" else ""
            blob = elf.section_data(section)
            entry = groups.setdefault(
                library,
                {
                    "library": library,
                    "section": name,
                    "bytes": 0,
                    "stubs": 0,
                    "stub_list": [],
                    "flags": None,
                },
            )
            for i in range(0, len(blob) - STUB_SIZE + 1, STUB_SIZE):
                stub, delay = struct.unpack_from("<II", blob, i)
                entry["stub_list"].append(
                    {"stub_address": stub, "delay_slot": delay, "at": f"0x{section['addr'] + i:08X}"}
                )
            entry["bytes"] += len(blob)
            entry["stubs"] += len(entry["stub_list"]) - entry["stubs"]

    for entry in groups.values():
        entry.setdefault("symbol_count", entry["stubs"])
        entry["description"] = PSP_LIB_NAMES.get(entry["library"], "unknown PSP library")
    return sorted(groups.values(), key=lambda item: item["library"])


def relocations(elf: Elf32) -> dict:
    """Collect REL entries per target section.

    PSP modules place their relocations in SHT_MIPS_REL sections
    (0x700000a0) whose entries are 8 bytes: a 32-bit offset followed by a
    32-bit info word.

    The info word is laid out as in the generic MIPS ABI:
        bits  0..7   relocation type
        bits  8..31  symbol index
    Verified against the retail EBOOT: only 9 distinct info values occur,
    and every one of them decomposes into a known MIPS type (2, 4, 5, 6) in
    the low byte with the remainder carrying the symbol index.

    The offset is the *absolute* virtual address of the relocated word, so it
    is reported both raw and relative to the start of the target section.
    """
    by_section: dict[str, list[dict]] = defaultdict(list)
    totals: dict[str, int] = defaultdict(int)
    for section in elf.sections:
        if section["type"] not in RELOCATION_SECTION_TYPES:
            continue
        # A RELA entry carries an explicit addend and is 12 bytes wide.
        rela = section["type"] in (SHT_RELA, SHT_MIPS_RELA)
        entry_size = 12 if rela else 8
        blob = elf.section_data(section)
        target = elf.sections[section["info"]]["name"] if section["info"] < len(elf.sections) else "?"
        target_addr = (
            elf.sections[section["info"]]["addr"] if section["info"] < len(elf.sections) else 0
        )
        for i in range(0, len(blob) - (entry_size - 1), entry_size):
            r_offset, r_info = struct.unpack_from("<II", blob, i)
            addend = struct.unpack_from("<i", blob, i + 8)[0] if rela else None
            sym = r_info >> 8
            rtype = r_info & 0xFF
            type_name = REL_NAMES.get(rtype, f"R_MIPS_{rtype}")
            entry = {
                "offset": r_offset,
                "offset_relative": r_offset - target_addr,
                "symbol_index": sym,
                "type": rtype,
                "type_name": type_name,
            }
            if addend is not None:
                entry["addend"] = addend
            by_section[target].append(entry)
            totals[type_name] += 1
    return {"by_section": dict(by_section), "totals": dict(totals)}


def module_info(elf: Elf32) -> dict | None:
    """Parse .rodata.sceModuleInfo into a table of imported modules.

    The PSP module info structure is a sequence of
        u32 modname offset, u32 stub table offset, u32 tls offset
    terminated by a zero word, followed by the string pool.
    """
    section = next((s for s in elf.sections if s["name"] == ".rodata.sceModuleInfo"), None)
    if section is None:
        return None
    blob = elf.section_data(section)
    entries = []
    for i in range(0, len(blob) - 11, 12):
        name_off, stub_off, tls_off = struct.unpack_from("<III", blob, i)
        if name_off == 0 and stub_off == 0 and tls_off == 0:
            break
        if name_off >= len(blob):
            break
        end = blob.find(b"\x00", name_off)
        name = blob[name_off:end].decode("latin-1")
        entries.append({"module": name, "stub_table_offset": stub_off, "tls_offset": tls_off})
    return {"entries": entries}


def strings(elf: Elf32, section_name: str = ".rodata") -> list[str]:
    section = next((s for s in elf.sections if s["name"] == section_name), None)
    if section is None:
        return []
    blob = elf.section_data(section)
    found: list[str] = []
    current = bytearray()
    start = 0
    for index, byte in enumerate(blob):
        if 0x20 <= byte < 0x7F:
            if not current:
                start = index
            current.append(byte)
            continue
        if len(current) >= 5:
            found.append(current.decode("latin-1"))
        current = bytearray()
    if len(current) >= 5:
        found.append(current.decode("latin-1"))
    return found


def categorise(values: list[str]) -> dict[str, list[str]]:
    buckets: dict[str, list[str]] = defaultdict(list)
    for value in values:
        lower = value.lower()
        if lower.endswith((".png", ".jpg", ".wav", ".mpg", ".pmf", ".at3", ".bin", ".gao", ".sbao", ".bao")):
            buckets["asset-paths"].append(value)
        elif "disc0:" in lower or lower.startswith("game:") or lower.endswith(".prx"):
            buckets["module-paths"].append(value)
        elif "%" in value or value.startswith("Could"):
            buckets["diagnostics"].append(value)
        elif lower.startswith("sce") or "sce" in lower and lower.islower():
            buckets["psp-api"].append(value)
        else:
            buckets["other"].append(value)
    return dict(buckets)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", help="decrypted PSP ELF module")
    parser.add_argument("--strings", action="store_true", help="include the string inventory")
    parser.add_argument("--json", action="store_true", help="emit the whole report as JSON")
    args = parser.parse_args()

    elf = Elf32(args.elf)
    elf.resolve_names()

    libraries = imported_libraries(elf)
    relocs = relocations(elf)
    module = module_info(elf)
    abi = mips_abi_flags(elf)

    report = {
        "file": args.elf,
        "size": len(elf.data),
        "elf": {
            "type": elf.e_type,
            "machine": elf.e_machine,
            "entry": elf.e_entry,
            "flags": elf.e_flags,
            "phnum": elf.e_phnum,
            "shnum": elf.e_shnum,
            "mips_abi_flags": abi,
        },
        "segments": [elf.segment(i) for i in range(elf.e_phnum)],
        "sections": [
            {
                "index": s["index"],
                "name": s["name"],
                "type": s["type"],
                "addr": s["addr"],
                "offset": s["offset"],
                "size": s["size"],
                "flags": s["flags"],
            }
            for s in elf.sections
        ],
        "imported_libraries": libraries,
        "module_info": module,
        "relocations": {
            "totals": relocs["totals"],
            "per_target_section": {
                name: {
                    "count": len(items),
                    "type_counts": {
                        type_name: sum(1 for item in items if item["type_name"] == type_name)
                        for type_name in sorted({item["type_name"] for item in items})
                    },
                }
                for name, items in sorted(relocs["by_section"].items())
            },
        },
    }

    if args.strings:
        report["strings"] = categorise(strings(elf))

    if args.json:
        json.dump(report, sys.stdout, indent=2)
        sys.stdout.write("\n")
        return 0

    elf_report = report["elf"]
    print(f"file            : {report['file']}")
    print(f"size            : {report['size']} bytes")
    print(f"e_type          : 0x{elf_report['type']:04x}")
    print(f"e_flags         : 0x{elf_report['flags']:08x}")
    print(f"entry           : 0x{elf_report['entry']:08x}")
    print(f"segments        : {elf_report['phnum']}   sections: {elf_report['shnum']}")
    if abi:
        print(
            "mips abi flags  : isa={isa_level} rev={isa_revision} gpr={gpr_size} "
            "fp_abi={fp_abi} flags1={flags1}".format(**abi)
        )
    print()
    print("segments:")
    for index, segment in enumerate(report["segments"]):
        print(
            f"  [{index}] type=0x{segment['type']:08x} off=0x{segment['offset']:08x} "
            f"vaddr=0x{segment['vaddr']:08x} filesz=0x{segment['filesz']:08x} "
            f"memsz=0x{segment['memsz']:08x} flags={segment['flags']}"
        )
    print()
    print("imported PSP libraries:")
    total_symbols = 0
    for entry in libraries:
        total_symbols += entry["symbol_count"]
        flags = entry["flags"] or "-"
        version = entry.get("version") or "-"
        print(
            f"  {entry['library']:<18} {entry['symbol_count']:>4} symbols  "
            f"0x{entry['bytes']:>6x} bytes  version={version} flags={flags:<8} "
            f"{entry['description']}"
        )
    print(f"  {'TOTAL':<18} {total_symbols:>4} symbols")
    print()
    print("relocations by target section:")
    for name, info in report["relocations"]["per_target_section"].items():
        types = ", ".join(f"{k}={v}" for k, v in info["type_counts"].items())
        print(f"  {name:<28} {info['count']:>6}  ({types})")
    print()
    print("relocation type totals:")
    for name, count in sorted(report["relocations"]["totals"].items(), key=lambda kv: -kv[1]):
        print(f"  {name:<16} {count:>6}")
    if module:
        print()
        print("module info (imported modules):")
        for entry in module["entries"]:
            print(f"  {entry['module']:<24} stubs@0x{entry['stub_table_offset']:08x}")

    if args.strings:
        print()
        for category, values in sorted(report["strings"].items()):
            print(f"strings [{category}] ({len(values)}):")
            for value in values[:80]:
                print(f"  {value}")
            if len(values) > 80:
                print(f"  ... {len(values) - 80} more")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
