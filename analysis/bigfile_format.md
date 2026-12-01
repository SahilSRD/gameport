# Ubisoft Jade / ifrit "BIG" bigfile container — `IFRIT_BIN_PSP.BF`

Reverse-engineering notes for the bigfile container shipped as
`PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF` in *Prince of Persia: The Forgotten Sands*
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
| mtime | 2010-04-01 01:48:39 UTC |

---

## 2. Container map

```
0x00000000  +-------------------------------------------+
0x00000000  | Header (68 bytes)                         |
0x00000044  +-------------------------------------------+
0x00000044  | Table of contents: 1011 x {u32 off, u32 fl}|
             | 0x00001fdc: {0,0} terminator              |
0x00001fe4  +-------------------------------------------+
             | zero fill (516,188 bytes)                 |
0x00080040  +-------------------------------------------+
0x00080040  | Pre-GUID name record (88 bytes)            |
             |   -> describes TOC entry 0 ("ps2_new.ico") |
0x00080098  +-------------------------------------------+
0x00080098  | 1012 GUID/name records, 124 bytes each    |
             |   k=0..1009 real, k=1010 stub,           |
             |   k=1011 all-zero terminator              |
0x0009eac8  +-------------------------------------------+
             | zero fill (8,000,888 bytes)                |
0x00840040  +-------------------------------------------+
0x00840040  | Directory-tree stub (4 nodes x 0x54)       |
0x00840190  +-------------------------------------------+
             | zero fill (5,504,693 bytes)                |
0x00d80045  +-------------------------------------------+
0x00d80045  | Payload area: 1011 records                |
             |   {u32 size, size bytes of file content}   |
0x0552df12  +-------------------------------------------+  <- EOF
```

Totals:

* **1011** table-of-contents entries (= header field at `0x08` and `0x2c`).
* **74,877,830** bytes (`0x4768b86`) of payload data.
* Payload area spans `0x00d80045 … 0x0552df12`; the last payload ends
  **exactly** at EOF.

### 2.1 Byte accounting (complete)

| Component | Bytes |
|---|---|
| Header | 68 |
| TOC (1011 entries) | 8,088 |
| TOC terminator | 8 |
| Zero fill `0x1fe4 … 0x80040` | 516,188 |
| Pre-GUID record | 88 |
| GUID table (1012 x 124) | 125,488 |
| Zero fill `0x9eac8 … 0x840040` | 8,000,888 |
| Directory-tree stub | 336 |
| Zero fill `0x840190 … 0xd80045` | 5,504,693 |
| Payload bytes | 74,877,830 |
| u32 size fields (1011 x 4) | 4,044 |
| Inter-payload gaps | 279,419 |
| **Total** | **89,317,138** = file size |

All three zero-fill regions were verified to be entirely zero.

---

## 3. Header (file offset `0x00`)

All fields are little-endian `u32`.

| Offset | Value | Interpretation |
|---|---|---|
| `0x00` | `42 49 47 00` | Magic `"BIG\0"` |
| `0x04` | `42` (`0x2a`) | Format version |
| `0x08` | `1011` (`0x3f3`) | Entry count |
| `0x0c` | `4` | — |
| `0x10` | `0` | — |
| `0x14` | `0` | — |
| `0x18` | `0xffffffff` | Sentinel |
| `0x1c` | `0xffffffff` | Sentinel |
| `0x20` | `0x00010000` | — |
| `0x24` | `1` | — |
| `0x28` | `0xcc00008e` | Flags of the "root"/default resource class (= TOC[2] flags) |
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

First and last entries, with names resolved:

| TOC idx | Offset | Flags | Name |
|---|---|---|---|
| 0 | `0x00d80045` | `0xfc000000` | `ps2_new.ico` |
| 1 | `0x00d88985` | `0xfc000006` | `AIModels.bin` |
| 2 | `0x00eaaa75` | `0xcc00008e` | `Univers_oin_cc00008e.bin` |
| 3 | `0x00eaaab3` | `0xfc000004` | `InvalidName_fc000004.bin` (size 0) |
| 4 | `0x00eaaabb` | `0xfa000005` | `Core_wow_fa000005.bin` |
| 5 | `0x00f0f0dd` | `0xfd1a0004` | `_fd1a0004.bin` |
| 1007 | `0x0515aa26` | `0x470087dd` | `98_wol_470087dd.bin` |
| 1008 | `0x0515ab26` | `0xfc000002` | `size.grs` |
| 1009 | `0x0515caa6` | `0xfc000001` | `WOLInfo.bin` |
| 1010 | `0x05167546` | `0xfc000007` | `IncrementalBinInfo.bin` (ends at EOF) |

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
delimited by non-hex characters). The five entries without a token are
`ps2_new.ico`, `AIModels.bin`, `size.grs`, `WOLInfo.bin` and
`IncrementalBinInfo.bin`.

The high byte is a coarse type/class tag. There are **42 distinct high
bytes**:

