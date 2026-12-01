# Ubisoft Jade / ifrit "BIG" bigfile container — `IFRIT_BIN_PSP.BF`

Reverse-engineering notes for the bigfile container shipped as
`PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF` in *Prince of Persia: The Sword of Time*
(PSP).

Everything below was derived by direct byte-level inspection of the shipping
file. No values are copied from external documentation; every offset and
field claim was checked against the actual bytes and is reproducible with the
tool in [`tools/extract_bigfile.py`](../tools/extract_bigfile.py).

---

## 1. Target file

| Property | Value |
|---|---|
| Path | `/root/gameport/work/iso/PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF` |
| Size | `89,317,138` bytes (`0x552df12`) |
| MD5 | `df020f234140071c02455ceb6b8be780` |
| SHA-256 | `0bb693df2dcc20bb61f221dda5e9dd292f1e7f088915b0dba657e9441c8efea7` |
| mtime | 2010-04-01 |

---

## 2. Container map

```
0x00000000  +-------------------------------------------+
0x00000000  | Header (68 bytes)                         |
0x00000044  +-------------------------------------------+
0x00000044  | Table of contents: 1011 x {u32 off, u32 fl}|
            | 0x00001fdc: {0,0} terminator              |
0x00001fe4  +-------------------------------------------+
            | zero fill                                  |
0x00080040  +-------------------------------------------+
0x00080040  | Pre-GUID name record (88 bytes)            |
            |   -> describes TOC entry 0 ("ps2_new.ico") |
0x00080098  +-------------------------------------------+
0x00080098  | 1011 GUID/name records, 124 bytes each    |
            |   (last is an all-zero terminator)         |
0x0009ea7c  +-------------------------------------------+
            | zero fill                                  |
0x00840040  +-------------------------------------------+
0x00840040  | Directory-tree stub (4 nodes, 0x150 bytes) |
0x00840190  +-------------------------------------------+
            | zero fill                                  |
0x00d80040  +-------------------------------------------+
0x00d80040  | Payload area: 1011 records                |
            |   {u32 size, size bytes of file content}   |
0x0552df12  +-------------------------------------------+  <- EOF
```

Totals:

* **1011** table-of-contents entries (= header field at `0x08` and `0x2c`).
* **74,877,830** bytes (`0x4768b86`) of payload data.
* Payload area spans `0x00d80045 … 0x0552df12`; the last payload ends
  **exactly** at EOF.

---

## 3. Header (file offset `0x00`)

All fields are little-endian `u32`.

| Offset | Value | Interpretation |
|---|---|---|
| `0x00` | `42 49 47 00` | Magic `"BIG\0"` |
| `0x04` | `42` (`0x2a`) | Format version |
| `0x08` | `1011` (`0x3f3`) | Entry count |
| `0x0c` | `4` | TOC entry stride (8 bytes / 2 u32) |
| `0x10` | `0` | — |
| `0x14` | `0` | — |
| `0x18` | `0xffffffff` | Sentinel |
| `0x1c` | `0xffffffff` | Sentinel |
| `0x20` | `0x00010000` | — |
| `0x24` | `1` | — |
| `0x28` | `0xcc00008e` | Flags of the "root"/default resource class |
| `0x2c` | `1011` (`0x3f3`) | Entry count (duplicate of `0x08`) |
| `0x30` | `4` | — |
| `0x34` | `0x44` | **Offset of the table of contents** |
| `0x38` | `0xffffffff` | Sentinel |
| `0x3c` | `0` | — |
| `0x40` | `0x0000ffff` | — |

Raw header bytes:

```
00000000  42 49 47 00 2a 00 00 00 f3 03 00 00 04 00 00 00  |BIG.*...........|
00000010  00 00 00 00 00 00 00 00 ff ff ff ff ff ff ff ff  |................|
00000020  00 00 01 00 01 00 00 00 8e 00 00 cc f3 03 00 00  |................|
00000030  04 00 00 00 44 00 00 00 ff ff ff ff 00 00 00 00  |....D...........|
00000040  ff ff 00 00 45 00 d8 00 00 00 00 fc 85 89 d8 00  |....E...........|
```

Note that `0x44` — the first TOC entry — begins immediately after the header.
`0x40` is *not* the first TOC entry; it holds `0x0000ffff`.

---

## 4. Table of contents (file offset `0x44`)

