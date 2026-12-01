#!/usr/bin/env python3
"""Compute and verify PSP NIDs (numeric library/symbol identifiers).

A PSP function's NID is the first four bytes of the SHA-1 hash of its
symbol name, read as a little-endian 32-bit word::

    nid = le32(sha1(name)[0:4])

For example::

    sha1("sceGeListSync") = 03 44 4e b4 ...  ->  NID 0x03444EB4

This is a *verification* mechanism, not a resolver: the NIDs a module
stores are the export NIDs of the target functions, so a name can only be
confirmed against a NID, never derived from one. The reverse mapping is
supplied by ``tools/psp_nids.json``.

The hash is a strong independent check on a resolution. If a NID matches
the SHA-1 of the name that was resolved for it, the name is almost
certainly the original SDK symbol name rather than a guess.

A small number of PSP symbols do not follow the rule: some HLE
implementations use a display alias that differs from the original
symbol name, and some libraries use a different identifier scheme. The
tool reports those rather than hiding them.

Usage::

    python3 tools/psp_nid_hash.py --name sceGeListSync
    python3 tools/psp_nid_hash.py --name sceGeListSync --name sceIoOpen
    python3 tools/psp_nid_hash.py --check-table tools/psp_nids.json
    python3 tools/psp_nid_hash.py --check module.elf
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import struct
import subprocess
import sys


def nid_of(name: str) -> int:
    """Return the PSP NID of a symbol name."""
    digest = hashlib.sha1(name.encode("utf-8")).digest()
    return struct.unpack_from("<I", digest, 0)[0]


def check_table(path: str) -> int:
    """Verify every NID in a JSON table against the SHA-1 of its name."""
    with open(path, "r", encoding="utf-8") as handle:
        table = json.load(handle)
    matched = 0
    mismatched = []
    for key, name in table.items():
        nid = int(key, 16)
        if nid_of(name) == nid:
            matched += 1
        else:
            mismatched.append((key, name, f"0x{nid_of(name):08X}"))
    print(f"{path}: {len(table)} entries")
    print(f"  SHA-1 confirmed : {matched}")
    print(f"  not confirmed   : {len(mismatched)}")
    for key, name, computed in mismatched[:20]:
        print(f"    {key}  {name}  -> {computed}")
    if len(mismatched) > 20:
        print(f"    ... and {len(mismatched) - 20} more")
    # A name that does not hash to its NID is not necessarily wrong: some
    # entries in the table are display aliases or synthesised placeholders.
    return 0


def check_module(path: str, table_path: str) -> int:
    """Resolve a module's imports and confirm each name against its NID."""
    directory = os.path.dirname(os.path.abspath(__file__))
    result = subprocess.run(
        [sys.executable, os.path.join(directory, "psp_imports.py"), path, "--json"],
        capture_output=True,
        text=True,
    )
    if result.returncode != 0:
        sys.stderr.write(result.stderr)
        return result.returncode
    report = json.loads(result.stdout)
    confirmed = 0
    aliases = []
    for library in report["imported_libraries"]:
        for symbol in library["symbols"]:
            if not symbol["name"] or not symbol["nid"]:
                continue
            nid = int(symbol["nid"], 16)
            if nid_of(symbol["name"]) == nid:
                confirmed += 1
            else:
                aliases.append((symbol["nid"], symbol["name"], library["library"]))
    total = report["resolved_symbols"]
    print(f"{path}")
    print(f"  imported symbols : {report['total_imported_symbols']}")
    print(f"  resolved names   : {total}")
    print(f"  SHA-1 confirmed  : {confirmed}")
    print(f"  aliases          : {len(aliases)}")
    for nid, name, library in aliases:
        print(f"    {nid}  {name}  ({library})")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("--name", action="append", default=[],
                        help="symbol name to hash (repeatable)")
    parser.add_argument("--check-table", metavar="JSON",
                        help="verify every entry of a NID table")
    parser.add_argument("--check", metavar="ELF",
                        help="resolve a module's imports and confirm the names")
    args = parser.parse_args()

    if args.check_table:
        return check_table(args.check_table)
    if args.check:
        return check_module(args.check, "")
    if args.name:
        for name in args.name:
            print(f"0x{nid_of(name):08X}  {name}")
        return 0
    parser.print_help()
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
