#!/usr/bin/env python3
"""Verify every number in analysis/resource_map.md against the BIG container.

The resource map is a catalogue of what lives inside the Jade/ifrit "BIG"
asset container (`IFRIT_BIN_PSP.BF`). This script re-reads the container with
the same parser the extractor uses (`tools/extract_bigfile.py`), rebuilds
every figure the document quotes, and then parses the document itself and
compares the two. It is the guard against the map drifting away from the
data.

Usage:
    python3 tools/verify_resource_map.py
    python3 tools/verify_resource_map.py /path/to/IFRIT_BIN_PSP.BF
    python3 tools/verify_resource_map.py --doc analysis/resource_map.md
"""

from __future__ import annotations

import argparse
import collections
import hashlib
import math
import os
import re
import sys

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO_ROOT, "tools"))

import extract_bigfile as eb  # noqa: E402  (needs the path tweak above)

DEFAULT_DOC = os.path.join(REPO_ROOT, "analysis", "resource_map.md")

# The container's own directory stub and the naming convention used to
# rebuild the tree in the document.
LEVEL_RE = re.compile(r"^[0-9a-f]{3}$")
BANK_RE = re.compile(r"^\d{2}$")
LOCALE_RE = re.compile(rb"\[[A-Za-z]{2,4}-\d+\]")

# Embedded resource-type markers quoted by the document.
MARKERS = [b".gao", b".wow", b".wol", b".UHO", b".txg", b".txu", b".w3D"]

# Signatures that would betray a compressed, encrypted or wrapped payload.
KNOWN_MAGICS = [
    ("gzip", b"\x1f\x8b\x08"),
    ("zlib", b"\x78\x9c"),
    ("xz", b"\xfd7zXZ\x00"),
    ("bzip2", b"BZh"),
    ("zip", b"PK\x03\x04"),
    ("PNG", b"\x89PNG\r\n\x1a\n"),
    ("JPEG", b"\xff\xd8\xff"),
    ("GIF", b"GIF8"),
    ("RIFF/WAVE", b"RIFF"),
    ("PSMF video", b"PSMF"),
    ("Ogg", b"OggS"),
    ("DDS texture", b"DDS "),
    ("ELF", b"\x7fELF"),
]

checks: list[tuple[bool, str]] = []


def check(condition: bool, description: str) -> None:
    """Record a check whose description carries the value that was checked."""
    checks.append((bool(condition), description))


def expect(name: str, expected, got) -> None:
    """Record a value comparison; failures name both values."""
    if expected == got:
        checks.append((True, "%s: %s" % (name, got)))
    else:
        checks.append((False, "%s: expected %s, got %s" % (name, expected, got)))


def expect_text(name: str, needle: str, doc: str) -> None:
    """Record a check that the document states a literal string."""
    if needle in doc:
        checks.append((True, "%s: %s" % (name, needle)))
    else:
        checks.append((False, "%s: expected %r in the document" % (name, needle)))


# --------------------------------------------------------------------------
# Document parsing
# --------------------------------------------------------------------------


def table_after(doc: str, heading: str) -> list[dict]:
    """Return the data rows of the first markdown table after `heading`.

    Each row is a dict mapping the column header to the cell text.
    """
    index = doc.find(heading)
    if index < 0:
        return []
    rows: list[list[str]] = []
    for line in doc[index:].splitlines()[1:]:
        stripped = line.strip()
        if stripped.startswith("|"):
            rows.append([cell.strip() for cell in stripped.strip("|").split("|")])
            continue
        if rows:
            break
        if stripped.startswith("#"):
            break
    if len(rows) < 2:
        return []
    header = rows[0]
    out = []
    for row in rows[2:]:
        if len(row) < len(header):
            row = row + [""] * (len(header) - len(row))
        out.append(dict(zip(header, row)))
    return out


TREE_LINE_RE = re.compile(
    r"^(?P<indent>(?:[│]   |    )*)"
    r"(?:(?P<glyph>[├└]──) )?"
    r"(?P<name>\S+?)/?\s+"
    r"(?P<count>\d+)\s+entr(?:y|ies)\s*$"
)