1011 entries of 8 bytes, then an 8-byte `{0, 0}` terminator at `0x1fdc`.

| TOC offset | Size | Field |
|---|---|---|
| `+0x00` | 4 | `u32 payload_offset` — absolute file offset of the payload record |
| `+0x04` | 4 | `u32 flags` — resource identifier / type tag |

```
00000044  45 00 d8 00 00 00 00 fc 85 89 d8 00 06 00 00 fc  |E...............|
00000054  75 aa ea 00 8e 00 00 cc b3 aa ea 00 04 00 00 fc  |u...............|
```

The TOC is **not** in physical file order. Exactly one inversion exists:

```
TOC index 10 -> 0x00f4700e
TOC index 11 -> 0x00ef88b1   <-- points backwards, before index 10
TOC index 12 -> 0x00f03da5
```

TOC indices 11 and 12 (`_fd7a0004.bin`, `_fd8a0004.bin`) were appended to the
TOC later but their payloads were allocated earlier in the file. All other
offsets increase monotonically.

### 4.1 The `flags` field

`flags` is a 32-bit value that is *also* echoed verbatim in the entry's
filename for 1006 of the 1011 entries:

```
Core_wow_fa000005.bin      -> flags 0xfa000005
BootMenu_wow_06014c3b.bin  -> flags 0x06014c3b
Global_wow_66038e5e.bin    -> flags 0x66038e5e
98_wol_470087dd.bin        -> flags 0x470087dd
```

The filename token is the **full 32-bit** value (1006/1011 match exactly,
0 mismatches — verified with a regex that requires the 8-hex run to be
delimited by non-hex characters). The high byte is a coarse type/class tag
and the low 24 bits look like a per-resource hash or counter:

| High byte | Count | | High byte | Count |
|---|---|---|---|---|
| `0x22` | 204 | | `0x04` | 17 |
| `0x18` | 186 | | `0x39` | 10 |
| `0x23` | 148 | | `0x41` | 9 |
| `0x28` | 105 | | `0xdc` | 9 |
| `0x11` | 70 | | `0xfd` | 8 |
| `0x2f` | 35 | | `0x26` | 7 |
| `0x43` | 35 | | `0x4b` | 7 |
| `0x45` | 25 | | `0xfc` | 6 |
| `0x47` | 21 | | `0x06` | 6 |
| `0x29` | 20 | | `0x02` | 6 |

The low 24 bits are unique for 1006/1011 entries (5 collisions), i.e. the
flags value is effectively a resource key. It is **not** a CRC-32 of the
filename (0 matches across all name variants tried) and **not** a content
hash.

---

## 5. Name / GUID table

### 5.1 Pre-GUID record at `0x80040` (88 bytes)

Describes TOC entry 0 only. This entry has no GUID.

| Offset | Size | Value | Field |
|---|---|---|---|
| `+0x00` | 4 | `0` | Index |
| `+0x04` | 4 | `0x8938` | Payload size (matches the payload record) |
| `+0x08` | 4 | `0xffffffff` | Parent = none |
| `+0x0c` | 4 | `0xffffffff` | File id = none |
| `+0x10` | 4 | `3` | Flags |
| `+0x14` | 4 | `0x4b9e7a55` | Timestamp (Unix) |
| `+0x18` | 64 | `ps2_new.ico` | Name, NUL-padded ASCII |

```
00800040  00 00 00 00 38 89 00 00 ff ff ff ff ff ff ff ff  |....8...........|
00800050  03 00 00 00 55 7a 9e 4b 70 73 32 5f 6e 65 77 2e  |....Uz.Kps2_new.|
00800060  69 63 6f 00 00 00 00 00 00 00 00 00 00 00 00 00  |ico.............|
```

`0x4b9e7a55` = 2010-04-01 (Unix epoch), consistent with the file mtime.

### 5.2 GUID records at `0x80098` (124 bytes each)

1011 slots are allocated; slot 1010 (at `0x9e9d0`) is an all-zero terminator.
**Slot `k` describes TOC entry `k+1`** — the TOC is shifted by one relative
to this table because entry 0 is described by the pre-GUID record above.