| High byte | Count | | High byte | Count |
|---|---|---|---|---|
| `0x22` | 204 | | `0x02` | 6 |
| `0x18` | 186 | | `0x08` | 4 |
| `0x23` | 148 | | `0x3f` | 4 |
| `0x28` | 105 | | `0x0f` | 3 |
| `0x11` | 70 | | `0x1e` | 3 |
| `0x2f` | 35 | | `0xa3` | 3 |
| `0x43` | 35 | | `0x05` | 3 |
| `0x45` | 25 | | `0x7b` | 3 |
| `0x47` | 21 | | `0x20` | 3 |
| `0x29` | 20 | | `0x66` | 2 |
| `0x36` | 18 | | `0x4f` | 2 |
| `0x3c` | 18 | | `0x24` | 2 |
| `0x04` | 17 | | `0xcc` | 1 |
| `0x39` | 10 | | `0xfa` | 1 |
| `0x41` | 9 | | `0x25` | 1 |
| `0xdc` | 9 | | `0x0a` | 1 |
| `0xfd` | 8 | | `0x30` | 1 |
| `0x26` | 7 | | `0x0d` | 1 |
| `0x4b` | 7 | | `0x09` | 1 |
| `0xfc` | 6 | | `0x1b` | 1 |
| `0x06` | 6 | | `0x2b` | 1 |

All **1011** full 32-bit flag values are distinct. The low 24 bits are unique
for 1006/1011 entries (5 collisions), i.e. the flags value is effectively a
resource key. The five low-24 collisions are:

```
low24=0x0006ff  GPO_SFX_Rotating_Spike_Pillars_wow_dc0006ff.bin | 03_wol_430006ff.bin
low24=0x0087bb  410_Global_Sfx_wow_280087bb.bin               | 98_Design_wow_470087bb.bin
low24=0x0087b5  01_Sfx_wow_280087b5.bin                       | 98_Sfx_wow_470087b5.bin
low24=0x0005bb  99_Sfx_wow_360005bb.bin                       | 530_Global_Design_wow_430005bb.bin
low24=0x0005d9  99_Zat_wow_360005d9.bin                       | 01_Rtc_wow_430005d9.bin
```

The flags value is **not** a CRC-32 of the filename and **not** a content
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
| `+0x14` | 4 | `0x4b9e7a55` | Timestamp (Unix) = 2010-03-15 18:20:05 UTC |
| `+0x18` | 64 | `ps2_new.ico` | Name, NUL-padded ASCII |

```
00800040  00 00 00 00 38 89 00 00 ff ff ff ff ff ff ff ff  |....8...........|
00800050  03 00 00 00 55 7a 9e 4b 70 73 32 5f 6e 65 77 2e  |....Uz.Kps2_new.|
00800060  69 63 6f 00 00 00 00 00 00 00 00 00 00 00 00 00  |ico.............|
```

### 5.2 GUID records at `0x80098` (124 bytes each)

The table occupies **1012 slots** (`0x80098 … 0x9eac8`):

* Slots `k = 0 … 1009` — real records, describing TOC entries `1 … 1010`.
* Slot `k = 1010` at `0x9e9d0` — a **stub**: carries the GUID
  `E43BE0F047CE41B1D222072CCEB60792` but has size `0`, an empty name and all
  other fields zero. It is not referenced by any TOC entry.
* Slot `k = 1011` at `0x9ea4c` — the **all-zero terminator** (GUID, size and
  name all empty).

**Slot `k` describes TOC entry `k+1`** — the TOC is shifted by one relative
to this table because entry 0 is described by the pre-GUID record above.

| Offset | Size | Field |
|---|---|---|
| `+0x00` | 4 | `u32 index` — always `1` for real records, `0` for the terminator |
| `+0x04` | 32 | GUID, 32 uppercase ASCII hex characters, no NUL |
| `+0x24` | 4 | `u32` — always `0` (all 1012 slots) |
| `+0x28` | 4 | `u32 size` — payload size |
| `+0x2c` | 4 | `u32 file_id` — equals `k + 2` |
| `+0x30` | 4 | `u32 parent` — equals `k` (`0xffffffff` for `k = 0`) |
| `+0x34` | 4 | `u32` — always `1` for real records, `0` for stub/terminator |
| `+0x38` | 4 | `u32 timestamp` (Unix) |
| `+0x3c` | 64 | Name, NUL-padded ASCII |

```
00080098  01 00 00 00 32 39 39 34 45 45 39 35 46 44 39 34  |....2994EE95FD94|
000800a8  32 36 43 45 33 37 30 37 39 45 33 41 46 37 35 43  |26CE37079E3AF75C|
000800b8  38 34 32 42 00 00 00 00 e8 20 12 00 02 00 00 00  |842B..... ......|
000800c8  ff ff ff ff 01 00 00 00 e1 ec b3 4b 41 49 4d 6f  |...........KAIMo|
000800d8  64 65 6c 73 2e 62 69 6e 00 00 00 00 00 00 00 00  |dels.bin........|
```

Last real record (`k = 1009`, `IncrementalBinInfo.bin`) and the stub/terminator:

```
0009e954  01 00 00 00 37 36 35 32 36 43 41 37 39 34 43 43  |....76526CA794CC|
0009e964  41 33 43 41 38 44 45 43 46 38 43 31 37 35 44 35  |A3CA8DECF8C175D5|
0009e974  38 44 45 43 00 00 00 00 c8 69 3c 00 ff ff ff ff  |8DEC.....i<.....|
0009e984  f1 03 00 00 01 00 00 00 67 ed b3 4b 49 6e 63 72  |........g..KIncr|
0009e994  65 6d 65 6e 74 61 6c 42 69 6e 49 6e 66 6f 2e 62  |ementalBinInfo.b|
0009e9a4  69 6e 00 00 00 00 00 00 00 00 00 00 00 00 00 00  |in..............|
...
0009e9d0  01 00 00 00 45 34 33 42 45 30 46 30 34 37 43 45  |....E43BE0F047CE|
0009e9e0  34 31 42 31 44 32 32 32 30 37 32 43 43 45 42 36  |41B1D222072CCEB6|
0009e9f0  30 37 39 32 00 00 00 00 00 00 00 00 00 00 00 00  |0792............|
```

Verified relations over all 1012 slots:

* `file_id == k + 2` for `k = 0 … 1008`; `k = 1009` has
  `file_id = 0xffffffff`; `k = 1010/1011` have `0`.
* `parent == k` for `k = 1 … 1009`; `k = 0` has `parent = 0xffffffff`;
  `k = 1010/1011` have `0`.
* `+0x34 == 1` for `k = 0 … 1009`; `0` for `k = 1010/1011`.
* `+0x00 == 1` for `k = 0 … 1010`; `0` for the terminator.
* `+0x24` is `0` in **all** 1012 slots.
* Timestamps for the 1010 real records run `0x4bb3ece1 … 0x4bb3ed67`
  (112 distinct values) = 2010-04-01 00:46:25 … 00:48:39 UTC, matching the
  file mtime. The stub and terminator carry timestamp `0`.

### 5.3 GUID semantics

There are **1011** distinct non-empty GUIDs in the file (1010 real records +
the one stub). They are **not** the MD5 or SHA-1 of the payload, and not a
CRC-32 of the name. They also do **not** appear in `IncrementalBinInfo.bin`,
whose own GUID space (71,334 distinct 32-hex tokens) is completely disjoint
from this table. The GUIDs are engine-assigned resource identifiers rather
than content digests.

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

All 1011 names are unique, non-empty, printable ASCII, length 8 … 47
(mean 25.5), and contain no path separators — so they are safe to use
directly as filenames.

---

## 6. Payload records — how the data is stored

**The payloads are stored raw: not compressed and not encrypted.**

Each TOC `payload_offset` points at a record:

```
+0x00  u32  size          <- byte count of the payload that follows
+0x04  ...  payload bytes <- exactly `size` bytes, verbatim file content
```

The 4-byte size prefix is **framing, not file content**: the extractor writes
`bytes[offset+4 : offset+4+size]`.

Worked example — TOC entry 4, `Core_wow_fa000005.bin`, offset `0x00eaaabb`:

```
00eaaabb  44 aa 00 00 dc 16 01 00 38 aa 00 00 00 17 bc 00  |D.......8.......|
00eaaacb  00 00 99 c0 ff ee 05 00 00 fa 2e 77 6f 77 0b 00  |...........wow..|
00eaaadb  00 00 04 00 00 00 06 00 00 fa ff ff ff ff 43 6f  |..............Co|
00eaaaeb  72 65 00 77 6f 77 00 20 15 00 00 02 fa 00 00 80  |re.wow. ........|
```

* `u32` at `0x00eaaabb` = `0x0000aa44` = 43,588 = the payload length.
* Payload bytes begin at `0x00eaaabf`.
* Payload byte 0 is `0xdc` (`u32` at `+0x00` = `0x000116dc`).
* `u32` at payload `+0x04` = `0x0000aa38` = 43,576 = **size − 12**, i.e. an
  inner "remaining length" field.
* At payload offset 14 sits the sentinel `99 c0 ff ee` (`0x99c0ffee`),
  immediately followed by `u32 0xfa000005`, which is exactly this entry's
  TOC flags.
* The four bytes before the sentinel are `00 17 bc 00` (the `+0x08` aux
  field); the byte immediately before the sentinel is always `0x00`.

A second worked example — TOC entry 5, `_fd1a0004.bin`, offset `0x00f0f0dd`:

