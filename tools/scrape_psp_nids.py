#!/usr/bin/env python3
"""Regenerate ``tools/psp_nids.json`` - the PSP NID to symbol-name table.

The PSP identifies each exported function by a 32-bit "NID" (a numeric
library/symbol identifier).  A module stores the NIDs of the functions it
imports in its ``.rodata.sceNid`` section; turning those numbers back into
readable API names is what makes an import table useful.

The table shipped in ``tools/psp_nids.json`` was scraped from the public
PPSSPP HLE sources, whose ``Core/HLE/sce*.cpp`` files list every known NID
next to the function it belongs to, for example::

    {0x03444EB4, sceGeListSync, ...},

Provenance
----------
* Upstream project: `hrydgard/ppsspp <https://github.com/hrydgard/ppsspp>`_
* Files read: ``Core/HLE/sce*.cpp`` (79 files at the time of generation)
* Licence: the upstream files are GPL-2.0-or-later.  This script does **not**
  vendor or copy that source; it downloads it, parses the numeric facts out
  of it, and discards the source.  The result is a table of interface
  identifiers and public function names.

The scraped table contains 1,764 unique NIDs with no conflicting names.

Usage::

    python3 tools/scrape_psp_nids.py                 # write tools/psp_nids.json
    python3 tools/scrape_psp_nids.py --check         # verify the checked-in file
    python3 tools/scrape_psp_nids.py --from DIR      # parse a local copy of Core/HLE
    python3 tools/scrape_psp_nids.py --output PATH
"""

from __future__ import annotations

import argparse
import glob
import json
import os
import re
import sys
import urllib.error
import urllib.request

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_OUTPUT = os.path.join(REPO_ROOT, "tools", "psp_nids.json")

PPSSPP_RAW = "https://raw.githubusercontent.com/hrydgard/ppsspp/master/Core/HLE"
PPSSPP_TREE_API = "https://api.github.com/repos/hrydgard/ppsspp/git/trees/master?recursive=1"

# Matches a PPSSPP HLE table entry: an opening brace, the NID, then the
# symbol name before the entry closes.
#
#     { 0x03444EB4, sceGeListSync, ...
#
# The negative lookahead on ";" and "{" keeps the match inside one entry.
ENTRY_RE = re.compile(
    r"\{\s*(0[xX][0-9A-Fa-f]{8})\s*,[^;{}]*?\"([A-Za-z_][A-Za-z0-9_]*)\""
)


def parse_sources(sources: dict[str, str]) -> tuple[dict[int, str], list[str]]:
    """Scrape NID -> name pairs from HLE source text.

    Returns the table and a list of conflict descriptions.
    """
    table: dict[int, str] = {}
    owner: dict[int, str] = {}
    conflicts: list[str] = []
    for filename in sorted(sources):
        for match in ENTRY_RE.finditer(sources[filename]):
            nid = int(match.group(1), 16)
            name = match.group(2)
            if nid in table and table[nid] != name:
                conflicts.append(
                    f"0x{nid:08X}: {table[nid]} (from {owner[nid]}) vs "
                    f"{name} (from {filename})"
                )
                continue
            table.setdefault(nid, name)
            owner.setdefault(nid, filename)
    return table, conflicts


def fetch_upstream() -> dict[str, str]:
    """Download every Core/HLE/sce*.cpp file from the upstream repository."""
    print("querying the PPSSPP tree...", file=sys.stderr)
    with urllib.request.urlopen(PPSSPP_TREE_API, timeout=60) as response:
        tree = json.load(response)
    paths = [
        entry["path"]
        for entry in tree.get("tree", [])
        if entry.get("type") == "blob"
        and entry["path"].startswith("Core/HLE/")
        and entry["path"].endswith(".cpp")
        and os.path.basename(entry["path"]).startswith("sce")
    ]
    if not paths:
        raise SystemExit("no Core/HLE/sce*.cpp files found in the upstream tree")
    print(f"downloading {len(paths)} HLE source files...", file=sys.stderr)
    sources: dict[str, str] = {}
    for path in paths:
        url = f"{PPSSPP_RAW}/{os.path.basename(path)}"
        try:
            with urllib.request.urlopen(url, timeout=60) as response:
                sources[path] = response.read().decode("utf-8", "replace")
        except urllib.error.HTTPError as error:
            print(f"  warning: {path}: {error}", file=sys.stderr)
    return sources


def load_local(directory: str) -> dict[str, str]:
    """Read HLE sources from a local directory of .cpp files."""
    sources: dict[str, str] = {}
    for path in sorted(glob.glob(os.path.join(directory, "**", "*.cpp"), recursive=True)):
        with open(path, "r", encoding="utf-8", errors="replace") as handle:
            sources[path] = handle.read()
    if not sources:
        raise SystemExit(f"no .cpp files found under {directory}")
    return sources


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--output", default=DEFAULT_OUTPUT,
                        help="where to write the table (default: tools/psp_nids.json)")
    parser.add_argument("--from", dest="source_dir",
                        help="parse local .cpp files instead of downloading")
    parser.add_argument("--check", action="store_true",
                        help="do not write; report whether the table changed")
    args = parser.parse_args()

    sources = load_local(args.source_dir) if args.source_dir else fetch_upstream()
    table, conflicts = parse_sources(sources)

    print(f"parsed {len(sources)} source files -> {len(table)} unique NIDs",
          file=sys.stderr)
    if conflicts:
        print(f"{len(conflicts)} conflict(s):", file=sys.stderr)
        for conflict in conflicts:
            print(f"  {conflict}", file=sys.stderr)
        return 1

    payload = {f"{nid:08X}": name for nid, name in sorted(table.items())}
    encoded = json.dumps(payload, indent=1, sort_keys=True) + "\n"

    if args.check:
        if not os.path.exists(args.output):
            print(f"{args.output} does not exist", file=sys.stderr)
            return 1
        with open(args.output, "r", encoding="utf-8") as handle:
            current = json.load(handle)
        if current == payload:
            print(f"{args.output} is up to date ({len(payload)} NIDs)")
            return 0
        print(f"{args.output} differs from a fresh scrape", file=sys.stderr)
        return 1

    with open(args.output, "w", encoding="utf-8") as handle:
        handle.write(encoded)
    print(f"wrote {len(payload)} NIDs to {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