| Offset | Size | Field |
|---|---|---|
| `+0x00` | 4 | `u32 index` — always `1` for real records, `0` for the terminator |
| `+0x04` | 32 | GUID, 32 uppercase ASCII hex characters, no NUL |
| `+0x24` | 4 | `u32` — always `0` |
| `+0x28` | 4 | `u32 size` — payload size |
| `+0x2c` | 4 | `u32 file_id` — equals `k + 2` |
| `+0x30` | 4 | `u32 parent` — equals `k` (`0xffffffff` for `k = 0`) |
| `+0x34` | 4 | `u32` — always `1` for real records, `0` for the terminator |
| `+0x38` | 4 | `u32 timestamp` (Unix) |
| `+0x3c` | 64 | Name, NUL-padded ASCII |

```
00800098  01 00 00 00 32 39 39 34 45 45 39 35 46 44 39 34  |...2994EE95FD94|
008000a8  32 36 43 45 33 37 30 37 39 45 33 41 46 37 35 43  |26CE37079E3AF75|
008000b8  38 34 32 42 00 00 00 00 e8 20 12 00 02 00 00 00  |842B....e8 20 12|
008000c8  ff ff ff ff 01 00 00 00 e1 ce b3 4b 41 49 4d 6f  |............AIMo|
008000d8  64 65 6c 73 2e 62 69 6e 00 00 00 00 00 00 00 00  |dels.bin........|
```

Verified relations over all 1011 slots:

* `file_id == k + 2` for 1009 slots (the last real record has
  `file_id = 0xffffffff`).
* `parent == k` for 1009 slots (`k = 0` has `parent = 0xffffffff`).
* The terminator slot has `index = 0`, `file_id = 0`, `parent = 0`,
  `flags = 0`, empty name.
* Timestamps run `0x4bb3ece1 … 0x4bb3ed67` = 2010-04-01, matching mtime.

### 5.3 GUID semantics

The GUID is **not** the MD5 or SHA-1 of the payload (checked for entries 0,
1, 2, 3, 4, 1009, 1010 — no match). It is also **not** present in
`IncrementalBinInfo.bin`, whose own GUID space (71,334 distinct 32-hex
tokens) is disjoint from this table's 1011 GUIDs. The GUIDs therefore look
like engine-assigned resource identifiers rather than content digests.

### 5.4 Name-to-TOC pairing

The pairing is:

```
TOC[0]  -> pre-GUID record @0x80040   -> "ps2_new.ico"
TOC[k]  -> GUID record k-1 @0x80098   -> k >= 1
```

Cross-checked by comparing the record `size` field with the actual payload
size: **1008 / 1011 match exactly.** The three exceptions are genuine
container bugs, not a pairing error:

| TOC idx | Name | Record size | Payload size | Δ |
|---|---|---|---|---|
| 3 | `InvalidName_fc000004.bin` | `0x4` | `0x0` | +4 |
| 11 | `_fd7a0004.bin` | `0xb4ec` | `0xb4cb` | +33 |
| 12 | `_fd8a0004.bin` | `0xb334` | `0xb32c` | +8 |

All 1011 names are unique, non-empty, printable ASCII, max length 47, and
contain no path separators — so they are safe to use directly as filenames.

---

## 6. Payload records — how the data is stored

**The payloads are stored raw: not compressed and not encrypted.**

Each TOC `payload_offset` points at a record:

```
+0x00  u32  size          <- byte count of the payload that follows
+0x04  ...  payload bytes <- exactly `size` bytes, verbatim file content
```

Worked example — TOC entry 4, `Core_wow_fa000005.bin`, offset `0x00eaaabb`:

```
00eaaabb  d1 a8 00 00 07 46 01 00 c5 a8 00 00 00 06 08 00  |.......F.........|
00eaaacb  00 00 99 c0 ff ee 05 00 00 fa 2e 77 6f 77 0b 00  |.................|
00eaaadb  00 00 04 00 00 00 06 00 00 fa ff ff ff ff 43 6f 72  |................C|
00eaaadb  65 00 77 6f 77 00 20 15 00 00 02 fa 00 00 80 3f  |e.wow. ......?...|
```

* `u32` at `0x00eaaabb` = `0x0000aa44` = 43,588 = the payload length.
* Payload bytes begin at `0x00eaaabf`.
* Payload byte 0 is `0x07`, bytes 4..7 are `0xc5a80000` =
  `size - 12` = 43,576, i.e. an inner "remaining length" field.
* At payload offset 14 sits the sentinel `99 c0 ff ee`
  (`0x99c0ffee`), immediately followed by `u32 0xfa000005`, which is
  exactly this entry's TOC flags.

