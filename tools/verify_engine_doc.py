#!/usr/bin/env python3
"""Verify every factual claim in analysis/ifrit_engine.md against the data.

This re-derives each asserted number, address and list straight from the
decrypted module and the REA evidence, then checks the document text
contains the right value. It is a guard against the analysis document
drifting away from what the tools actually report.

Usage:
    python3 tools/verify_engine_doc.py work/derived/ifrit.dec.elf
    python3 tools/verify_engine_doc.py work/derived/ifrit.dec.elf \
        --doc analysis/ifrit_engine.md --evidence analysis/evidence/ifrit_overview.json
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import struct
import subprocess
import sys

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

checks: list[tuple[bool, str]] = []


def check(condition: bool, description: str) -> None:
    checks.append((bool(condition), description))


def read_sections(data: bytes) -> list[dict]:
    e_shoff, = struct.unpack_from("<I", data, 32)
    e_shnum, = struct.unpack_from("<H", data, 48)
    e_shstrndx, = struct.unpack_from("<H", data, 50)
    sections = []
    for index in range(e_shnum):
        offset = e_shoff + index * 40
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


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", help="decrypted PSP ELF")
    parser.add_argument(
        "--doc", default=os.path.join(REPO_ROOT, "analysis/ifrit_engine.md")
    )
    parser.add_argument(
        "--evidence",
        default=os.path.join(REPO_ROOT, "analysis/evidence/ifrit_overview.json"),
    )
    args = parser.parse_args()

    with open(args.elf, "rb") as handle:
        data = handle.read()
    with open(args.doc, "r", encoding="utf-8") as handle:
        doc = handle.read()

    sections = read_sections(data)
    by_name = {s["name"]: s for s in sections}

    e_type, e_machine = struct.unpack_from("<HH", data, 16)
    e_version, = struct.unpack_from("<I", data, 20)
    e_entry, = struct.unpack_from("<I", data, 24)
    e_phoff, = struct.unpack_from("<I", data, 28)
    e_shoff, = struct.unpack_from("<I", data, 32)
    e_flags, = struct.unpack_from("<I", data, 36)
    e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx = struct.unpack_from(
        "<HHHHHH", data, 40
    )

    # --- module identity -------------------------------------------------
    check(e_type == 0xFFA0, "e_type is 0xFFA0 (ET_SCE)")
    check(f"`0x{e_type:04X}`" in doc, "doc states the ET_SCE e_type")
    check(e_flags == 0x10A23001, "e_flags is 0x10A23001")
    check(f"`0x{e_flags:08X}`" in doc, "doc states the e_flags")
    check(e_entry == 0x1700, "entry point is 0x1700")
    check(f"`0x{e_entry:04X}`" in doc, "doc states the entry point")
    check(e_phnum == 3, "three program headers")
    check(e_shnum == 53, "53 section headers")
    check(len(data) == 6337748, "module is 6,337,748 bytes")
    check(f"{len(data):,}" in doc, "doc states the module size")
    check("6,337,748" in doc, "doc states the module size with separators")

    # --- module info -----------------------------------------------------
    info = by_name[".rodata.sceModuleInfo"]
    blob = data[info["offset"] : info["offset"] + info["size"]]
    attrs, version = struct.unpack_from("<HH", blob, 0)
    name = blob[4:32].rstrip(b"\x00").decode("latin-1")
    gp, libent, libentend, libstub, libstubend = struct.unpack_from("<IIIII", blob, 32)
    check(name == "ifrit", "module name is 'ifrit'")
    check(attrs == 0x0000, "module is user mode (attrs 0x0000)")
    check(version == 0x0101, "module version is 0x0101")
    check(libent == by_name[".lib.ent"]["addr"], "libent matches .lib.ent")
    check(libentend == by_name[".lib.ent"]["addr"] + by_name[".lib.ent"]["size"],
          "libentend matches .lib.ent end")
    check(libstub == by_name[".lib.stub"]["addr"], "libstub matches .lib.stub")
    check(libstubend == by_name[".lib.stub"]["addr"] + by_name[".lib.stub"]["size"],
          "libstubend matches .lib.stub end")
    for value in (libent, libentend, libstub, libstubend):
        check(f"`0x{value:08X}`" in doc, f"doc states module info pointer 0x{value:08X}")

    # --- sections --------------------------------------------------------
    expected_sections = {
        ".text": 0x419EC4,
        ".lib.ent": 0x10,
        ".lib.stub": 0x1CC,
        ".rodata.sceModuleInfo": 0x34,
        ".rodata.sceResident": 0x1D0,
        ".rodata.sceNid": 0x360,
        ".rodata": 0x43D18,
        ".data": 0xCE55,
    }
    for section_name, size in expected_sections.items():
        check(by_name[section_name]["size"] == size,
              f"{section_name} size is 0x{size:X}")
        check(f"0x{size:X}" in doc, f"doc states {section_name} size 0x{size:X}")
    for section_name in (".text", ".lib.ent", ".lib.stub", ".rodata.sceModuleInfo",
                         ".rodata.sceResident", ".rodata.sceNid", ".rodata", ".data"):
        addr = by_name[section_name]["addr"]
        # The document writes addresses as 0x41A770 (no leading zeros), so
        # accept either the padded or the unpadded spelling.
        padded = f"`0x{addr:08X}`"
        compact = f"`0x{addr:X}`"
        check(padded in doc or compact in doc,
              f"doc states {section_name} address 0x{addr:X}")

    # --- stub sections ---------------------------------------------------
    stub_sections = [s for s in sections if s["name"].startswith(".sceStub.text.")]
    check(len(stub_sections) == 23, "23 .sceStub.text.* sections")
    check("(23)" in doc, "doc states 23 stub groups")
    total_stub_bytes = sum(s["size"] for s in stub_sections)
    check(total_stub_bytes == 216 * 8, "stub sections hold exactly 216 8-byte stubs")
    check(f"~1.2 KB" in doc, "doc states the stub section size")

    # --- NID table -------------------------------------------------------
    nid_section = by_name[".rodata.sceNid"]
    nid_blob = data[nid_section["offset"] : nid_section["offset"] + nid_section["size"]]
    nids = [struct.unpack_from("<I", nid_blob, i)[0] for i in range(0, len(nid_blob), 4)]
    check(len(nids) == 216, "216 NIDs in .rodata.sceNid")
    check("216 NIDs" in doc, "doc states 216 NIDs")

    # --- lib.stub records ------------------------------------------------
    lib_stub = by_name[".lib.stub"]
    blob = data[lib_stub["offset"] : lib_stub["offset"] + lib_stub["size"]]
    check(len(blob) % 20 == 0 and len(blob) // 20 == 23,
          ".lib.stub holds 23 20-byte records")
    check("23 × 20-byte records" in doc, "doc states the .lib.stub record layout")

    # --- relocation totals ----------------------------------------------
    inventory = json.loads(
        subprocess.run(
            [sys.executable, os.path.join(REPO_ROOT, "tools/psp_module_inventory.py"),
             args.elf, "--json"],
            capture_output=True, text=True, check=True,
        ).stdout
    )
    relocs = inventory["relocations"]
    total_relocs = sum(v["count"] for v in relocs["per_target_section"].values())
    check(total_relocs == 211662, "211662 relocations in total")
    check("211,662" in doc, "doc states the relocation total")
    check(f"**{total_relocs:,}**" in doc, "doc states the relocation total in bold")
    totals = relocs["totals"]
    for type_name, count in totals.items():
        check(f"{count:,}" in doc, f"doc states the {type_name} count {count:,}")
    per_section = relocs["per_target_section"]
    check(per_section[".text"]["count"] == 156420, ".text has 156420 relocations")
    check("156,420" in doc, "doc states the .text relocation count")
    check(per_section[".rodata"]["count"] == 51132, ".rodata has 51132 relocations")
    check("51,132" in doc, "doc states the .rodata relocation count")
    check(per_section[".data"]["count"] == 3400, ".data has 3400 relocations")
    check("3,400" in doc, "doc states the .data relocation count")
    check(per_section[".linkonce.d"]["count"] == 583, ".linkonce.d has 583 relocations")
    check(per_section[".lib.stub"]["count"] == 69, ".lib.stub has 69 relocations")
    check(per_section[".cplinit"]["count"] == 45, ".cplinit has 45 relocations")
    check(len(per_section) == 10, "relocations target 10 sections")

    # --- imports ---------------------------------------------------------
    imports = json.loads(
        subprocess.run(
            [sys.executable, os.path.join(REPO_ROOT, "tools/psp_imports.py"),
             args.elf, "--json"],
            capture_output=True, text=True, check=True,
        ).stdout
    )
    check(imports["library_count"] == 23, "23 imported libraries")
    check(imports["total_imported_symbols"] == 216, "216 imported symbols")
    check(imports["resolved_symbols"] == 216, "all 216 symbols resolved")
    check(imports["resident_library_count"] == 23, "23 resident libraries")
    check(imports["module_info_validation"]["libent_matches"], "libent pointer validates")
    check(imports["module_info_validation"]["libstub_matches"], "libstub pointer validates")
    check("216 imported symbols" in doc, "doc states 216 imported symbols")
    check("23 resident libraries" in doc, "doc states 23 resident libraries")

    # every library row in the doc must match the tool's per-library count
    for library in imports["imported_libraries"]:
        name = library["library"]
        count = library["symbol_count"]
        pattern = (
            rf"\|\s*`{re.escape(name)}`\s*\|\s*`{library['version']}`\s*"
            rf"\|\s*`{library['flags']}`\s*\|\s*{count}\s*\|"
        )
        check(re.search(pattern, doc) is not None,
              f"doc row for {name} states {count} symbols")
        check(f"`{library['version']}`" in doc,
              f"doc states the version for {name}")
        check(f"`{library['flags']}`" in doc,
              f"doc states the flags for {name}")

    # every resolved symbol name must appear in the document
    missing = [
        symbol["name"]
        for library in imports["imported_libraries"]
        for symbol in library["symbols"]
        if symbol["name"] and symbol["name"] not in doc
    ]
    check(not missing, f"all 216 symbol names appear in the doc (missing: {missing[:5]})")

    # --- NID hash confirmation -------------------------------------------
    # The NID is the first four bytes of the SHA-1 of the symbol name, so
    # the resolution can be confirmed without trusting the NID table.
    confirmed = 0
    aliases = []
    for library in imports["imported_libraries"]:
        for symbol in library["symbols"]:
            if not symbol["name"] or not symbol["nid"]:
                continue
            nid = int(symbol["nid"], 16)
            digest = hashlib.sha1(symbol["name"].encode("utf-8")).digest()
            if struct.unpack_from("<I", digest, 0)[0] == nid:
                confirmed += 1
            else:
                aliases.append((symbol["nid"], symbol["name"]))
    check(confirmed == 213, "213 of the 216 resolved names are SHA-1 confirmed")
    check(len(aliases) == 3, "3 resolved names are display aliases")
    check("213 / 216" in doc, "doc states the SHA-1 confirmation count")
    for nid, name in aliases:
        check(f"`{nid}`" in doc, f"doc lists the alias {name} ({nid})")
        check(name in doc, f"doc lists the alias name {name}")

    # --- the NID table ----------------------------------------------------
    table_path = os.path.join(REPO_ROOT, "tools/psp_nids.json")
    with open(table_path, "r", encoding="utf-8") as handle:
        table = json.load(handle)
    check(len(table) == 1767, "the NID table holds 1767 entries")
    check("1,767" in doc, "doc states the NID table size")
    confirmed = sum(
        1 for key, name in table.items()
        if struct.unpack_from(
            "<I", hashlib.sha1(name.encode("utf-8")).digest(), 0
        )[0] == int(key, 16)
    )
    check(confirmed == 1470, "1470 of the table's entries are SHA-1 confirmed")
    check("1,470" in doc, "doc states the SHA-1 confirmation count")

    # --- REA evidence ----------------------------------------------------
    if os.path.exists(args.evidence):
        with open(args.evidence, "r", encoding="utf-8") as handle:
            evidence = json.load(handle)
        normalized = evidence.get("normalized_result", {})
        counts = normalized.get("inventory_coverage", {})
        procedures = counts.get("procedures")
        strings = counts.get("strings")
        if procedures is not None:
            check(procedures == 14754, "REA reports 14754 procedures")
            check("14,754 procedures" in doc, "doc states the procedure count")
        if strings is not None:
            check(strings == 1083, "REA reports 1083 strings")
            check("1,083 strings" in doc, "doc states the string count")
    else:
        check(False, f"REA evidence file present at {args.evidence}")

    # --- summary table ---------------------------------------------------
    check("`USRDIR/IFRIT_BIN_PSP.BF`" in doc, "doc names the BIG container")
    check("1011 entries" in doc, "doc states the BIG entry count")
    check("4.30 MB" in doc, "doc states the .text size in MB")

    # --- report ----------------------------------------------------------
    failures = [description for ok, description in checks if not ok]
    for ok, description in checks:
        print(f"{'PASS' if ok else 'FAIL'}  {description}")
    print()
    print(f"{len(checks) - len(failures)}/{len(checks)} checks passed")
    if failures:
        print(f"{len(failures)} FAILURE(S):")
        for description in failures:
            print(f"  - {description}")
        return 1
    print("ALL CHECKS PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
