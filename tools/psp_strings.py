#!/usr/bin/env python3
"""Categorise the PSP game module's embedded strings.

The retail EBOOT is a Jade/ifrit executable whose ``.rodata`` holds the
engine's diagnostics, asset paths, module names and version stamps. This
script extracts those strings and groups them by the subsystem they refer
to, so the port can map each subsystem onto its Android equivalent.

Usage:
    python3 tools/psp_strings.py work/derived/ifrit.dec.elf
    python3 tools/psp_strings.py work/derived/ifrit.dec.elf --json
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from collections import defaultdict

# (label, regex). The order matters: the first matching category wins.
CATEGORIES: list[tuple[str, str]] = [
    ("asset_path", r"^(game:|disc0:|disc1:|ms0:|host0:)"),
    ("module_path", r"\.(prx|elf)$"),
    ("library_name", r"^sce[A-Z]|^[A-Z][a-zA-Z]*ForUser$|^Kernel_Library$"),
    ("package_system", r"package|PACKAGE|BAO|baos"),
    ("streaming", r"stream|Streaming"),
    ("flyweight", r"[Ff]lyweight"),
    ("version", r"^\d+\.\d+\.\d+"),
    ("source_path", r"^\.\./|\.h$|\.cpp$|\.hpp$"),
    ("cxx_type", r"^(Dare|Ubi|Engine|Game|Common|Render|Audio|Video|World)::"),
    ("assertion", r"[Aa]ssert|ASSERT|!$"),
    ("error", r"[Ee]rror|[Ff]ail|[Cc]annot|[Cc]ould not|[Cc]ouldn't|invalid|Invalid"),
]

COMPILED = [(label, re.compile(pattern)) for label, pattern in CATEGORIES]


def extract(blob: bytes, minimum: int) -> list[tuple[int, str]]:
    """Return (offset, text) for every printable ASCII run of at least
    ``minimum`` characters."""
    pattern = re.compile(rb"[\x20-\x7e]{%d,}" % minimum)
    return [(m.start(), m.group().decode("latin-1")) for m in pattern.finditer(blob)]


def categorise(strings: list[tuple[int, str]]) -> dict[str, list[dict]]:
    buckets: dict[str, list[dict]] = defaultdict(list)
    for offset, text in strings:
        label = "other"
        for name, pattern in COMPILED:
            if pattern.search(text):
                label = name
                break
        buckets[label].append({"offset": offset, "text": text})
    return dict(buckets)


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.strip())
    parser.add_argument("elf", help="decrypted PSP ELF")
    parser.add_argument("--min-length", type=int, default=5)
    parser.add_argument("--json", action="store_true", help="emit JSON")
    args = parser.parse_args(argv[1:])

    with open(args.elf, "rb") as handle:
        blob = handle.read()

    strings = extract(blob, args.min_length)
    buckets = categorise(strings)

    if args.json:
        json.dump(
            {
                "file": args.elf,
                "size": len(blob),
                "string_count": len(strings),
                "categories": buckets,
            },
            sys.stdout,
            indent=2,
        )
        sys.stdout.write("\n")
        return 0

    print(f"file            : {args.elf}")
    print(f"size            : {len(blob)} bytes")
    print(f"strings (>= {args.min_length}) : {len(strings)}")
    for label in sorted(buckets, key=lambda k: -len(buckets[k])):
        items = buckets[label]
        print()
        print(f"== {label} ({len(items)}) ==")
        for item in items:
            print(f"  0x{item['offset']:08x}  {item['text'][:150]}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