```
00f0f0dd  d1 a8 00 00 07 46 01 00 c5 a8 00 00 00 06 08 00  |.....F..........|
00f0f0ed  00 00 99 c0 ff ee 04 00 00 fa 66 60 00 26 2e 74  |..........f`.&.t|
00f0f0fd  78 67 40 00 00 00 6c 02 7d 01 67 ae 02 75 68 dd  |xg@...l.}.g..uh.|
```

`u32` at `0x00f0f0dd` = `0x0000a8d1` = 43,217 = payload length. Payload
`+0x04` = `0x0000a8c5` = size − 12. Sentinel at payload offset 14, followed
by `0xfa000004` — a *nested* flags word that differs from this entry's TOC
flags `0xfd1a0004` (see §6.4).

### 6.1 Compression / encryption: ruled out

* **zlib (raw-deflate and zlib-wrapped), gzip, bzip2, LZMA, xz** were
  attempted on the exact payload body of all 1011 entries:
  * exact-body raw-deflate: **52 hits**, every one decompressing to 0–32
    bytes of noise (empty-stream artifacts), never round-tripping;
  * prefix-skipped (1…16 bytes) raw-deflate: **323 hits**, max output
    **116** bytes;
  * gzip: 1 hit (0 bytes out); bz2: 1 hit (0 bytes out);
  * lzma: 0 hits; xz: 0 hits.
  No genuine decompression exists.
* **Shannon entropy** of payload bodies: min `3.044`
  (`IfritTales_wol_2600ca22.bin`), max `7.878`
  (`02_Design_wow_1801dfc9.bin`), mean `6.357`. **No body exceeds 7.9**,
  so nothing is encrypted or otherwise high-entropy obfuscated.
* Payload bodies contain directly readable strings (`Core`, `wow`,
  `UIComponentDrawer`, `SubtitleFrame`, `LevelInfo`, `Reward`,
  `PlaceHolder`, `Skip_Test`, `Autosave`, `Russian`, `RubaiPoem`).

### 6.2 Payload layout (inner ifrit stream)

Every payload begins with a 12-byte header:

| Payload offset | Size | Field |
|---|---|---|
| `+0x00` | 4 | `u32 kind` — `0xe0` for 295 entries, `0x20000` for 169, otherwise varies (475 distinct values overall) |
| `+0x04` | 4 | `u32 length` — equals `size − 12` for 837 of 1011 entries |
| `+0x08` | 4 | `u32 aux` — e.g. `0x00080600`, `0x0000bc17`, `0x0000bc0f` |
| `+0x0c` | 4 | `u32` — usually `0` |
| `+0x0d…` | | the sentinel `0x99c0ffee` appears at payload offset 12, 13, 14 or 15 |

The 174 entries where `+0x04 != size − 12` are the 169 `0x20000`-family
entries plus `ps2_new.ico`, `InvalidName_fc000004.bin` (an empty payload),
`size.grs`, `WOLInfo.bin` and `IncrementalBinInfo.bin`.

The sentinel `0x99c0ffee` appears **2,924 times in the whole file**, 2,918 of
them inside payload bodies (the other 6 are in the unreferenced residual
region described in §8). 1006 payloads contain at least one sentinel; 497
contain more than one, up to 58 in a single payload. The five payloads with
no sentinel at all are `ps2_new.ico`, `InvalidName_fc000004.bin` (empty),
`size.grs`, `WOLInfo.bin` and `IncrementalBinInfo.bin`.

By payload offset, the first sentinel sits at:

| Offset | Payloads |
|---|---|
| 12 | 5 |
| 13 | 296 |
| 14 | 704 |
| 15 | 1 |

Payloads contain a sequence of nested records, each introduced by the
`0x99c0ffee` sentinel followed by a flags word:

```
+0x0e  99 c0 ff ee   sentinel
+0x12  05 00 00 fa   u32 flags (0xfa000005)
+0x16  2e 77 6f 77   ".wow"  (resource extension)
+0x1a  0b 00 00 00   u32
+0x1e  04 00 00 00   u32
+0x22  06 00 00 fa   u32 flags of a nested sub-resource
+0x26  ff ff ff ff   u32 -1
+0x2a  43 6f 72 65   "Core"
```

### 6.3 The four header families

| Family | Count | `body[0:4]` | Sentinel offset | Notes |
|---|---|---|---|---|
| A | 295 | `0x000000e0` | 13 | `body[8:12] == 0x0000bc0f` in all 295; `body[4:8] == size−12` in all 295; `body[21:25] == ".wow"` in all 295 |
| B | 169 | `0x00020000` | 14 (168), 15 (1) | `body[4:8] != size−12` |
| C | 449 | varies | 14 | `body[22:26] == ".wow"` in all 449; `body[4:8] == size−12` |
| D | 93 | varies | 14 (87), 12 (5), 13 (1) | mixed |

Example family A head (`Base_wow_66038e8a.bin`, TOC idx 23):

```
e0 00 00 00 | 65 00 00 00 | 0f bc 00 00 | 00 | 99 c0 ff ee | 8a 8e 03 66 | ".wow" ...
```

Example family C head (`Core_wow_fa000005.bin`, TOC idx 4):

```
dc 16 01 00 | 38 aa 00 00 | 00 17 bc 00 | 00 | 99 c0 ff ee | 05 00 00 fa | ".wow" ...
```

### 6.4 Inner flags vs. TOC flags

For 914 of the 1006 sentinel-bearing entries, the flags word immediately
after the first sentinel equals the entry's TOC flags. The **92 exceptions**
are nested sub-resources whose flags differ from the parent's. Every one of
them collapses onto just **two** inner values — `0x470087dc` and
`0xfa000004`:

| TOC high byte | Inner flags | Count |
|---|---|---|
| `0x22` | `0x470087dc` | 20 |
| `0x18` | `0x470087dc` | 18 |
| `0x23` | `0x470087dc` | 10 |
| `0x28` | `0x470087dc` | 9 |
| `0xfd` | `0xfa000004` | 8 |
| `0x11` | `0x470087dc` | 6 |
| `0x2f` | `0x470087dc` | 3 |
| `0x43` | `0x470087dc` | 3 |
| `0x06` | `0x470087dc` | 2 |
| `0x26` | `0x470087dc` | 2 |
| `0x36` | `0x470087dc` | 2 |
| `0x3c` | `0x470087dc` | 2 |
| `0x3f` | `0x470087dc` | 2 |
| `0x45` | `0x470087dc` | 2 |
| `0x47` | `0x470087dc` | 2 |
| `0x39` | `0x470087dc` | 1 |

The `0xfd` group is the eight `_fd1a0004.bin` … `_fd8a0004.bin` entries
(TOC `0xfdXX0004` → inner `0xfa000004`). The `0x470087dc` group is 84 entries
whose TOC flags have high bytes `0x06`, `0x11`, `0x18`, `0x22`, `0x23`, `0x26`,
`0x28`, `0x2f`, `0x36`, `0x39`, `0x3c`, `0x3f`, `0x43`, `0x45`, `0x47` — e.g.
`Global_wow_66038e5e.bin`, TOC `0x66038e5e` → inner `0x470087dc`.

---

## 7. Directory tree stub at `0x840040`

A small, separate directory index describing the virtual filesystem roots.
Four nodes, each 84 bytes (`0x54`): six `u32` header fields followed by a
NUL-terminated name at node offset `+0x18`.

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

Node header values (`u32` at node+`0x00` … node+`+0x14`):

| Node | Offset | Name | u32 values |
|---|---|---|---|
| 0 | `0x840040` | `ROOT` | `00000000 ffffffff 00000002 ffffffff ffffffff ffffffff` |
| 1 | `0x840094` | `Bin` | `00000000 000003f2 ffffffff 00000002 ffffffff 00000000` |
| 2 | `0x8400e8` | `EngineDatas` | `00000000 ffffffff 00000003 ffffffff 00000001 00000000` |
| 3 | `0x84013c` | `04 Technical Bank` | `00000000 00000000 ffffffff ffffffff ffffffff 00000002` |

The tree region spans `0x840040 … 0x840190` (336 bytes = 4 x 0x54).

---

## 8. Residual / unindexed bytes

The payload records are laid out contiguously with a **4-byte gap** between
consecutive records in 1000 of the 1011 cases, plus three larger gaps:

| Gap | Size | Contents |
|---|---|---|
| `0x00eb5503 … 0x00ef88b1` | 275,374 | Six stale copies of `_fd*`-style payloads, each `99 c0 ff ee 04 00 00 fa …` framed — superseded revisions not referenced by any TOC entry |
| `0x00f03d80 … 0x00f03da5` | 37 | Tail of the preceding `_fd8a` record |
| `0x00f0f0d5 … 0x00f0f0dd` | 8 | Tail of the preceding `_fd1a` record |

All 1000 four-byte gaps contain exactly `00 00 00 00`.

Total unindexed bytes inside the payload area: **279,419**.
The remaining ~13.5 MB between the end of the name table (`0x9eac8`) and the
start of the payload area (`0xd80045`) is zero fill apart from the directory
stub at `0x840040`.

### 8.1 The two small gaps are payload tails, not padding

The 37-byte gap at `0xf03d80` is byte-identical to the last 33 bytes of the
`_fd7a0004.bin` payload followed by 4 zero bytes:

```
gap       = 29 4d 00 37 cd 07 17 29 4d 00 d0 dd 1d 10 29 4c 00 05 f0 27 00 00 fe ff ff 09 11 00 00 00 00 00 00 00 00 00 00
payload[-33:] = 29 4d 00 37 cd 07 17 29 4d 00 d0 dd 1d 10 29 4c 00 05 f0 27 00 00 fe ff ff 09 11 00 00 00 00 00 00
gap[33:] = 00 00 00 00
```

The 33 bytes correspond exactly to the size discrepancy of `_fd7a0004.bin`
(`0xb4ec` vs `0xb4cb` = +33). The 8-byte gap at `0xf0f0d5` matches the
`_fd8a0004.bin` discrepancy (`0xb334` vs `0xb32c` = +8) in the same way:

```
gap       = 09 11 00 00 00 00 00 00
payload[-8:]  = 09 11 00 00 00 00 00 00
```

This confirms the three "size mismatch" entries in §5.4 are cases where the
name-table size field records a *previous, longer* revision of the payload
and the leftover tail was never reclaimed.

### 8.2 The six stale blocks in the residual region

The 275,374-byte residual between `Core_wow` (TOC[4]) and `_fd7a` (TOC[11])
contains six superseded `_fd*` blocks:

| Block | Offset | Length | A | B | Live counterpart | Live B | Live len |
|---|---|---|---|---|---|---|---|
| 0 | `0xeb5503` | 43,129 | `0x00014607` | `0x0000a865` | `_fd1a0004.bin` | `0x0000a8c5` | 43,217 |
| 1 | `0xebfd7c` | 47,437 | `0x00016e25` | `0x0000b939` | `_fd2a0004.bin` | `0x0000b987` | 47,507 |
| 2 | `0xecb6c9` | 45,262 | `0x000158aa` | `0x0000b0ba` | `_fd3a0004.bin` | `0x0000b129` | 45,365 |
| 3 | `0xed6797` | 46,374 | `0x000160ad` | `0x0000b512` | `_fd4a0004.bin` | `0x0000b558` | 46,436 |
| 4 | `0xee1cbd` | 46,591 | `0x00016811` | `0x0000b5eb` | `_fd5a0004.bin` | `0x0000b614` | 46,624 |
| 5 | `0xeed2bc` | 46,581 | `0x0001686f` | `0x0000b5dd` | `_fd6a0004.bin` | `0x0000b620` | 46,636 |

Each block starts with 8 zero bytes, then the live block's `A` value, a stale
`B` value, and then the same framing as the live entries:

```
00eb5503  00 00 00 00 00 00 00 00 07 46 01 00 65 a8 00 00  |.........F..e...|
00eb5513  00 06 08 00 00 00 99 c0 ff ee 04 00 00 fa 66 60  |..............f`|
00eb5523  00 26 2e 74 78 67 40 00 00 00 6c 02 7d 01 67 ae  |.&.txg@...l.}.g.|
```

