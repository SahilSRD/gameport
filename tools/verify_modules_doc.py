#!/usr/bin/env python3
"""Verify the claims in analysis/psp_modules.md against the real files.

Every number, address and list in the document is re-derived from the
disc image and the decrypted modules, then checked against the document
text. Run it after changing either.

Usage:
    python3 tools/verify_modules_doc.py --iso work/iso
"""

from __future__ import annotations

import argparse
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


def imports_of(path: str) -> dict:
    result = subprocess.run(
        [sys.executable, os.path.join(REPO_ROOT, "tools/psp_imports.py"), path, "--json"],
        capture_output=True,
        text=True,
        check=True,
    )
    return json.loads(result.stdout)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", default=os.path.join(REPO_ROOT, "work/iso"))
    parser.add_argument(
        "--derived", default=os.path.join(REPO_ROOT, "work/derived")
    )
    parser.add_argument(
        "--doc", default=os.path.join(REPO_ROOT, "analysis/psp_modules.md")
    )
    args = parser.parse_args()

    with open(args.doc, "r", encoding="utf-8") as handle:
        doc = handle.read()

    game_dir = os.path.join(args.iso, "PSP_GAME")
    main_eboot = os.path.join(game_dir, "SYSDIR", "EBOOT.BIN")
    updater_eboot = os.path.join(game_dir, "SYSDIR", "UPDATE", "EBOOT.BIN")
    boot_bin = os.path.join(game_dir, "SYSDIR", "BOOT.BIN")
    psmf_prx = os.path.join(game_dir, "USRDIR", "psp", "module", "psmf.prx")
    libpsmf = os.path.join(game_dir, "USRDIR", "psp", "module", "libpsmfplayer.prx")

    # --- container headers ------------------------------------------------
    with open(main_eboot, "rb") as handle:
        main_header = handle.read(0x150)
    with open(updater_eboot, "rb") as handle:
        updater_header = handle.read(0x150)

    check(main_header[:4] == b"~PSP", "the game EBOOT is a ~PSP module")
    check(updater_header[:4] == b"~PSP", "the updater EBOOT is a ~PSP module")
    check(main_header[0x0A:0x26].rstrip(b"\x00") == b"ifrit",
          "the game module is named 'ifrit'")
    check(updater_header[0x0A:0x26].rstrip(b"\x00") == b"updater",
          "the updater module is named 'updater'")

    main_tag, = struct.unpack_from("<I", main_header, 0xD0)
    updater_tag, = struct.unpack_from("<I", updater_header, 0xD0)
    check(main_tag == 0xD91613F0, "the game module's tag is 0xD91613F0")
    check(updater_tag == 0x02000000, "the updater module's tag is 0x02000000")
    check("0xD91613F0" in doc, "doc states the game module's tag")
    check("0x02000000" in doc, "doc states the updater module's tag")
    check(main_header[0x2C:0x30] and "psp_size" in doc,
          "doc names the psp_size header field")

    # --- BOOT.BIN is a placeholder ----------------------------------------
    size = os.path.getsize(boot_bin)
    with open(boot_bin, "rb") as handle:
        zero = handle.read() == b"\x00" * size
    check(size == 6337748, "BOOT.BIN is 6,337,748 bytes")
    check(zero, "BOOT.BIN is all zeroes")
    check("6,337,748 bytes of zeroes" in doc, "doc describes BOOT.BIN as zeroes")

    # --- ~SCE wrapper -----------------------------------------------------
    with open(psmf_prx, "rb") as handle:
        sce = handle.read()
    check(sce[:4] == b"~SCE", "psmf.prx is a ~SCE module")
    header_size, = struct.unpack_from("<I", sce, 4)
    check(header_size == 0x40, "psmf.prx has a 0x40-byte ~SCE header")
    check(sce[header_size : header_size + 4] == b"~PSP",
          "a ~PSP module follows the ~SCE header")
    check("0x40-byte header" in doc, "doc states the ~SCE header size")
    check("`\"~SCE\"`" in doc or '"~SCE"' in doc, "doc names the ~SCE magic")

    # --- compression ------------------------------------------------------
    attr, comp = struct.unpack_from("<HH", sce, header_size + 4)
    check(comp & 1 == 1, "psmf.prx's ~PSP header has the compression flag")
    check("comp_attribute" in doc, "doc names the comp_attribute field")
    check("gzip" in doc.lower(), "doc mentions gzip")

    psmf_dec = os.path.join(args.derived, "psmf.dec.elf")
    if os.path.exists(psmf_dec):
        with open(psmf_dec, "rb") as handle:
            psmf_data = handle.read()
        check(len(psmf_data) == 11286, "the decrypted psmf module is 11,286 bytes")
        check(psmf_data[:4] == b"\x7fELF", "the decrypted psmf module is an ELF")
        check("11,286" in doc, "doc states the decrypted psmf size")

    # --- module summaries -------------------------------------------------
    expected = {
        "updater": (os.path.join(args.derived, "updater.dec.elf"), "vsh", 32, 158, 123),
        "psmf": (psmf_dec, "user", 0, 0, 0),
        "libpsmfplayer": (libpsmf, "user", 12, 114, 114),
    }
    for label, (path, mode, libraries, symbols, resolved) in expected.items():
        if not os.path.exists(path):
            check(False, f"{label}: {path} is present")
            continue
        report = imports_of(path)
        check(report["module_info"]["mode"] == mode,
              f"{label}: runs in {mode} mode")
        check(report["library_count"] == libraries,
              f"{label}: imports from {libraries} libraries")
        check(report["total_imported_symbols"] == symbols,
              f"{label}: imports {symbols} symbols")
        check(report["resolved_symbols"] == resolved,
              f"{label}: resolves {resolved} symbols")

    # --- the updater's specific claims ------------------------------------
    updater = imports_of(os.path.join(args.derived, "updater.dec.elf"))
    updater_libs = {lib["library"]: lib["symbol_count"]
                    for lib in updater["imported_libraries"]}
    for library, count in [
        ("ThreadManForUser", 33), ("IoFileMgrForUser", 14), ("sceReg", 12),
        ("sceGe_user", 10), ("sceAudio", 9), ("sceUmdUser", 7),
        ("scePower", 5), ("sceCtrl", 4), ("ModuleMgrForUser", 4),
        ("sceDisplay", 3), ("sceSuspendForUser", 3), ("sceNet", 2),
        ("sceNetInet", 2), ("sceNetApctl", 2), ("sceNetAdhocctl", 2),
        ("sceRtc", 2), ("UtilsForUser", 2),
    ]:
        check(updater_libs.get(library) == count,
              f"updater: {library} contributes {count} symbols")
        check(re.search(
            rf"\|\s*`{re.escape(library)}`\s*\|\s*{count}\s*\|", doc
        ) is not None, f"doc: the updater table states {library} = {count}")
    check("sceHttp" not in updater_libs, "the updater does not import sceHttp")

    # --- libpsmfplayer's specific claims ---------------------------------
    player = imports_of(libpsmf)
    player_libs = {lib["library"]: lib["symbol_count"]
                   for lib in player["imported_libraries"]}
    for library, count in [
        ("sceMpeg", 29), ("scePsmf", 14), ("sceHttp", 20),
        ("sceParseHttp", 1), ("ThreadManForUser", 26),
        ("IoFileMgrForUser", 9), ("sceUmdUser", 4), ("Kernel_Library", 6),
        ("UtilsForUser", 2), ("sceDmac", 1), ("sceNet", 1),
        ("scePspNpDrm_user", 1),
    ]:
        check(player_libs.get(library) == count,
              f"libpsmfplayer: {library} contributes {count} symbols")
        check(re.search(
            rf"\|\s*`{re.escape(library)}`\s*\|\s*\*?\*?{count}\*?\*?\s*\|", doc
        ) is not None, f"doc: the libpsmfplayer table states {library} = {count}")

    # The AVC decoder symbols are the key finding.
    mpeg_symbols = {
        symbol["name"]
        for lib in player["imported_libraries"] if lib["library"] == "sceMpeg"
        for symbol in lib["symbols"]
    }
    for name in ("sceMpegAvcDecodeYCbCr", "sceMpegAvcDecodeFlush",
                 "sceMpegAvcInitYCbCr", "sceMpegAvcQueryYCbCrSize",
                 "sceMpegAvcCsc", "sceMpegGetAvcAu", "sceMpegCreate"):
        check(name in mpeg_symbols, f"libpsmfplayer imports {name}")
        check(f"`{name}`" in doc, f"doc names {name}")
    check("H.264" in doc or "AVC" in doc, "doc identifies the video codec")

    psmf_symbols = {
        symbol["name"]
        for lib in player["imported_libraries"] if lib["library"] == "scePsmf"
        for symbol in lib["symbols"]
    }
    for name in ("scePsmfGetVideoInfo", "scePsmfVerifyPsmf",
                 "scePsmfSetPsmf", "scePsmfQueryStreamSize"):
        check(name in psmf_symbols, f"libpsmfplayer imports {name}")
        check(f"`{name}`" in doc, f"doc names {name}")

    # --- the stripped-module layout --------------------------------------
    with open(libpsmf, "rb") as handle:
        player_data = handle.read()
    e_shoff, = struct.unpack_from("<I", player_data, 32)
    e_phnum, = struct.unpack_from("<H", player_data, 44)
    e_shnum, e_shstrndx = struct.unpack_from("<HH", player_data, 48)
    check(e_shnum == 0 and e_shoff == 0,
          "libpsmfplayer.prx has no section table")
    check(e_phnum == 3, "libpsmfplayer.prx has 3 program headers")
    check("e_shoff = 0" in doc, "doc states the missing section table")
    check("`e_shnum = 0`" in doc, "doc states the missing section count")

    segment0 = struct.unpack_from("<IIIIIIII", player_data, 0x34)
    check(segment0[0] == 1, "libpsmfplayer's first segment is PT_LOAD")
    check(segment0[1] == 0xA0, "segment 0 starts at file offset 0xA0")
    check(segment0[2] == 0, "segment 0 maps virtual address 0")
    check(segment0[3] == 0xD6C4, "segment 0's p_paddr is 0xD6C4")
    check("0xD6C4" in doc, "doc states the module info file offset")
    check("p_paddr" in doc, "doc explains where the module info is found")

    info = player_data[0xD6C4 : 0xD6C4 + 52]
    attrs, version = struct.unpack_from("<HH", info, 0)
    name = info[4:32].rstrip(b"\x00").decode("latin-1")
    gp, libent, libentend, libstub, libstubend = struct.unpack_from("<IIIII", info, 32)
    check(name == "scePsmfP_library", "the module info names scePsmfP_library")
    check(libent == 0xD504 and libentend == 0xD528, "libent spans 0xD504-0xD528")
    check(libstub == 0xD530 and libstubend == 0xD620,
          "libstub spans 0xD530-0xD620")
    check((libstubend - libstub) == 0xF0, "the import table is 0xF0 bytes")
    check((libstubend - libstub) // 20 == 12, "there are 12 import records")
    check("0x0000D504" in doc, "doc states the libent pointer")
    check("0x0000D530" in doc, "doc states the libstub pointer")
    check("0x0000D620" in doc, "doc states the libstub end pointer")
    check("12 records" in doc, "doc states the record count")
    # The module info sits at virtual address 0xD624, which is file
    # offset 0xD6C4 - immediately after the import table ends.
    module_info_vaddr = 0xD6C4 - 0xA0 + 0
    check(module_info_vaddr == libstubend + 4,
          "the module info follows the import table")
    check("0xD624" in doc, "doc states the module info's virtual address")

    # --- psmf.prx imports nothing ----------------------------------------
    psmf_report = imports_of(psmf_dec)
    check(psmf_report["table_source"] == "segments",
          "psmf.prx's tables are read from the program headers")
    check(psmf_report["total_imported_symbols"] == 0,
          "psmf.prx imports nothing")
    psmf_info = psmf_report["module_info"]
    check(psmf_info["libstub"] == psmf_info["libstub_end"],
          "psmf.prx has an empty import table")
    check("libstub == libstubend" in doc, "doc states the empty import table")

    # --- the video assets -------------------------------------------------
    video_dir = os.path.join(game_dir, "USRDIR", "video")
    videos = sorted(f for f in os.listdir(video_dir) if f.endswith(".pmf"))
    check(len(videos) == 21, "there are 21 PMF video files")
    for name in videos:
        # The document lists the files in a code block, so a bare match is
        # enough.
        check(name in doc, f"doc lists the video {name}")
    for name in videos:
        with open(os.path.join(video_dir, name), "rb") as handle:
            magic = handle.read(8)
        check(magic == b"PSMF0015", f"{name} has the PSMF0015 magic")
    check("PSMF0015" in doc, "doc states the PMF magic")

    # --- report -----------------------------------------------------------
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