def tree_after(doc: str, heading: str) -> dict:
    """Parse the rendered tree below `heading` into {path: entry count}."""
    index = doc.find(heading)
    if index < 0:
        return {}
    fence = doc.find("```", index)
    if fence < 0:
        return {}
    end = doc.find("```", fence + 3)
    if end < 0:
        return {}
    block = doc[fence + 3:end]

    out: dict[str, int] = {}
    stack: list[str] = []
    for line in block.splitlines():
        if not line.strip():
            continue
        match = TREE_LINE_RE.match(line)
        if match is None:
            continue
        units = len(match.group("indent")) // 4
        depth = units + (1 if match.group("glyph") else 0)
        name = match.group("name").rstrip("/")
        stack = stack[:depth]
        stack.append(name)
        out["/".join(stack)] = int(match.group("count"))
    return out


def number(text: str) -> int:
    """Parse an integer that may carry thousands separators."""
    return int(text.replace(",", "").replace(" ", ""))


def unquote(text: str) -> str:
    """Strip the backticks and emphasis the document puts around names."""
    return text.strip().strip("`").strip("*").strip()


# --------------------------------------------------------------------------
# Container analysis
# --------------------------------------------------------------------------


def scope_of(entry) -> tuple[str, str | None]:
    """Which reconstructed top-level folder an entry belongs to."""
    stem = entry.name.rsplit(".", 1)[0]
    token = stem.split("_")[0]
    if LEVEL_RE.match(token):
        return "levels", token
    if BANK_RE.match(token):
        return "banks", token
    return "engine", None


def directory_of(entry) -> str:
    kind, token = scope_of(entry)
    if kind == "engine":
        return "engine/"
    return "%s/%s/" % (kind, token)


def entropy(data: bytes) -> float:
    """Shannon entropy of a byte string, in bits per byte."""
    if not data:
        return 0.0
    counts = collections.Counter(data)
    size = len(data)
    total = 0.0
    for value in counts.values():
        probability = value / size
        total -= probability * math.log2(probability)
    return total