Every block ends with the same 7-byte trailer `fe ff ff 09 11 00 00`
followed by zero padding (4 bytes for blocks 0–4, 8 bytes for block 5), and
each contains exactly one `.txg` and one `.txu` marker, matching the live
`_fd*` entries. The blocks are earlier revisions of the same six resources;
they are unreachable from the TOC.

---

## 9. Resource categories

All 1011 entries are `.bin` except `ps2_new.ico` (entry 0, `.ico`) and
`size.grs` (entry 1008, `.grs`). There is **no** ELF, JavaScript, JSON,
`.spe`, `.lua`, `.txt` or `.xml` content anywhere in the container.

### 9.1 Classification used by the extractor

`extract_bigfile.py` classifies each entry from its filename with a
deterministic rule set, producing **19 categories**:

| Category | Count | | Category | Count |
|---|---|---|---|---|
| wow | 208 | | Combat | 8 |
| Art | 97 | | Meta | 3 |
| Camera | 96 | | Icon | 1 |
| Sfx | 96 | | Model | 1 |
| Design | 95 | | oin | 1 |
| Sound | 95 | | fc000004 | 1 |
| Rtc | 95 | | Global | 1 |
| Zat | 95 | | | |
| wol | 84 | | | |
| Placeholder | 16 | | | |
| Manager | 10 | | | |
| LevelDelta | 8 | | | |