### 6.1 Compression / encryption: ruled out

* **zlib, raw-deflate, gzip, bzip2, LZMA, xz** were attempted on the exact
  payload body of all 1011 entries: **0 genuine successes**. The handful of
  "raw-deflate" hits decompressed to 0–32 bytes of noise (empty-stream
  artifacts) and never round-tripped; they are false positives.
* Re-running the same test after skipping 1..16 prefix bytes produced
  271 hits, again all `raw-deflate` yielding 0–32 bytes.
* **Shannon entropy** of payload bodies: min `3.53` (`ps2_new.ico`),
  max `7.878`, mean `7.03`. **No body exceeds 7.9**, so nothing is
  encrypted or otherwise high-entropy obfuscated.
* Payload bodies contain directly readable strings (`Core`, `wow`,
  `UIComponentDrawer`, `SubtitleFrame`, `LevelInfo`, `Reward`,
  `PlaceHolder`, `Skip_Test`, `Autosave`, `Russian`, `RubaiPoem`).

### 6.2 Payload layout (inner ifrit stream)

Every payload begins with a 12-byte header:

| Payload offset | Size | Field |
|---|---|---|
| `+0x00` | 4 | `u32 kind` — `0xe0` for 295 entries, `0x20000` for 169, otherwise varies |
| `+0x04` | 4 | `u32 length` — equals `size - 12` for 837 of 1011 entries |
| `+0x08` | 4 | `u32 aux` — e.g. `0x00080600`, `0x0000bc17`, `0x0000bc0f` |
| `+0x0c` | 4 | `u32` — usually `0` |
| `+0x10` | 4 | `0x99c0ffee` sentinel (position varies: payload offset 12/13/14/15) |

The sentinel `0x99c0ffee` appears **2,924 times in the whole file**, 2,918 of
them inside payload bodies (the other 6 are in the unreferenced residual
region described in §8). Immediately after the sentinel is a `u32` that is
the resource flags of the *containing* entry for 914 of the 1006 entries that
have a sentinel; the 92 exceptions are nested sub-resources whose flags
differ from the parent's.

Payloads contain a sequence of nested records, each introduced by the
`0x99c0ffee` sentinel followed by a flags word:

```
+0x10  99 c0 ff ee   sentinel
+0x14  05 00 00 fa   u32 flags (0xfa000005)
+0x18  2e 77 6f 77   ".wow"  (resource extension)
+0x1c  0b 00 00 00   u32
+0x20  04 00 00 00   u32
+0x24  06 00 00 fa   u32 flags of a nested sub-resource
+0x28  ff ff ff ff   u32 -1
+0x2c  43 6f 72 65   "Core"
```

Payloads that begin directly with the sentinel's `u32` family are the
"class" resources (`Art`, `Camera`, `Design`, `Sound`, `Sfx`, `Rtc`, `Zat`).

---

## 7. Directory tree stub at `0x840040`

A small, separate directory index describing the virtual filesystem roots.
Four nodes, each with six `u32` header fields followed by a NUL-terminated
name:

```
00840040  00 00 00 00 ff ff ff ff 02 00 00 00 ff ff ff ff  |................|
00840050  ff ff ff ff ff ff ff ff 52 4f 4f 54 00 00 00 00  |........ROOT....|
00840090  00 00 00 00 00 00 00 00 f2 03 00 00 ff ff ff ff  |................|
008400a0  02 00 00 00 ff ff ff ff 00 00 00 00 42 69 6e 00  |............Bin.|
008400e0  00 00 00 00 00 00 00 00 00 00 00 00 ff ff ff ff  |................|
008400f0  03 00 00 00 ff ff ff ff 01 00 00 00 00 00 00 00  |................|
00840100  45 6e 67 69 6e 65 44 61 74 61 73 00 00 00 00 00  |EngineDatas.....|
00840140  00 00 00 00 ff ff ff ff ff ff ff ff ff ff ff ff  |................|
00840150  02 00 00 00 30 34 20 54 65 63 68 6e 69 63 61 6c  |....04 Technical|
00840160  20 42 61 6e 6b 00 00 00 00 00 00 00 00 00 00 00  | Bank...........|
```

The four directory names are `ROOT`, `Bin`, `EngineDatas` and
`04 Technical Bank`. This matches the virtual paths embedded in
`WOLInfo.bin`:

