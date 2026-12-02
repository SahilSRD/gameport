#!/usr/bin/env python3
"""
extract_bigfile.py -- list and extract entries from a Ubisoft Jade / ifrit
"BIG" bigfile container (e.g. IFRIT_BIN_PSP.BF from Prince of Persia: The
Forgotten Sands for PSP).

Pure Python 3 standard library only.  No third-party dependencies.

Container layout (all offsets verified against the shipping PSP image;
see analysis/bigfile_format.md for the full specification):

    0x00000000  char[4]  "BIG\\0"        magic
    0x00000004  u32      42             version
    0x00000008  u32      N              entry count
    0x0000002c  u32      N              entry count (duplicate)
    0x00000034  u32      toc_offset     offset of the table of contents
    toc_offset  {u32 offset, u32 flags} x N, then a {0, 0} terminator
    0x00080040  name record for TOC entry 0
    0x00080098  124-byte GUID/name records for TOC entries 1..N
    payload area: each TOC offset points at a u32 size followed by that many
    bytes of *raw, uncompressed* file content.

Usage examples
--------------

    # Summary only
    python3 extract_bigfile.py IFRIT_BIN_PSP.BF

    # Full table of entries
    python3 extract_bigfile.py IFRIT_BIN_PSP.BF --list

    # Extract every entry into a directory and write a JSON manifest
    python3 extract_bigfile.py IFRIT_BIN_PSP.BF --extract --out out/ \
        --manifest manifest.json

    # Plan only, touch nothing on disk
    python3 extract_bigfile.py IFRIT_BIN_PSP.BF --extract --out out/ --dry-run
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import struct
import sys
from collections import Counter

# --------------------------------------------------------------------------
# Container constants (see analysis/bigfile_format.md)
# --------------------------------------------------------------------------

MAGIC = b"BIG\x00"

DEFAULT_CONTAINER = (
    "/root/gameport/work/iso/PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF"
)

# Header field offsets.
HDR_VERSION = 0x04
HDR_COUNT = 0x08
HDR_COUNT2 = 0x2C
HDR_TOC_OFFSET = 0x34

# Table of contents.
TOC_ENTRY_SIZE = 8  # {u32 offset, u32 flags}
TOC_ENTRY_OFFSET = 0
TOC_ENTRY_FLAGS = 4

# Name / GUID table.
PRE_NAME_RECORD_OFFSET = 0x80040
PRE_NAME_RECORD_SIZE = 0x58  # 88 bytes
PRE_NAME_SIZE_FIELD = 0x04
PRE_NAME_TEXT_FIELD = 0x18

GUID_TABLE_OFFSET = 0x80098
GUID_RECORD_SIZE = 124
GUID_RECORD_GUID_FIELD = 0x04  # 32-byte uppercase ASCII hex
GUID_RECORD_SIZE_FIELD = 0x28
GUID_RECORD_NAME_FIELD = 0x3C  # 64-byte NUL-padded ASCII
GUID_RECORD_NAME_MAX = 64

# Framing.
PAYLOAD_SIZE_FIELD = 4  # u32 size sits immediately before the payload bytes

# The 0x99C0FFEE magic used by the ifrit resource streams inside payloads.
# The number is stored in the big endian order, so the four bytes in the
# file are 99 c0 ff ee.
IFRIT_MAGIC = 0x99C0FFEE
IFRIT_MAGIC_BYTES = b"\x99\xc0\xff\xee"

HEX8_RE = re.compile(r"(?<![0-9a-fA-F])[0-9a-f]{8}(?![0-9a-fA-F])")


class BigFileError(Exception):
    """Raised when the container does not look like a BIG bigfile."""


# --------------------------------------------------------------------------
# Low-level helpers
# --------------------------------------------------------------------------


def u32(buf: bytes, off: int) -> int:
    return struct.unpack_from("<I", buf, off)[0]


def read_cstring(buf: bytes, off: int, limit: int) -> str:
    """Read a NUL-terminated ASCII string of at most `limit` bytes."""
    end = buf.find(b"\x00", off, off + limit)
    if end < 0:
        end = off + limit
    return buf[off:end].decode("latin-1")


def sanitize_filename(name: str, fallback: str) -> str:
    """Make a name safe to use as a filename on any platform."""
    if not name:
        return fallback
    cleaned = name.replace("\\", "_").replace("/", "_")
    cleaned = "".join(c if 32 <= ord(c) < 127 and c not in ':*?"<>|' else "_"
                      for c in cleaned)
    cleaned = cleaned.strip(". ")
    if not cleaned:
        return fallback
    return cleaned


#: Names that do not follow the usual "<level>_<Family>_<kind>_<flags>" shape.
SPECIAL_CATEGORIES = {
    "ps2_new.ico": "Icon",
    "size.grs": "Meta",
    "WOLInfo.bin": "Meta",
    "IncrementalBinInfo.bin": "Meta",
    "AIModels.bin": "Model",
}

#: Family tokens looked for inside a filename, in priority order.
FAMILY_TOKENS = ("Art", "Camera", "Design", "Sound", "Sfx", "Rtc", "Zat",
                 "Global", "Manager", "Resources", "Combat", "Placeholder")

#: Secondary markers used when no family token is present.
KIND_TOKENS = ("wow", "wol", "SFX", "FX", "SM", "TX", "UI", "RTC", "GPO")

_FD_NAME_RE = re.compile(r"_fd[0-9a-f]{2}0004$")


def category_of(name: str) -> str:
    """Best-effort classification of an entry from its filename.

    The Ubisoft asset names follow ``<level>_<Family>_<kind>_<flags>.bin``
    (e.g. ``320_Global_Sfx_wow_110182c4.bin``), so the family token is looked
    up first and the kind token second.
    """
    if name in SPECIAL_CATEGORIES:
        return SPECIAL_CATEGORIES[name]
    stem = name
    for ext in (".bin", ".grs", ".ico"):
        if stem.endswith(ext):
            stem = stem[: -len(ext)]
            break
    if _FD_NAME_RE.search(stem):
        return "LevelDelta"
    parts = [p for p in stem.split("_") if p]
    for token in FAMILY_TOKENS:
        if token in parts:
            return token
    for token in KIND_TOKENS:
        if token in parts:
            return token
    if len(parts) >= 2:
        return parts[1]
    if len(parts) == 1:
        return parts[0]
    return "(unnamed)"


# --------------------------------------------------------------------------
# Container parsing
# --------------------------------------------------------------------------


class Entry:
    __slots__ = ("index", "name", "guid", "offset", "flags", "size",
                 "declared_size", "data_offset", "sha256", "category",
                 "ifrit_flags", "ifrit_count")

    def __init__(self, index: int, name: str, guid: str | None, offset: int,
                 flags: int, size: int, declared_size: int | None):
        self.index = index
        self.name = name
        self.guid = guid
        self.offset = offset
        self.flags = flags
        self.size = size
        self.declared_size = declared_size
        self.data_offset = offset + PAYLOAD_SIZE_FIELD
        self.sha256 = ""
        self.category = category_of(name)
        self.ifrit_flags: int | None = None
        self.ifrit_count = 0

    def as_dict(self) -> dict:
        return {
            "index": self.index,
            "name": self.name,
            "guid": self.guid,
            "offset": self.offset,
            "size": self.size,
            "sha256": self.sha256,
            # extras beyond the required manifest fields
            "flags": self.flags,
            "data_offset": self.data_offset,
            "declared_size": self.declared_size,
            "category": self.category,
            "ifrit_flags": self.ifrit_flags,
            "ifrit_records": self.ifrit_count,
        }


class Container:
    """A parsed BIG bigfile container."""

    def __init__(self, path: str, toc_offset: int | None = None,
                 count: int | None = None, name_table: int | None = None):
        self.path = path
        with open(path, "rb") as fh:
            self.data = fh.read()
        self.filesize = len(self.data)

        if self.data[:4] != MAGIC:
            raise BigFileError(
                "%s: bad magic %r (expected %r) -- not a BIG bigfile"
                % (path, self.data[:4], MAGIC)
            )

        self.version = u32(self.data, HDR_VERSION)
        self.count = count if count is not None else u32(self.data, HDR_COUNT)
        self.count2 = u32(self.data, HDR_COUNT2)
        self.toc_offset = (toc_offset if toc_offset is not None
                           else u32(self.data, HDR_TOC_OFFSET))

        if self.count <= 0:
            raise BigFileError("%s: nonsensical entry count %d"
                               % (path, self.count))

        # ---- table of contents -------------------------------------------
        self.toc: list[tuple[int, int]] = []
        off = self.toc_offset
        while off + TOC_ENTRY_SIZE <= self.filesize:
            entry_off = u32(self.data, off + TOC_ENTRY_OFFSET)
            entry_flags = u32(self.data, off + TOC_ENTRY_FLAGS)
            if entry_off == 0 and entry_flags == 0:
                break
            self.toc.append((entry_off, entry_flags))
            off += TOC_ENTRY_SIZE
            if len(self.toc) > self.count:
                break
        self.toc_terminator_offset = off

        if len(self.toc) != self.count:
            print("warning: header claims %d entries, TOC holds %d"
                  % (self.count, len(self.toc)), file=sys.stderr)

        # ---- name / GUID records ------------------------------------------
        self.guid_table_offset = (name_table if name_table is not None
                                   else GUID_TABLE_OFFSET)
        self.entries: list[Entry] = []
        self._build_entries()

    # -- helpers -----------------------------------------------------------

    def _guid_record(self, k: int) -> tuple[str | None, str, int | None]:
        """Return (guid, name, declared_size) for GUID record `k`."""
        p = self.guid_table_offset + GUID_RECORD_SIZE * k
        if p + GUID_RECORD_SIZE > self.filesize:
            return (None, "", None)
        guid_bytes = self.data[p + GUID_RECORD_GUID_FIELD:
                               p + GUID_RECORD_GUID_FIELD + 32]
        guid = guid_bytes.decode("latin-1")
        if not guid.strip("\x00"):
            guid = None
        else:
            guid = guid.rstrip("\x00")
        name = read_cstring(self.data, p + GUID_RECORD_NAME_FIELD,
                            GUID_RECORD_NAME_MAX)
        declared = u32(self.data, p + GUID_RECORD_SIZE_FIELD)
        return (guid, name, declared)

    def _pre_name_record(self) -> tuple[str, int | None]:
        p = PRE_NAME_RECORD_OFFSET
        name = read_cstring(self.data, p + PRE_NAME_TEXT_FIELD,
                            PRE_NAME_RECORD_SIZE - PRE_NAME_TEXT_FIELD)
        declared = u32(self.data, p + PRE_NAME_SIZE_FIELD)
        return (name, declared)

    def _build_entries(self) -> None:
        pre_name, pre_declared = self._pre_name_record()
        for i, (entry_off, flags) in enumerate(self.toc):
            if entry_off + PAYLOAD_SIZE_FIELD > self.filesize:
                raise BigFileError(
                    "%s: TOC entry %d points at 0x%x, past end of file"
                    % (self.path, i, entry_off))
            size = u32(self.data, entry_off)
            if i == 0:
                # TOC entry 0 is described by the short pre-GUID record.
                name, declared = pre_name, pre_declared
                guid = None
            else:
                guid, name, declared = self._guid_record(i - 1)
            self.entries.append(
                Entry(i, name, guid, entry_off, flags, size, declared))

    # -- payload access ----------------------------------------------------

    def payload(self, entry: Entry) -> bytes:
        start = entry.data_offset
        end = start + entry.size
        if end > self.filesize:
            raise BigFileError(
                "%s: entry %d (%s) payload runs past end of file "
                "(0x%x..0x%x > 0x%x)"
                % (self.path, entry.index, entry.name, start, end,
                   self.filesize))
        return self.data[start:end]

    def scan_ifrit(self, entry: Entry) -> None:
        """Locate the ifrit record stream inside a payload (informational)."""
        payload = self.payload(entry)
        # The ifrit records inside a payload start with the four bytes
        # 99 c0 ff ee.  The number is written out in the big endian
        # order, so it is searched for in that order too.
        marker = IFRIT_MAGIC_BYTES
        first = payload.find(marker)
        entry.ifrit_count = payload.count(marker)
        if first >= 0 and first + 8 <= len(payload):
            entry.ifrit_flags = u32(payload, first + 4)


# --------------------------------------------------------------------------
# Reporting
# --------------------------------------------------------------------------


def print_summary(container: Container) -> None:
    entries = container.entries
    total = sum(e.size for e in entries)
    cats = Counter(e.category for e in entries)
    print("container      : %s" % container.path)
    print("size on disk   : %d bytes (0x%x)" % (container.filesize,
                                                 container.filesize))
    print("magic/version  : %r / %d" % (MAGIC, container.version))
    print("TOC offset     : 0x%x" % container.toc_offset)
    print("entries        : %d" % len(entries))
    print("payload bytes  : %d (0x%x)" % (total, total))
    print("name table     : 0x%x" % container.guid_table_offset)
    print("first payload  : 0x%x" % entries[0].data_offset)
    print("last payload   : 0x%x" % (entries[-1].data_offset
                                     + entries[-1].size))
    print("categories     : %s" % ", ".join("%s=%d" % (k, v)
                                            for k, v in cats.most_common()))


def print_list(container: Container, entries: list[Entry]) -> None:
    print("%-5s %-12s %-34s %-10s %-10s %s"
          % ("idx", "flags", "name", "offset", "size", "guid"))
    print("-" * 118)
    for e in entries:
        print("%-5d 0x%08x %-34s 0x%08x %-10d %s"
              % (e.index, e.flags, e.name[:34], e.offset, e.size,
                 e.guid or "-"))


def print_verify(container: Container, entries: list[Entry]) -> int:
    """Cross-check internal consistency.  Returns the number of problems."""
    problems = 0

    # -- TOC terminator ----------------------------------------------------
    term = container.toc_terminator_offset
    term_ok = (u32(container.data, term) == 0
               and u32(container.data, term + 4) == 0)
    print("TOC terminator : %s at 0x%x"
          % ("{0,0} found" if term_ok else "MISSING", term))
    if not term_ok:
        problems += 1

    # -- name table geometry ------------------------------------------------
    slot = GUID_RECORD_SIZE
    slots = (len(container.entries) - 1) + 2  # entries 1..N plus terminator
    print("name table     : %d x %d-byte slots, ends at 0x%x"
          % (slots, slot, container.guid_table_offset + slot * slots))

    size_mismatch = []
    for e in entries:
        if e.declared_size is not None and e.declared_size != e.size:
            size_mismatch.append(e)
    print("size cross-check (GUID record size vs payload size): "
          "%d/%d match" % (len(entries) - len(size_mismatch), len(entries)))
    if size_mismatch:
        print("  known container quirks (documented, not extraction errors):")
        for e in size_mismatch:
            print("    idx=%d %-34s record=0x%x payload=0x%x"
                  % (e.index, e.name, e.declared_size, e.size))

    bad_flags = 0
    with_token = 0
    for e in entries:
        hexes = HEX8_RE.findall(e.name)
        if hexes:
            with_token += 1
            if int(hexes[-1], 16) != e.flags:
                bad_flags += 1
    print("flags embedded in filename: %d/%d entries carry an 8-hex token, "
          "%d mismatch" % (with_token, len(entries), bad_flags))
    problems += bad_flags

    # TOC offsets must not overlap and must stay inside the file.
    # Structural checks always cover the whole container, even when --limit
    # restricts the per-entry checks above.
    spans = sorted((e.offset, e.offset + PAYLOAD_SIZE_FIELD + e.size, e.index)
                   for e in container.entries)
    overlap = 0
    for (a0, a1, _), (b0, b1, _) in zip(spans, spans[1:]):
        if b0 < a1:
            overlap += 1
    print("payload spans : %d overlapping pairs" % overlap)
    problems += overlap

    oob = [e for e in container.entries
           if e.data_offset + e.size > container.filesize]
    print("out-of-bounds  : %d entries" % len(oob))
    problems += len(oob)

    names = [e.name for e in container.entries]
    dupes = [n for n, c in Counter(names).items() if c > 1]
    print("duplicate names: %d" % len(dupes))
    problems += len(dupes)

    # -- byte accounting ----------------------------------------------------
    total = sum(e.size for e in container.entries)
    gaps = []
    prev_end = None
    for start, end, _ in spans:
        if prev_end is not None and start > prev_end:
            gaps.append(start - prev_end)
        prev_end = end if prev_end is None else max(prev_end, end)
    print("byte accounting: %d payload bytes + %d size fields + %d gap bytes"
          % (total, PAYLOAD_SIZE_FIELD * len(container.entries), sum(gaps)))
    print("last payload ends at 0x%x (file size 0x%x)"
          % (spans[-1][1], container.filesize))
    if spans[-1][1] != container.filesize:
        print("  note: last payload does not end exactly at EOF")
        problems += 1

    return problems


# --------------------------------------------------------------------------
# Extraction
# --------------------------------------------------------------------------


def extract(container: Container, entries: list[Entry], out_dir: str,
            write: bool) -> tuple[int, int]:
    written = 0
    failed = 0
    used: dict[str, int] = {}
    for e in entries:
        filename = sanitize_filename(e.name, "entry_%04d.bin" % e.index)
        if filename in used:
            used[filename] += 1
            stem, dot, ext = filename.partition(".")
            filename = "%s_%d%s%s" % (stem, used[filename], dot, ext)
        else:
            used[filename] = 0
        dest = os.path.join(out_dir, filename)
        if not write:
            continue
        try:
            payload = container.payload(e)
        except BigFileError as exc:
            print("error: %s" % exc, file=sys.stderr)
            failed += 1
            continue
        os.makedirs(out_dir, exist_ok=True)
        with open(dest, "wb") as fh:
            fh.write(payload)
        written += 1
    return written, failed


def build_manifest(container: Container, entries: list[Entry],
                   compute_hash: bool = True) -> dict:
    file_sha = ""
    if compute_hash:
        h = hashlib.sha256()
        with open(container.path, "rb") as fh:
            for chunk in iter(lambda: fh.read(1 << 20), b""):
                h.update(chunk)
        file_sha = h.hexdigest()

    records = []
    total = 0
    for e in entries:
        if compute_hash:
            e.sha256 = hashlib.sha256(container.payload(e)).hexdigest()
        total += e.size
        records.append(e.as_dict())

    return {
        "container": os.path.abspath(container.path),
        "container_size": container.filesize,
        "container_sha256": file_sha,
        "format": "Ubisoft Jade/ifrit BIG bigfile",
        "version": container.version,
        "toc_offset": container.toc_offset,
        "name_table_offset": container.guid_table_offset,
        "entry_count": len(entries),
        "total_payload_bytes": total,
        "entries": records,
    }


# --------------------------------------------------------------------------
# CLI
# --------------------------------------------------------------------------


def parse_args(argv: list[str]) -> argparse.Namespace:
    p = argparse.ArgumentParser(
        prog="extract_bigfile.py",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        description="List and extract entries from a Ubisoft Jade/ifrit "
                    "BIG bigfile container.",
        epilog="The payload bytes of every entry are stored raw "
               "(uncompressed, unencrypted) in the container.",
    )
    p.add_argument("container", nargs="?", default=DEFAULT_CONTAINER,
                   help="path to the .BF bigfile (default: %(default)s)")
    p.add_argument("-o", "--out", metavar="DIR",
                   help="directory to extract entries into")
    p.add_argument("--extract", action="store_true",
                   help="extract entries (requires --out, or use "
                        "--out alone)")
    p.add_argument("--manifest", metavar="FILE",
                   help="write a JSON manifest (index, name, guid, offset, "
                        "size, sha256) to FILE")
    p.add_argument("--limit", type=int, metavar="N", default=0,
                   help="only process the first N entries")
    p.add_argument("--dry-run", action="store_true",
                   help="do everything except write files to disk")
    p.add_argument("-l", "--list", action="store_true",
                   help="print a table of all entries")
    p.add_argument("--verify", action="store_true",
                   help="run internal consistency checks")
    p.add_argument("--no-hash", action="store_true",
                   help="skip sha256 computation (faster)")
    p.add_argument("--toc-offset", type=lambda s: int(s, 0), default=None,
                   help="override the TOC offset from the header")
    p.add_argument("--count", type=int, default=None,
                   help="override the entry count from the header")
    p.add_argument("--name-table", type=lambda s: int(s, 0), default=None,
                   help="override the GUID/name table offset")
    return p.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)

    try:
        container = Container(args.container,
                              toc_offset=args.toc_offset,
                              count=args.count,
                              name_table=args.name_table)
    except (OSError, BigFileError) as exc:
        print("error: %s" % exc, file=sys.stderr)
        return 2

    entries = container.entries
    if args.limit > 0:
        entries = entries[: args.limit]

    print_summary(container)
    if args.limit > 0:
        print("limited to     : %d entries" % len(entries))

    if args.list:
        print()
        print_list(container, entries)

    if args.verify:
        print()
        problems = print_verify(container, entries)
        print("verify         : %d problem(s)" % problems)

    want_extract = args.extract or bool(args.out)
    out_dir = args.out
    if want_extract and not out_dir:
        out_dir = os.path.join(os.getcwd(), "bigfile_out")

    written = failed = 0
    if want_extract:
        print()
        if args.dry_run:
            print("dry run        : would extract %d entries into %s"
                  % (len(entries), out_dir))
        else:
            os.makedirs(out_dir, exist_ok=True)
            for e in entries:
                container.scan_ifrit(e)
            written, failed = extract(container, entries, out_dir, write=True)
            print("extracted      : %d file(s) -> %s" % (written, out_dir))
            if failed:
                print("failed         : %d" % failed)

    if args.manifest:
        for e in entries:
            container.scan_ifrit(e)
        manifest = build_manifest(container, entries,
                                  compute_hash=not args.no_hash)
        if args.dry_run:
            print()
            print("dry run        : would write manifest to %s"
                  % args.manifest)
        else:
            parent = os.path.dirname(os.path.abspath(args.manifest))
            if parent:
                os.makedirs(parent, exist_ok=True)
            with open(args.manifest, "w", encoding="utf-8") as fh:
                json.dump(manifest, fh, indent=2, sort_keys=False)
                fh.write("\n")
            print("manifest       : %s (%d entries)"
                  % (args.manifest, len(manifest["entries"])))

    if want_extract and failed:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