The rules are, in order: an explicit special-case table
(`ps2_new.ico`→Icon, `size.grs`/`WOLInfo.bin`/`IncrementalBinInfo.bin`→Meta,
`AIModels.bin`→Model); then the `_fdXX0004` pattern → LevelDelta; then a
family-token search over `Art, Camera, Design, Sound, Sfx, Rtc, Zat, Global,
Manager, Resources, Combat, Placeholder`; then a kind-token search over
`wow, wol, SFX, FX, SM, TX, UI, RTC, GPO`; and finally the second
underscore-separated token.

The raw filename *second token* histogram (a different, purely mechanical
split) has 61 distinct values, of which the largest are: `Global` 119,
`wow` 110, `wol` 84, `Art` 80, `Sfx`/`Design`/`Camera`/`Sound`/`Rtc`/`Zat`
78 each, `SFX` 28, `Placeholder` 16, `Manager` 10, `Combat` 8.

### 9.2 Notable individual entries

| TOC idx | Name | Size | Notes |
|---|---|---|---|
| 0 | `ps2_new.ico` | 35,128 | **Not** a standard Windows ICO — see §10.1 |
| 1 | `AIModels.bin` | 1,188,072 | 4th largest resource; AI model/mesh data |
| 1008 | `size.grs` | 8,056 | Resource-size index — see §10.2 |
| 1009 | `WOLInfo.bin` | 43,676 | World-object-list index — see §10.3 |
| 1010 | `IncrementalBinInfo.bin` | 3,959,240 | Largest entry; incremental-build GUID table — see §10.4 |

### 9.3 Largest entries

| Rank | Size | TOC idx | Name |
|---|---|---|---|
| 1 | 3,959,240 | 1010 | `IncrementalBinInfo.bin` |
| 2 | 1,879,154 | 438 | `Warrior_wow_0800b9de.bin` |
| 3 | 1,452,186 | 46 | `PrincePop0_wow_2300c3ec.bin` |
| 4 | 1,188,072 | 1 | `AIModels.bin` |
| 5 | 1,126,133 | 633 | `01_Art_wow_2301d394.bin` |

### 9.4 Printable fraction of representative entries

| TOC idx | Name | Size | Printable |
|---|---|---|---|
| 4 | `Core_wow_fa000005.bin` | 43,588 | 48.00 % |
| 1008 | `size.grs` | 8,056 | 27.48 % |
| 1009 | `WOLInfo.bin` | 43,676 | 27.07 % |
| 1010 | `IncrementalBinInfo.bin` | 3,959,240 | 92.91 % |