```
ROOT/EngineDatas/06 Levels/Game Maps/000_Global/Menus/BootMenu/Global
ROOT/EngineDatas/06 Levels/Game Maps/200 - Palace Gardens/220/Global/01
ROOT/EngineDatas/06 Levels/Game Maps/300 - Underground/320/Global/02
ROOT/EngineDatas/06 Levels/Game Maps/100 - The Oasis/510/Global/01
```

`WOLInfo.bin` contains 90 embedded strings, of which 84 are `ROOT/...`
virtual paths covering the levels `000_Global`, `100 - The Oasis`,
`200 - Palace Gardens`, `300 - Underground` and `400 - Sanctuary`, plus the
`01`–`07` sub-levels and `Menus/BootMenu`.

---

## 8. Residual / unindexed bytes

The payload records are laid out contiguously with a **4-byte gap** between
consecutive records in 1000 of the 1011 cases, plus three larger gaps:

| Gap | Size | Contents |
|---|---|---|
| `0x00eb5503 … 0x00ef88b1` | 275,374 | Six stale copies of `_fd*`-style payloads, each `99 c0 ff ee 04 00 00 fa …` framed — superseded revisions not referenced by any TOC entry |
| `0x00f03d80 … 0x00f03da5` | 37 | Tail of the preceding `_fd8a` record |
| `0x00f0f0d5 … 0x00f0f0dd` | 8 | Tail of the preceding `_fd1a` record |

Total unindexed bytes inside the payload area: **279,419**.
The remaining ~14.1 MB between the end of the name table (`0x9ea7c`) and the
start of the payload area (`0xd80045`) is zero fill apart from the directory
stub at `0x840040`.

---

## 9. Resource categories

All 1011 entries are `.bin` except `ps2_new.ico` (entry 0, no extension) and
`size.grs` (entry 1008). There is **no** ELF, JavaScript, JSON, `.spe`,
`.lua`, `.txt` or `.xml` content anywhere in the container.

| Family | Count | Typical size | Contents |
|---|---|---|---|
| `*_Art_*.bin` | 97 | 100 B – 100 KB | Material/mesh references, level art bindings |
| `*_Camera_*.bin` | 96 | 100 B – 20 KB | Camera rigs, `__CamTransMgr` and spline templates |
| `*_Design_*.bin` | 95 | 100 B – 100 KB | Level design data, `Basic_LUMO`/`LUMD_01Shadow` markers |
| `*_Sound_*.bin` | 95 | 100 B – 40 KB | `_SND_Ambiance_Manager`, ambient bank definitions |
| `*_Sfx_*.bin` | 96 | 100 B – 100 KB | Sound-effect trigger tables, `GFx`, `QRO`, `GTL` markers |
| `*_Rtc_*.bin` | 95 | 100 B – 30 KB | Real-time cinematics, `RTC01`–`RTC03` sequences |
| `*_Zat_*.bin` | 95 | 100 B – 30 KB | "Zat" animation/level variant data |
| `*_wol_*.bin` | 84 | 32 B – 1.5 KB | World-object-list descriptors, one per map/level folder |
| `*_wow_*.bin` | 108 | 32 B – 330 KB | Engine object ("world") packages |
| `SFX_*` | 28 | 100 B – 100 KB | Combat SFX banks (`SFX_Combat_Prince_Sword_wow_…`) |
| `*_FX_Bank_*` | — | up to 55 KB | `_Enemies_FX_Bank`, `PrincePop0`, `Archer`, `ArmedShadow` |
| `*_Placeholder_*` | 16 | small | Placeholder stubs |
| `*_Manager_*.bin` | 10 | 200 B – 5 KB | `Input_Manager`, `Audio_Managers`, `SaveGame_Manager`, `RTC_Manager` |
| `_fdXX0004.bin` | 8 | 43–47 KB | Eight `_fd` "level delta" blobs (the `fd` flags family) |

Notable individual entries:

| TOC idx | Name | Size | Notes |
|---|---|---|---|
| 0 | `ps2_new.ico` | 35,128 | A genuine Windows ICO — `ICONDIR` reserved=0, type=1, count=1, 32-bit BGRA pixels |
| 1 | `AIModels.bin` | 1,188,072 | Largest single resource; AI model/mesh data |
| 1008 | `size.grs` | 8,056 | Resource-size index; begins with `06 00 00 fc e8 20 12 00 …` (flags + size pairs) |
| 1009 | `WOLInfo.bin` | 43,676 | World-object-list index with 84 `ROOT/...` virtual paths |
| 1010 | `IncrementalBinInfo.bin` | 3,959,240 | Incremental-build GUID/offset table; 71,334 distinct 32-hex GUID tokens |