def printable_fraction(data: bytes) -> float:
    printable = sum(1 for byte in data
                    if 32 <= byte < 127 or byte in (9, 10, 13))
    return printable / len(data)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("container", nargs="?",
                        default=eb.DEFAULT_CONTAINER,
                        help="path to the .BF bigfile (default: %(default)s)")
    parser.add_argument("--doc", default=DEFAULT_DOC,
                        help="path to the resource map (default: %(default)s)")
    args = parser.parse_args()

    if not os.path.isfile(args.container):
        print("error: BIG container not found: %s" % args.container,
              file=sys.stderr)
        print("hint: unpack the PSP image with tools/extract_iso.sh first",
              file=sys.stderr)
        return 2
    if not os.path.isfile(args.doc):
        print("error: resource map not found: %s" % args.doc, file=sys.stderr)
        return 2

    try:
        container = eb.Container(args.container)
    except (OSError, eb.BigFileError) as exc:
        print("error: %s" % exc, file=sys.stderr)
        return 2

    with open(args.doc, "r", encoding="utf-8") as handle:
        doc = handle.read()

    entries = container.entries
    payloads = {e.index: container.payload(e) for e in entries}

    # -- container geometry ------------------------------------------------
    expect("file size", 89317138, container.filesize)
    expect("entries", 1011, len(entries))
    expect("payload bytes", 74877830, sum(e.size for e in entries))
    expect("toc offset", 0x44, container.toc_offset)
    expect("name table offset", 0x80098, container.guid_table_offset)
    expect("zero-length entries", 1,
           sum(1 for e in entries if e.size == 0))
    expect("names with a path separator", 0,
           sum(1 for e in entries if "/" in e.name or "\\" in e.name))

    # -- headline table of the document ------------------------------------
    headline = {row["Property"]: row["Value"]
                for row in table_after(doc, "# Resource map")}
    expect("doc headline: file size", "89,317,138",
           headline.get("Size on disk", "").split(" ")[0])
    expect("doc headline: entry count", "1,011",
           headline.get("TOC entries", ""))
    expect("doc headline: payload bytes", "74,877,830",
           headline.get("Payload bytes", "").split(" ")[0])
    expect("doc headline: distinct extensions", "3",
           headline.get("Distinct file extensions", ""))
    expect("doc headline: zero-length entries", "1",
           headline.get("Zero-length entries", ""))
    expect("doc headline: toc offset", "0x44",
           unquote(headline.get("Table of contents", "").split()[-1]))
    expect("doc headline: name table offset", "0x80098",
           unquote(headline.get("Name / GUID table", "").split()[-1]))

    # -- extension census --------------------------------------------------
    ext_groups: dict[str, list] = collections.defaultdict(list)
    for e in entries:
        base = e.name.split("\\")[-1]
        ext = ("." + base.rsplit(".", 1)[1]) if "." in base else "(none)"
        ext_groups[ext].append(e)

    expect("distinct extensions", 3, len(ext_groups))

    doc_ext = table_after(doc, "## 3. File-type census")
    expect("extension census rows", len(ext_groups), len(doc_ext))

    for ext, group in sorted(ext_groups.items(),
                             key=lambda kv: -sum(e.size for e in kv[1])):
        total = sum(e.size for e in group)
        smallest = min(group, key=lambda e: (e.size, e.index))
        largest = max(group, key=lambda e: (e.size, -e.index))
        example = sorted(group, key=lambda e: e.index)[0].name

        rows = [row for row in doc_ext if unquote(row.get("Extension", "")) == ext]
        if len(rows) != 1:
            check(False, "extension %s: expected one row in the census, got %d"
                  % (ext, len(rows)))
            continue
        row = rows[0]
        expect("extension %s entries" % ext, len(group), number(row["Entries"]))
        expect("extension %s bytes" % ext, total, number(row["Total bytes"]))
        expect("extension %s smallest" % ext, smallest.name,
               unquote(row["Smallest entry"]))
        expect("extension %s smallest size" % ext, smallest.size,
               number(row["Smallest bytes"]))
        expect("extension %s largest" % ext, largest.name,
               unquote(row["Largest entry"]))
        expect("extension %s largest size" % ext, largest.size,
               number(row["Largest bytes"]))
        expect("extension %s example" % ext, example,
               unquote(row["Example"]))

    # -- category census ---------------------------------------------------
    cat_groups: dict[str, list] = collections.defaultdict(list)
    for e in entries:
        cat_groups[e.category].append(e)

    doc_cat = table_after(doc, "## 5. What is in each category")
    expect("category census rows", len(cat_groups), len(doc_cat))

    for cat, group in cat_groups.items():
        sizes = sorted(e.size for e in group)
        total = sum(sizes)
        rows = [row for row in doc_cat
                if unquote(row.get("Category", "")) == cat]
        if len(rows) != 1:
            check(False, "category %s: expected one row in the census, got %d"
                  % (cat, len(rows)))
            continue
        row = rows[0]
        expect("category %s" % cat,
               (len(group), total, sizes[0], sizes[len(sizes) // 2], sizes[-1]),
               (number(row["Entries"]), number(row["Total bytes"]),
                number(row["Smallest"]), number(row["Median"]),
                number(row["Largest"])))

    # -- the reconstructed tree --------------------------------------------
    expected_tree: dict[str, int] = {}
    scopes: dict[str, dict[str | None, list]] = {
        "levels": collections.defaultdict(list),
        "banks": collections.defaultdict(list),
        "engine": collections.defaultdict(list),
    }
    for e in entries:
        kind, token = scope_of(e)
        scopes[kind][token].append(e)

    root = "IFRIT_BIN_PSP.BF"
    expected_tree[root] = len(entries)
    for kind in ("levels", "banks", "engine"):
        expected_tree["%s/%s" % (root, kind)] = \
            sum(len(v) for v in scopes[kind].values())
    for kind in ("levels", "banks"):
        for token in sorted(t for t in scopes[kind] if t):
            group = scopes[kind][token]
            expected_tree["%s/%s/%s" % (root, kind, token)] = len(group)
            by_cat: dict[str, list] = collections.defaultdict(list)
            for e in group:
                by_cat[e.category].append(e)
            for cat, es in by_cat.items():
                expected_tree["%s/%s/%s/%s" % (root, kind, token, cat)] = len(es)

    engine_group = scopes["engine"][None]
    by_cat = collections.defaultdict(list)
    for e in engine_group:
        by_cat[e.category].append(e)
    for cat, es in by_cat.items():
        expected_tree["%s/engine/%s" % (root, cat)] = len(es)

    doc_tree = tree_after(doc, "### 2.3 Reconstructed tree")
    expect("tree directories", len(expected_tree), len(doc_tree))
    for path in sorted(expected_tree):
        if path not in doc_tree:
            check(False, "tree: missing directory %s" % path)
        elif doc_tree[path] != expected_tree[path]:
            check(False, "tree: %s expected %d, got %d"
                  % (path, expected_tree[path], doc_tree[path]))
    for path in sorted(doc_tree):
        if path not in expected_tree:
            check(False, "tree: unexpected directory %s" % path)
    if all(path in doc_tree and doc_tree[path] == expected_tree[path]
           for path in expected_tree) and \
            all(path in expected_tree for path in doc_tree):
        check(True, "tree: %d directories match" % len(expected_tree))

    expect("level-scope entries", 183, expected_tree["%s/levels" % root])
    expect("bank-scope entries", 704, expected_tree["%s/banks" % root])
    expect("engine-scope entries", 124, expected_tree["%s/engine" % root])

    # -- the 40 largest entries --------------------------------------------
    top = sorted(entries, key=lambda e: (-e.size, e.index))[:40]
    doc_top = table_after(doc, "## 4. The 40 largest entries")
    expect("largest-entry rows", 40, len(doc_top))
    for rank, e in enumerate(top, 1):
        rows = [row for row in doc_top if number(row.get("Rank", "0")) == rank]
        if len(rows) != 1:
            check(False, "top %d: expected one row, got %d" % (rank, len(rows)))
            continue
        row = rows[0]
        expect("top %d name" % rank, e.name, unquote(row["Entry"]))
        expect("top %d size" % rank, e.size, number(row["Bytes"]))
        expect("top %d MiB" % rank, "%.2f" % (e.size / 1048576), row["MiB"])
        expect("top %d directory" % rank, directory_of(e),
               unquote(row["Directory"]))

    # -- the ifrit record stream -------------------------------------------
    ifrit_total = 0
    ifrit_payloads = 0
    first_offsets: collections.Counter = collections.Counter()
    ifrit_max = (0, "")
    no_ifrit = []
    flags_same = 0
    flags_diff: collections.Counter = collections.Counter()
    for e in entries:
        payload = payloads[e.index]
        count = payload.count(eb.IFRIT_MAGIC_BYTES)
        ifrit_total += count
        if count:
            ifrit_payloads += 1
            first_offsets[payload.find(eb.IFRIT_MAGIC_BYTES)] += 1
            if count > ifrit_max[0]:
                ifrit_max = (count, e.name)
        else:
            no_ifrit.append(e.name)
        container.scan_ifrit(e)
        if e.ifrit_flags is None:
            continue
        if e.ifrit_flags == e.flags:
            flags_same += 1
        else:
            flags_diff[e.ifrit_flags] += 1

    expect("ifrit sentinels", 2918, ifrit_total)
    expect("payloads with an ifrit sentinel", 1006, ifrit_payloads)
    for offset in sorted(first_offsets):
        expect("first sentinel at payload offset %d" % offset,
               first_offsets[offset],
               {12: 5, 13: 296, 14: 704, 15: 1}.get(offset, -1))
    expect("densest payload", (58, "AIModels.bin"), ifrit_max)
    expect("payloads without an ifrit sentinel",
           ["ps2_new.ico", "InvalidName_fc000004.bin", "size.grs",
            "WOLInfo.bin", "IncrementalBinInfo.bin"],
           no_ifrit)
    expect("ifrit_flags equal to the TOC flags", 914, flags_same)
    expect("ifrit_flags exceptions", {0x470087DC: 84, 0xFA000004: 8},
           dict(flags_diff))

    # -- embedded resource-type markers ------------------------------------
    doc_markers = table_after(doc, "The resource-type markers embedded in the payloads")
    expect("marker census rows", len(MARKERS), len(doc_markers))
    for marker in MARKERS:
        occurrences = 0
        owners = 0
        owner_bytes = 0
        for e in entries:
            count = payloads[e.index].count(marker)
            if count:
                occurrences += count
                owners += 1
                owner_bytes += e.size
        rows = [row for row in doc_markers
                if unquote(row.get("Marker", "")) == marker.decode()]
        if len(rows) != 1:
            check(False, "marker %s: expected one row in the census, got %d"
                  % (marker.decode(), len(rows)))
            continue
        row = rows[0]
        expect("marker %s occurrences" % marker.decode(),
               occurrences, number(row["Occurrences"]))
        expect("marker %s payloads" % marker.decode(),
               owners, number(row["Payloads"]))
        expect("marker %s payload bytes" % marker.decode(),
               owner_bytes, number(row["Payload bytes"]))

    # -- compression / encryption ------------------------------------------
    for label, magic in KNOWN_MAGICS:
        hits = [e.name for e in entries
                if payloads[e.index].startswith(magic)]
        expect("payloads starting with %s" % label, 0, len(hits))

    expect("payloads containing a RIFF header", 0,
           sum(1 for e in entries if b"RIFF" in payloads[e.index]))

    psmf_hits = []
    for e in entries:
        payload = payloads[e.index]
        start = 0
        while True:
            position = payload.find(b"PSMF", start)
            if position < 0:
                break
            psmf_hits.append((e.name, position))
            start = position + 1
    expect("PSMF byte sequences inside payloads", 1, len(psmf_hits))
    if psmf_hits:
        expect("the PSMF byte sequence", ("Warrior_wow_0800b9de.bin", 1819888),
               psmf_hits[0])

    entropies = sorted((entropy(payloads[e.index]), e.name)
                        for e in entries if e.size > 0)
    mean_entropy = sum(value for value, _ in entropies) / len(entropies)
    expect("minimum payload entropy", 3.044, round(entropies[0][0], 3))
    expect("maximum payload entropy", 7.878, round(entropies[-1][0], 3))
    expect("mean payload entropy", 6.357, round(mean_entropy, 3))

    # -- duplicate blobs ----------------------------------------------------
    prefix_groups: dict[tuple, list] = collections.defaultdict(list)
    full_groups: dict[tuple, list] = collections.defaultdict(list)
    for e in entries:
        payload = payloads[e.index]
        prefix_groups[(e.size, hashlib.sha256(payload[:64]).hexdigest())].append(e)
        full_groups[(e.size, hashlib.sha256(payload).hexdigest())].append(e)
    prefix_dupes = [group for group in prefix_groups.values() if len(group) > 1]
    full_dupes = [group for group in full_groups.values() if len(group) > 1]

    expect("entries sharing size and first 64 bytes", 3, len(prefix_dupes))
    expect("byte-identical payload pairs", 0, len(full_dupes))

    doc_dupes = table_after(doc, "### 6.2 Three pairs share a prefix")
    expect("duplicate-pair rows", len(prefix_dupes), len(doc_dupes))
    for group in prefix_dupes:
        names = sorted(e.name for e in group)
        first = payloads[group[0].index]
        second = payloads[group[1].index]
        shared = 0
        while shared < len(first) and shared < len(second) and \
                first[shared] == second[shared]:
            shared += 1
        rows = [row for row in doc_dupes
                if [unquote(part) for part in row.get("Entries", "").split("/")]
                == names]
        if len(rows) != 1:
            check(False, "prefix-sharing pair %s / %s: expected one row, got %d"
                  % (names[0], names[1], len(rows)))
            continue
        row = rows[0]
        expect("prefix-sharing pair %s size" % names[0],
               group[0].size, number(row["Size"]))
        expect("prefix-sharing pair %s identical bytes" % names[0],
               shared, number(row["Identical bytes"]))

    # -- the engine's virtual paths ----------------------------------------
    wol = next(e for e in entries if e.name == "WOLInfo.bin")
    wol_paths = re.findall(rb"ROOT/[ -~\x80-\xff]{3,120}", payloads[wol.index])
    folders: collections.Counter = collections.Counter()
    for path in set(wol_paths):
        folders[path.decode("latin-1").split("/")[4]] += 1
    expect("WOLInfo virtual paths", 84, len(wol_paths))
    expect("WOLInfo level folders",
           {"000_Global": 6, "100 - The Oasis": 21,
            "200 - Palace Gardens": 21, "300 - Underground": 17,
            "400 - Sanctuary": 19},
           dict(folders))

    # -- localisation tokens ------------------------------------------------
    locale_rows = []
    for e in entries:
        tokens = sorted({token.decode("latin-1")
                         for token in LOCALE_RE.findall(payloads[e.index])})
        if tokens:
            locale_rows.append((e.name, tokens))
    expect("localisation tokens",
           [("_fd2a0004.bin", ["[Fre-1927]"]),
            ("_fd3a0004.bin", ["[Spa-1927]"]),
            ("_fd4a0004.bin", ["[Ita-2683]"]),
            ("_fd5a0004.bin", ["[Ger-1927]"]),
            ("_fd6a0004.bin", ["[Dut-1927]"]),
            ("_fd7a0004.bin", ["[Rus-1927]"])],
           locale_rows)

    # -- the engine-data entries quoted in section 5.8 ----------------------
    by_name = {e.name: e for e in entries}
    engine_data = {
        "Core_wow_fa000005.bin": 43588,
        "Global_wow_66038e5e.bin": 18538,
        "AIModels.bin": 1188072,
        "size.grs": 8056,
        "WOLInfo.bin": 43676,
        "IncrementalBinInfo.bin": 3959240,
        "Univers_oin_cc00008e.bin": 58,
        "InvalidName_fc000004.bin": 0,
    }
    for name, size in engine_data.items():
        expect("engine data %s" % name, size, by_name[name].size)

    # size.grs is a {flags, size} table that mirrors the TOC
    grs = payloads[by_name["size.grs"].index]
    pairs = [(int.from_bytes(grs[i:i + 4], "little"),
              int.from_bytes(grs[i + 4:i + 8], "little"))
             for i in range(0, len(grs), 8)]
    toc_sizes = {e.flags: e.size for e in entries}
    expect("size.grs pairs", 1007, len(pairs))
    expect("size.grs pairs matching TOC entries", 1007,
           sum(1 for flags, size in pairs if toc_sizes.get(flags) == size))

    # IncrementalBinInfo.bin is a flat GUID table
    incremental = payloads[by_name["IncrementalBinInfo.bin"].index]
    guid_tokens = re.findall(rb"[0-9A-F]{32}", incremental)
    expect("IncrementalBinInfo GUID tokens", 109643, len(guid_tokens))
    expect("IncrementalBinInfo printable fraction", 92.91,
           round(100.0 * printable_fraction(incremental), 2))

    # ps2_new.ico is a Jade texture header, not a Windows icon
    icon = payloads[by_name["ps2_new.ico"].index]
    expect("ps2_new.ico pixel block", 32768, len(icon) - 0x938)
    expect("ps2_new.ico texture records", 97, (0x934 - 0x1C) // 24)

    # -- prose figures ------------------------------------------------------
    expect_text("doc states the mesh-family entry count", "574 entries", doc)
    expect_text("doc states the Art family byte total", "38,675,031", doc)
    expect_text("doc states the Sound and Sfx byte total", "1,837,336", doc)
    expect_text("doc states the top-40 Art count", "34 of the 40", doc)
    expect_text("doc states the largest entry share", "5.29 %", doc)
    expect_text("doc states the incremental GUID token count",
                "109,643 GUID tokens", doc)
    expect_text("doc states the size.grs pair count", "1007", doc)

    # -- report -------------------------------------------------------------
    failures = [description for ok, description in checks if not ok]
    for ok, description in checks:
        print("%s %s" % ("ok  " if ok else "FAIL", description))
    print()
    print("%d/%d checks passed" % (len(checks) - len(failures), len(checks)))
    if failures:
        print("%d FAILURE(S):" % len(failures))
        for description in failures:
            print("  - %s" % description)
        return 1
    print("ALL CHECKS PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