### 9.5 Embedded resource-type markers

Occurrences across all live payloads:

| Marker | Occurrences | Payloads |
|---|---|---|
| `.gao` | 1,140 | 613 |
| `.wow` | 1,088 | 996 |
| `.wol` | 84 | 1 (only `WOLInfo.bin`) |
| `.UHO` | 31 | 31 |
| `.txg` | 8 | 8 |
| `.txu` | 8 | 8 |
| `.w3D` | 6 | 6 |

### 9.6 Script-like content

Several payloads are compiled "script"/definition bundles rather than raw
assets. `Core_wow_fa000005.bin` contains the engine class names verbatim:

```
.wow   Core   UIComponentDrawer   _SubtitleFrame   __LevelInfo
__Reward   PlaceHolder   Autosave   DEF   Skip_Test
Russian   RubaiPoem   Combo   Patch   onlyDRINK
```

Seven payloads begin with the ASCII byte `{` (0x7b) or `[` (0x5b) — these
are the `0x0001xxxx`-style inner records whose first u32 happens to have a
printable low byte; they are binary, not source text.

---

## 10. Special payload formats

### 10.1 `ps2_new.ico` — a custom icon, not a Windows ICO

35,128 bytes. The first six bytes are `00 00 01 00 01 00`, which *look*
like a valid `ICONDIR` (`reserved=0, type=1, count=1`), but the
`ICONDIRENTRY` that follows is invalid (width/height `0x0000`, and a
`dwBytesInRes` of `0x60` against a 32,768-byte pixel block). It is really a
Jade texture-header structure:

| Offset | Size | Field |
|---|---|---|
| `0x00` | 2 | `u16` = 0 |
| `0x02` | 2 | `u16` = 1 |
| `0x04` | 2 | `u16` = 1 |
| `0x06` | 2 | `u16` = 0 |
| `0x08` | 2 | `u16` = 7 |
| `0x0a` | 2 | `u16` = 0 |
| `0x0c` | 4 | `f32` = 1.0 (`00 00 80 3f`) |
| `0x10` | 4 | `u32` = `0x60` |
| `0x14` | 4 | `u32` = `0xc39bda4c` |
| `0x18` | 4 | `u32` = `0x04000bc9` |
| `0x1c` | 97 x 24 | 97 texture records, each `{u32 view, u32 flags, u32, u32, u32, u32}` |
| `0x934` | 4 | `00 00 80 3f` (f32 1.0) |
| `0x938` | 32,768 | 16-bit pixel block = 128 x 128 pixels |

A typical texture record:

```
f0 00 00 00 | 04 00 00 00 | f3 04 67 08 | 4a 4a 4a 00 | c4 32 da 4c | cd 0c 00 04
```

The pixel block contains 997 distinct 16-bit values; the most common is
`0x7fff` (12,613 pixels).

### 10.2 `size.grs` — resource size index

8,056 bytes = **1007 pairs** of `{u32 flags, u32 size}`. Every pair's
`flags`/`size` matches a TOC entry exactly (1007/1007). The pairs are
ordered by TOC index as `[1, 2] + range(4, 1008) + [0]`, i.e. TOC indices
3, 1008, 1009 and 1010 are absent.

```
00000000  06 00 00 fc e8 20 12 00 8e 00 00 cc 3a 00 00 00  |..... ......:...|
00000010  05 00 00 fa 44 aa 00 00 04 00 1a fd d1 a8 00 00  |....D...........|
00000020  04 00 2a fd 93 b9 00 00 04 00 3a fd 35 b1 00 00  |..*.......:.5...|
```

The first pair is `{0xfc000006, 0x001220e8}` = TOC[1] `AIModels.bin` and its
size; the second is `{0xcc00008e, 0x3a}` = TOC[2] `Univers_oin_cc00008e.bin`.

### 10.3 `WOLInfo.bin` — world-object-list index

43,676 bytes.

```
00000000  54 00 00 80 01 00 00 00 3c 4c 01 06 06 00 00 00  |T.......<L......|
00000010  00 00 00 00 05 00 00 fa 5e 8e 03 66 6f 07 00 4f  |........^..fo..O|
00000020  6c f6 00 25 da 5d 05 0f 3b 4c 01 06 42 6f 6f 74  |l..%.]..;L..Boot|
00000030  4d 65 6e 75 2e 77 6f 6c 00 00 00 00 00 00 00 00  |Menu.wol........|
```

* Header: 5 × `u32` = `0x80000054`, `1`, `0x06014c3c`, `6`, `0`.
* Then **6 flag words** at `0x14`: `0xfa000005`, `0x66038e5e`, `0x4f00076f`,
  `0x2500f66c`, `0x0f055dda`, `0x06014c3b` — these are the TOC flags of
  `Core_wow_fa000005.bin`, `Global_wow_66038e5e.bin`,
  `Input_Manager_wow_4f00076f.bin`, `Audio_Managers_wow_2500f66c.bin`,
  `SaveGame_Manager_wow_0f055dda.bin` and `BootMenu_wow_06014c3b.bin`.