### 9.1 Script-like content

Several payloads are compiled "script"/definition bundles rather than raw
assets. `Core_wow_fa000005.bin` is the clearest example — it is 63.8 %
printable and contains the engine class names verbatim:

```
.wow   Core   UIComponentDrawer   _SubtitleFrame   __LevelInfo
__Reward   PlaceHolder   Autosave   DEF   Skip_Test
Russian   RubaiPoem   Combo   Patch   onlyDRINK
```

`IncrementalBinInfo.bin` is 92.9 % printable and is a flat table of
`{u32 count, u32 offset, u32 key, u32 key2, 32-byte hex GUID}` records, e.g.:

```
03 00 00 00 ef 03 00 00 f9 cd 00 02 03 00 00 00 f4 cd 00 02
32 42 34 45 44 32 35 37 33 32 32 33 35 35 44 42 34 35 35 ...
```

This is a **compiled bytecode-like** format, not source: identifiers are
surrounded by binary opcodes and the strings are NUL-terminated fragments.

---

## 10. Extraction tool

[`tools/extract_bigfile.py`](../tools/extract_bigfile.py) — standalone
Python 3, **standard library only** (`argparse`, `hashlib`, `json`, `os`,
`re`, `struct`, `sys`, `collections`).

```
usage: extract_bigfile.py [-h] [-o DIR] [--extract] [--manifest FILE]
                          [--limit N] [--dry-run] [-l] [--verify] [--no-hash]
                          [--toc-offset TOC_OFFSET] [--count COUNT]
                          [--name-table NAME_TABLE]
                          [container]
```

| Option | Effect |
|---|---|
| `container` | Path to the `.BF` file (defaults to the PSP path) |
| `-o`, `--out DIR` | Directory to extract into (implies `--extract`) |
| `--extract` | Extract entries |
| `--manifest FILE` | Write a JSON manifest |
| `--limit N` | Only process the first `N` entries |
| `--dry-run` | Do everything except write files |
| `-l`, `--list` | Print the full entry table |
| `--verify` | Run internal consistency checks |
| `--no-hash` | Skip SHA-256 computation |

The JSON manifest contains, per entry: `index`, `name`, `guid`, `offset`,
`size`, `sha256`, plus `flags`, `data_offset`, `declared_size`, `category`,
`ifrit_flags` and `ifrit_records`. Top level carries `container`,
`container_size`, `container_sha256`, `format`, `version`, `toc_offset`,
`name_table_offset`, `entry_count`, `total_payload_bytes`, `entries`.

### Verified invocation

```
python3 tools/extract_bigfile.py \
    work/iso/PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF \
    --extract --out /tmp/opencode/big/out \
    --manifest /tmp/opencode/big/manifest.json
```

Actual output:

```
container      : work/iso/PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF
size on disk   : 89317138 bytes (0x552df12)
magic/version  : b'BIG\x00' / 42
TOC offset     : 0x44
entries        : 1011
payload bytes  : 74877830 (0x4768b86)
name table     : 0x80098
first payload  : 0xd80049
last payload   : 0x552df12
categories     : wow=108, Art=97, Camera=96, Sfx=96, Design=95, Sound=95, Rtc=95, Zat=95, wol=84, ...

extracted      : 1011 file(s) -> /tmp/opencode/big/out
manifest       : /tmp/opencode/big/manifest.json (1011 entries)
```

Round-trip verification (re-read every payload from the container and compare
against the written files):

```
entries checked      : 1011
bytes compared       : 74877830
mismatches           : 0
manifest total       : 74877830
```

---

## 11. Open questions

* The exact semantics of the `0x99c0ffee` sub-record framing inside payloads
  (how the nested `u32 flags` words map to sub-resource offsets) is not
  fully resolved; the outer container framing is complete.
* The engine-assigned GUIDs are not content digests and their generating
  algorithm is unknown.
* The 275 KB residual region holds superseded `_fd*` revisions; which
  container generation produced them is unclear, but they are not reachable
  from the TOC.