* From `0x2c` onward: **84 records**, each a `*.wol` filename (NUL-terminated,
  NUL-padded to a 32/33-byte slot) followed by a `ROOT/...` virtual path
  (NUL-terminated, 61–71 characters), followed by a variable-length binary
  blob. The 84 name/path pairs strictly alternate with no other printable
  tokens in between (90 printable runs of >= 8 characters total).

The virtual paths all begin `ROOT/EngineDatas/06 Levels/Game Maps/` and
resolve to five level folders:

| Level folder | Paths |
|---|---|
| `000_Global` | 6 |
| `100 - The Oasis` | 21 |
| `200 - Palace Gardens` | 21 |
| `300 - Underground` | 17 |
| `400 - Sanctuary` | 19 |

First and last paths:

```
ROOT/EngineDatas/06 Levels/Game Maps/000_Global/Menus/BootMenu/Global
ROOT/EngineDatas/06 Levels/Game Maps/400 - Sanctuary/420/Global/98
```

Forty-eight of the 84 `.wol` names carry a leading punctuation character
rather than a digit or letter — 20 start with `"`, 10 with `#`, 9 with `(`,
3 with `/`, and 2 each with `&`, `<` and `?` — e.g. `"01.wol`,
`&IfritMenu.wol`, `?PrinceSkinIfrit.wol`. The remaining 36 are plain: 27
start with a digit and 9 with a letter. The prefix is carried over from the
embedded ifrit record stream, not from the container's own naming scheme.

### 10.4 `IncrementalBinInfo.bin` — incremental-build GUID table

3,959,240 bytes, entropy 4.75, 92.91 % printable.

```
00000000  03 00 00 00 ef 03 00 00 f9 cd 00 02 03 00 00 00  |................|
00000010  f4 cd 00 02 32 42 34 45 44 32 35 37 33 32 32 33  |....2B4ED2573223|
00000020  35 35 44 42 34 35 35 39 37 46 32 31 37 38 36 41  |55DB45597F21786A|
00000030  32 44 33 39 f6 cd 00 02 33 43 44 45 45 42 39  |2D39....3CDEEB97|
00000040  43 43 34 33 33 32 43 35 30 30 39 37 32 45 38 45  |CC4332C500972E8E|
```

* Header: 5 × `u32` = `3`, `1007` (`0x3ef`), `0x0200cdf9`, `3`, `0x0200cdf4`.
* A 32-byte ASCII GUID at `0x14`: `2B4ED257322355DB45597F21786A2D39`.
* Then **109,643** 32-hex-character GUID tokens (71,334 distinct), each
  preceded by a `u32` key. Token-to-token strides are 36 bytes for 107,946
  of them, with 48 (905), 35 (387), 37 (304), 49 (91), 47 (8) and 60 (1)
  as exceptions. The first token is at `0x14`, the last at `0x3c69a4`, with
  4 trailing zero bytes.
* **None** of the container's own 1011 GUIDs appear in this table.

---

## 11. Extraction tool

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

### 11.1 Verified invocation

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
categories     : wow=208, Art=97, Camera=96, Sfx=96, Design=95, Sound=95, Rtc=95, Zat=95, wol=84, Placeholder=16, Manager=10, LevelDelta=8, Combat=8, Meta=3, Icon=1, Model=1, oin=1, fc000004=1, Global=1

extracted      : 1011 file(s) -> /tmp/opencode/big/out
manifest       : /tmp/opencode/big/manifest.json (1011 entries)
```

### 11.2 `--verify` output

```
TOC terminator : {0,0} found at 0x1fdc
name table     : 1012 x 124-byte slots, ends at 0x9eac8
size cross-check (GUID record size vs payload size): 1008/1011 match
  known container quirks (documented, not extraction errors):
    idx=3 InvalidName_fc000004.bin           record=0x4 payload=0x0
    idx=11 _fd7a0004.bin                      record=0xb4ec payload=0xb4cb
    idx=12 _fd8a0004.bin                      record=0xb334 payload=0xb32c
flags embedded in filename: 1006/1011 entries carry an 8-hex token, 0 mismatch
payload spans : 0 overlapping pairs
out-of-bounds  : 0 entries
duplicate names: 0
byte accounting: 74877830 payload bytes + 4044 size fields + 279419 gap bytes
last payload ends at 0x552df12 (file size 0x552df12)
verify         : 0 problem(s)
```

### 11.3 Round-trip verification

Re-read every payload from the container and compare against the written
files:

```
entries checked      : 1011
bytes compared       : 74877830
mismatches           : 0
manifest total       : 74877830
```

---

## 12. Open questions

* The exact semantics of the `0x99c0ffee` sub-record framing inside payloads
  (how the nested `u32 flags` words map to sub-resource offsets) is not
  fully resolved; the outer container framing is complete.
* The engine-assigned GUIDs are not content digests and their generating
  algorithm is unknown.
* The 275 KB residual region holds superseded `_fd*` revisions; which
  container generation produced them is unclear, but they are not reachable
  from the TOC.
* The inner structure of `WOLInfo.bin` blobs and of
  `IncrementalBinInfo.bin`'s per-token keys is not fully decoded.
