# PSP Sound Package Format — Prince of Persia: The Forgotten Sands

Reverse-engineering notes for the SOUND system of the PSP release.

```
PSP_GAME/USRDIR/sound/bin/PSP/Packages/      645 files, 166 MB
  *.spk    45    *.pk   158    *.lspk  210    *.lpk  231    *.bao   1
  layout:   204 files in the package root
            147 files in English/, 147 in French/, 147 in Spanish/
```

Tooling: `tools/extract_sound.py` (Python 3 stdlib + an `ffmpeg` subprocess).
Raw evidence scripts live in `/tmp/opencode/snd/`.

---

## 1. Summary

| Question | Answer |
|---|---|
| Is the payload encrypted? | **No.** Payloads are plain ATRAC3 inside RIFF/WAVE. |
| Is the 16-byte constant at `0x30` a key? | **No.** It is a static marker; it is *not* needed to decode anything. |
| Compression | Sony ATRAC3, WAVE format tag `0x0270`, 44100 Hz, 1 or 2 channels. |
| Container | 0x40-byte file header, `(id, size)` record table, contiguous record chain, cross-package link trailer. |
| Audio wrappers | Two forms: a bare RIFF payload, and a `09 00 10 00` container that interleaves **two** RIFF streams in 0xB6-byte blocks. |

Corpus totals (verified by the extractor): **17851 records** in 644 packages,
**1557 audio streams**, **0 malformed records**, **0 parse failures**.

---

## 2. Package file header (0x40 bytes)

Identical layout in all 644 non-`.bao` files.

| Offset | Size | Field | Notes |
|---|---|---|---|
| `0x00` | 4 | magic | `01 22 00 1e` (LE dword `0x1e002201`) |
| `0x04` | 4 | u32 | record-table size in bytes = `8 * record_count` |
| `0x08` | 4 | u32 | **absolute file offset** where the record chain ends |
| `0x0c` | 4 | u32 | zero |
| `0x10` | 16 | GUID A | per-file, high entropy |
| `0x20` | 16 | GUID B | per-file, high entropy |
| `0x30` | 16 | GUID C | constant in 394 files, per-file in 250 files |
| `0x40` | .. | record table | `record_count * (u32 id, u32 size)` |

Verification (`verify_final.py`, 644/644 files):

* `header[0x04] == 8 * record_count` — **644/644**
* walking the record chain reproduces `header[0x08]` exactly — **644/644**

### 2.1 The constant at `0x30`

```
86 2d f2 1d c4 e5 72 62 f1 d3 ff 84 43 29 77 32
```

Present at file offset `0x30` in **394** files. The other **250** files (the
222 `.lpk` localisation files plus 28 `.pk`) carry a *different* per-file
16-byte value there instead. Its position is exactly `0x30` in all 394
files that have it, and it appears **nowhere else** in the corpus — in
particular it is completely absent from the 250 files that lack it, so it
cannot be a key that is applied and then removed.

| Extension | files with the constant | total |
|---|---|---|
| `.spk` | 45 | 45 |
| `.pk` | 130 | 158 |
| `.lspk` | 210 | 210 |
| `.lpk` | 9 | 231 |

### 2.2 The 0x30 constant is NOT a key — crypto hypotheses rejected

All tested empirically (`crypto.py`, `crypto2.py`, `crypto3.py`, `resolve.py`)
and all **negative**:

* MD5 / SHA1 / SHA256 / SHA512 of 897 string variants (every package
  filename with and without extension, in several cases, plus common strings
  `sound`, `ubisoft`, `psp`, `atrac3`, `PoP`, `Prince of Persia`, `jade`,
  `sound.bin`, `Packages`) — no match.
* XOR of the per-file GUID A / GUID B with the constant — never yields a
  constant across files.
* The constant never reappears elsewhere in the 250 files that lack it, so it
  cannot be a key that is applied and then removed.
* **Decisive test:** payloads decode as plain ATRAC3-in-RIFF with **zero**
  decoder errors, using **no key, no IV, no decryption step at all**. See §5.

Conclusion: `0x30` is a static marker / build UUID.

### 2.3 Tags in GUID A / GUID B

Bytes `0x14` and `0x2c` hold a 4-byte tag:

| Tag | Files |
|---|---|
| `0f98cc08` | 493 |
| `1098cc08` | 147 |
| `0e98cc08` | 4 |

The `0x14` tag tracks the localisation exactly: all 147 `Spanish/` files
carry `1098cc08`, while `English/` and `French/` carry `0f98cc08`.

The `0x2c` tag is **not** independent — the two are perfectly correlated
with the presence of the `0x30` constant:

| `0x30` constant | `0x2c` tag | Files |
|---|---|---|
| absent | non-zero | 250 |
| present | zero | 394 |

So `0x2c` is a second copy of a per-file discriminator: it is non-zero
exactly in the 250 files whose `0x30` slot holds a per-file value. The
observed tag pairs are `(0f98cc08,00000000)×317`,
`(0f98cc08,0f98cc08)×175`, `(1098cc08,1098cc08)×74`,
`(1098cc08,00000000)×73`, `(0e98cc08,00000000)×4`,
`(0f98cc08,0e98cc08)×1`.

---

## 3. Record table and record chain

At `0x40` there is an array of `(u32 id, u32 size)` pairs; count =
`header[0x04] / 8`. Record ids are small integers (min `0xd`, max `0x2cc8`);
**3145 distinct ids** across all files; zero overlap with the `AudioInfo.bin`
package ids.

Records are laid out contiguously starting at `0x40 + table_size`. Each
record's `size` field **includes its own 0x28-byte header**.

### 3.1 Record header (0x28 = 40 bytes)

| Offset | Size | Field |
|---|---|---|
| `+0x00` | 4 | magic `02 22 00 1e` (LE dword `0x1e002202`) — **distinct from the file magic** |
| `+0x04` | 4 | u32 header size, always `0x28` |
| `+0x08` | 16 | GUID, per record (4689 distinct for 17851 records) |
| `+0x18` | 4 | u32, always 0 |
| `+0x1c` | 4 | u32, always 0 |
| `+0x20` | 4 | u32 flags; **byte `+0x23` is the record kind** |
| `+0x24` | 4 | u32, always 2 |

Payload always starts at `record_offset + 0x28`.

The u32 at `+0x20` is exactly `kind << 28` with the low 28 bits always zero:
`0x10000000` (kind `0x10`), `0x20000000` (`0x20`), `0x30000000` (`0x30`),
`0x50000000` (`0x50`), `0x70000000` (`0x70`). No record has any low bits
set.

The record GUID is **not** md5/sha1/sha256 of the payload, of
`payload||id`, or of `id||payload` — tested over 5942 records, 0 hits.

### 3.2 Record kinds

| Kind | Count | Payload content |
|---|---|---|
| `0x20` | 7039 | small metadata (44–92 B typical), u32 fields referencing other record ids |
| `0x10` | 5615 | small metadata, same shape |
| `0x30` | 3120 | 447 start with `RIFF` (WAVE); 2673 are opaque binary blobs |
| `0x50` | 1095 | 1080 start with `RIFF`; 15 start with `09 00 10 00` (the container of §4) |
| `0x70` | 982 | envelope data: u32 header + a table of float32 pairs |

### 3.3 The opaque kind-`0x30` blobs

The 2673 non-RIFF kind-`0x30` payloads are **not** zero-filled: every one
begins with a run of zero bytes (16 bytes for 2655 of them, 18 for 13, 21 for
5) followed by a high-entropy body (entropy 5.62–6.76 bits/byte, mean 6.47;
sizes 1520 – 54912 bytes). `ffprobe` cannot identify them — they use a
game-specific codec that is not ATRAC3 and not a standard RIFF container.
They are opaque to this extractor, which correctly skips them.

### 3.4 The kind-`0x70` envelope records

All 982 records share the same shape:

```
u32  0            ; zero
u32  N            ; number of (time, level) points, 2..10
u32  0            ; zero  (967/982; 15 records use a non-zero value here)
u32  0            ; zero
float32 pairs * (N-1)   ; (elapsed_time, level_dB)
```

* `N - 1` float32 pairs follow the header — verified for every record.
* The final level is **always exactly -96.0 dB** (982/982) — the "fully
  silent" floor.
* The level is non-increasing in 980/982 records; the time is strictly
  increasing in 884/982.
* The first level is `0.0 dB` in 658/982.

These are clearly **volume/fade envelopes**: a piecewise-linear ramp from
0 dB down to -96 dB. Worked example (`0x0200cf6b.pk` record 0, id `0xced`):

```
00000000  00 00 00 00 06 00 00 00 00 00 00 00 00 00 00 00
00000010  b4 93 bf 40 44 38 04 bf 6a 16 81 41 e7 6a 5e c1
00000020  b5 5b ba 41 aa b9 3e c2 5d 16 d7 41 d3 2f 9d c2
00000030  00 00 f0 41 00 00 c0 c2
```

`N = 6` → 5 pairs: `(5.9868, -0.5165)`, `(16.1359, -13.9011)`,
`(23.2948, -47.6813)`, `(26.8859, -78.5934)`, `(30.0, -96.0)`.

---

## 4. The `09 00 10 00` interleaved container

15 records use this wrapper. It holds **two** complete ATRAC3 streams
interleaved inside fixed-size blocks.

### 4.1 Container header (0x64 bytes)

| Offset | Size | Field | Example value |
|---|---|---|---|
| `+0x00` | 4 | magic LE dword `0x00100009` | `09 00 10 00` |
| `+0x04` | 4 | u32 zero | `0` |
| `+0x08` | 4 | stream count | `2` |
| `+0x0c` | 4 | block count | `5471` |
| `+0x10` | 4 | descriptor size | `16` |
| `+0x14` | 4 | u32 `8` | `8` |
| `+0x18` | 4 | block size | `0xb6` (182) |
| `+0x1c` | 4 | size of stream 0 | `0x6ed94` |
| `+0x20` | 4 | size of stream 1 | `0x6ed94` |
| `+0x24` | 0x40 | zero padding | all zero |

### 4.2 Blocks

`block_count` blocks follow the header. Each block begins with a 16-byte
descriptor:

| Offset | Size | Field |
|---|---|---|
| `+0x00` | 4 | u32 kind, always `3` |
| `+0x04` | 4 | u32 size of the **next** block, `0` on the final block |
| `+0x08` | 4 | u32 bytes of **stream 0** carried by this block |
| `+0x0c` | 4 | u32 bytes of **stream 1** carried by this block |

followed by `len0 + len1` payload bytes; the first `len0` belong to stream 0,
the rest to stream 1.

The two stream lengths alternate `0x54/0x52` and `0x52/0x54`, so that both
streams receive the same total byte count. A full block is therefore
`16 + 0x54 + 0x52 = 0xb6` bytes, matching the declared block size.

The descriptor's `+0x04` field is the total size of the *next* block
(descriptor + body), or `0` on the final block. This is verified for
**every** block of **every** container: **98197 / 98197** blocks consistent,
0 failures. The final block is short — for the worked example it is
`0x1a/0x1a` bytes of body plus a 16-byte descriptor = `0x44` bytes, and the
preceding block's `+0x04` field holds exactly `0x44`.

### 4.3 Worked example — `03089f24267d14bffc9ad9f8.spk`, record 1, id `0x15e4`

```
payload[0x000]  09 00 10 00 00 00 00 00 02 00 00 00 5f 15 00 00   magic, 0, nstreams=2, nblocks=0x155f=5471
payload[0x010]  10 00 00 00 08 00 00 00 b6 00 00 00 94 ed 06 00   descsz=16, 8, blksz=0xb6, size0=0x6ed94
payload[0x020]  94 ed 06 00 00 00 00 00 ...                        size1=0x6ed94, then zero padding to 0x64
payload[0x064]  03 00 00 00 b6 00 00 00 54 00 00 00               block 0 descriptor: kind=3, next=0xb6, len0=0x54, len1=0x52
payload[0x074]  52 49 46 46 8c ed 06 00 57 41 56 45               stream 0 starts with "RIFF" 0x6ed8c "WAVE"
payload[0x080]  66 6d 74 20 20 00 00 00 70 02 02 00 44 ac 00 00   "fmt " size 0x20, tag 0x0270, 44100 Hz
payload[0x0c8]  52 49 46 46 8c ed 06 00 57 41 56 45               stream 1's RIFF header starts here
payload[0x162]  64 61 74 61 00 ed 06 00                          "data", size 0x6ed00
```

Splitting this container yields two streams of exactly `0x6ed94` bytes each,
each a self-consistent RIFF/WAVE with chunk layout
`fmt `(0x20) / `fact`(0x0c) / `smpl`(0x3c) / `data`(0x6ed00), and with the
RIFF size field (`0x6ed8c`) matching the stream length minus 8.

Verified for **all 15** containers:

```
ALL CONTAINERS OK: True
```

`ffprobe` on the reconstructed streams: `atrac3, 44100 Hz, 2 channels,
duration 54.857 s`, and `ffmpeg` reports **0** "Sound Unit id !=" and **0**
"Frame decoding error" messages.

---

## 5. RIFF/WAVE payload layout

Every audio stream is a RIFF/WAVE file:

```
'RIFF' u32 riff_size 'WAVE'
  'fmt ' u32 0x20  u16 tag=0x0270  u16 channels  u32 rate=44100
                   u32 avg_bytes  u16 block_align  u16 bits=0  u16 cbSize=14
                   ... 14 bytes of ATRAC3 extension ...
  'fact' u32 0x0c  u32 sample_count  u32 loop_start  u32 loop_end
  'smpl' u32 0x3c  (60-byte sampler chunk)
  'data' u32 data_size  <ATRAC3 bitstream>
```

Concrete bytes, `03089f24267d14bffc9ad9f8.spk` record 0 (id `0x1485`), shown
at 16 bytes per line with payload-relative offsets:

```
00000000  52 49 46 46 0c 94 07 00 57 41 56 45 66 6d 74 20   RIFF 0x0007940c WAVE, "fmt "
00000010  20 00 00 00 70 02 02 00 44 ac 00 00 4d 20 00 00   fmt size 0x20, tag 0x0270, ch 2, 44100 Hz, 8269 B/s
00000020  c0 00 00 00 0e 00 01 00 00 10 00 00 01 00 01 00   align 0xc0, bits 0, cbSize 14, ATRAC3 extension
00000030  01 00 00 00 66 61 63 74 0c 00 00 00 f0 5f 28 00   "fact" size 0xc, samples 0x00285ff0
00000040  cb 07 00 00 cb 07 00 00 73 6d 70 6c 3c 00 00 00   loop 0x7cb / 0x7cb, "smpl" size 0x3c
00000050  00 00 00 00 00 00 00 00 94 58 00 00 3c 00 00 00   smpl body
00000060  00 00 00 00 00 00 00 00 00 00 00 00 01 00 00 00   smpl body
00000070  18 00 00 00 00 00 00 00 00 00 00 00 cb 07 00 00   smpl body
00000080  ba 67 28 00 00 00 00 00 00 00 00 00 64 61 74 61   smpl body, "data"
00000090  80 93 07 00 a0 57 d6 f0 93 a7 c2 fc 20 7a 6b f1   data size 0x79380, ATRAC3 bitstream…
```

So: RIFF size field `0x7940c` (total `0x79414` = 496660 bytes, exactly the
payload length), `fmt ` 0x20, `fact` 0x0c with sample count
`0x00285ff0` = **2646000** and loop start/end both `0x7cb`,
`smpl` 0x3c, `data` 0x79380.

`ffprobe` on the extracted payload:

```
codec_name=atrac3
sample_rate=44100
channels=2
duration=60.000000
```

2646000 / 44100 = 60.000000 s exactly, and `ffmpeg -i in.wav -f wav
out.wav` produces a **10,592,334-byte** PCM s16le WAV — a clean decode with
no warnings.

Note the `fact` chunk's sample count is authoritative for the **container**:
`fact / rate` matches the ffprobe duration of the *raw ATRAC3* stream
exactly — verified on 40 randomly sampled streams, **40/40** exact matches.

However, ffmpeg's ATRAC3 **decoder** emits slightly more samples than the
`fact` chunk advertises (decoder padding). Measured across all 1557
streams, the decoded duration exceeds the container duration by
**24.8 – 48.0 ms** (mean **36.2 ms**), on **every** stream. The extractor
reports both: `fact_duration` (what the container declares) and `duration`
(the length of the decoded PCM).

### 5.1 Corpus-wide RIFF census

1527 record payloads begin with `RIFF`; the 15 containers yield 30 more
streams once split. **All 1557** are fully valid WAVE with tag `0x0270`,
44100 Hz, a `fact` chunk and a `smpl` chunk, and the RIFF size field equal
to the payload length (1557/1557).

| Channels | Streams |
|---|---|
| 1 (mono) | 1292 |
| 2 (stereo) | 265 |

By record kind (stream level): `0x50` = 1110, `0x30` = 447.
By extension: `.lspk` = 957, `.lpk` = 303, `.spk` = 153, `.pk` = 144.

`fmt ` chunk parameters across all 1557 streams:

| Channels | avg bytes/sec | block align | Streams |
|---|---|---|---|
| 1 | 6546 | 152 | 1289 |
| 1 | 8269 | 192 | 3 |
| 2 | 8269 | 192 | 252 |
| 2 | 13092 | 304 | 13 |

(Of the 252 stereo streams, 222 come from bare RIFF payloads and 30 from
the split containers; all 30 container streams are 8269 B/s / align 192.)

`wBitsPerSample` is `0` in all 1557 streams (ATRAC3 carries its bit depth in
the extension bytes instead); `cbSize` is `14` in all 1557.

---

## 6. Trailer — cross-package link table

After the record chain (i.e. at file offset `header[0x08]`) comes a link
table. All 644 packages parse; there are **3288** trailer entries in total.

```
u32 entry_count
u32 name_blob_len
char name_blob[name_blob_len]        NUL-separated source package filenames
{ u32 record_id, u32 name_blob_offset, u32 src_offset, u32 src_size } entry_count
8 zero bytes
```

* `name_blob_offset` is a **byte offset into the name blob**, *not* an index
  into a list of names. A name is read from that byte offset up to the next
  NUL. (26 distinct byte offsets are used; the most common are 0, 30, 60
  and 90 — i.e. the blob is a run of 30-byte names.)
* The trailer's length is exactly `8 + name_blob_len + 16*entry_count + 8`
  for **644/644** files, and the trailing 8 bytes are zero for **644/644**.
* 338 packages have an empty trailer (`entry_count == 0`,
  `name_blob_len == 0`); the remaining 250 carry all 3288 entries.
* The entry's `record_id` is the id of a record that lives in **another**
  package: only 15 of the 3288 ids also appear in the linking package's own
  record table, so the trailer's id namespace is essentially disjoint from
  the local record ids.

Worked example — `0x0800b9de.pk`, trailer at `0x131b78`:

```
131b78  08 00 00 00 3a 00 00 00 38 64 38 32 64 36 37 36   entry_count=8, blob_len=0x3a, "8d82d676"
131b88  31 35 36 32 65 32 33 34 63 33 30 63 66 36 34 62   "1562e234c30cf64b.spk\0f60132e5c60"
131b98  2e 73 70 6b 00 66 36 30 31 33 32 65 35 63 36 30   "35927d8cdf111.spk\0"
131bb8  6b 00 a5 2a 00 00 00 00 00 00 70 00 00 00 fc d4   entry: rec_id=0x2aa5 name_off=0 src_off=0x70 src_size=0xcd4fc
131bc8  0c 00 a6 2a 00 00 00 00 00 00 6c d5 0c 00 fc d4   entry: rec_id=0x2aa6 name_off=0 src_off=0xcd56c …
```

`name_off = 0` → first name in the blob → `8d82d6761562e234c30cf64b.spk`.
Reading that file at `src_offset = 0x70` gives
`02 22 00 1e 28 00 00 00 1e 77 66 68 05 47 5e c1` — the **record magic**
`02 22 00 1e` followed by the record header size `0x28`.

Resolution rate, resolving names **in the same directory** as the linking
package:

| Extension | entries | file exists | offset is a record | id matches | size matches |
|---|---|---|---|---|---|
| `.pk` | 264 | 264 | 264 | 264 | 264 |
| `.lpk` | 3024 | 3024 | 3024 | 3024 | 3024 |
| **total** | **3288** | **3288** | **3288** | **3288** | **3288** |

**100 % resolution.** The same-directory rule matters: 147 `.lspk` basenames
are duplicated across `English/`, `French/` and `Spanish/`, and resolving
them globally picks the wrong locale copy and produces bogus mismatches.

---

## 7. `.bao` index file

`Packages/7fffffff.bao` (4096 bytes) is not a sound package. It is a single
record (record magic `02 22 00 1e` at offset 0, header size `0x28`) whose
payload contains the ASCII marker `PACKAGE`:

```
000000  02 22 00 1e 28 00 00 00 9c aa 09 92 c7 83 fc 52   record magic, hdr size 0x28, GUID
000010  9a 2d 54 73 25 7c c7 45 00 00 00 00 00 00 00 00
000020  00 00 00 40 02 00 00 00 00 00 22 00 50 41 43 4b   flags=0x40000000 (kind 0x40<<28), "PACK"
000030  41 47 45 00 ...                                    "AGE"
```

Note the `PACKAGE` marker sits at `0x2c`, i.e. the payload starts with
`00 00 22 00` before the marker. The file also contains a 16-byte GUID at
`0x100` and a table at `0x829`–`0x8fc` of repeated 24-byte entries of the
form `(0x1000, 0x1000, value, index, 0, 0)`.

It is a package-directory / manifest; it carries no audio. The extractor
reports it as `kind: "index"` with 0 streams and does not fail on it.

---

## 8. Mapping audio to game sound events

* `AudioInfo.bin` (636 B, one directory level up) is a u32 count (158)
  followed by 158 u32 package ids that match the **158 `.pk` filenames
  exactly** (`0x0200cf6b` … `0xfa000006`). It indexes the `.pk` packages,
  not the records. The package-id namespace and the record-id namespace are
  **disjoint** (zero overlap).
* The `.pk` / `.spk` files carry the *bank-local* record ids; the trailer
  (§6) links ids across packages. Localisation variants under
  `English/`, `French/`, `Spanish/` override banks by id.
* Metadata records (kinds `0x10` / `0x20`, 12654 in total) are the event
  graph. Every metadata record starts with its **own** record id as the
  first u32 (12654/12654). For the 5100 kind-`0x10` records with a 44-byte
  payload, u32[1] is a count, u32[2] is a valid record id **99.5 %** of the
  time and u32[7] is a valid record id **49.2 %** of the time.
  Following u32[2] within the same package lands on another metadata
  record in the overwhelming majority of cases (3070 kind-`0x20` + 1822
  kind-`0x10` targets), and on a RIFF-bearing kind-`0x30` record in 10
  cases. Across the whole corpus 7207 of the 12654 u32[2] targets are not
  present in any package in the tree, and 545 point into a different
  package — so the metadata graph is **partly** resolvable from the package
  files alone and **partly** depends on data that is not in this tree.
* Practical mapping for the game: `AudioInfo.bin` → package id → `.pk`
  file → trailer → owning package file + `src_offset` → record → payload.

---

## 9. The extractor

```
tools/extract_sound.py
```

* Python 3 standard library only; `ffmpeg` is invoked as a subprocess.
* Handles all five extensions (`.spk`, `.pk`, `.lspk`, `.lpk`, `.bao`).
* Flags: `--limit N`, `--dry-run`, plus `-o/--out`, `--manifest`, `--jobs`,
  `--quiet`.
* Writes one 16-bit PCM `.wav` per stream to `<out>/wav/` and a
  `<out>/manifest.json` mapping package/record ids → wav filename, sample
  rate, channels and duration. The manifest also carries the per-package
  header GUIDs, the parsed trailer link table, and per-stream
  `fact_samples` / `fact_duration` alongside the decoded `duration`.

### 9.1 Invocation used

```bash
cd /root/gameport
python3 tools/extract_sound.py \
  work/iso/PSP_GAME/USRDIR/sound/bin/PSP/Packages/ \
  -o work/sound_out --jobs 8
```

### 9.2 Verified end-to-end output

```
packages scanned      : 645
packages failed       : 0
records seen          : 17852
streams extracted     : 1557
total duration        : 15952.689 s (4.43 h)
container duration    : 15896.309 s (4.42 h)  [WAVE fact chunk]
ATRAC3 bytes          : 128168568
PCM WAV bytes         : 2396306022
manifest              : /root/gameport/work/sound_out/manifest.json
failures              : 0
elapsed               : 319.4 s
```

`records seen` = 17851 package records + the single `.bao` record.

Breakdown:

```
by extension:  .spk  45 packages / 153 streams
                .pk  158 packages / 144 streams
                .lspk 210 packages / 957 streams
                .lpk 231 packages / 303 streams
                .bao   1 package  /   0 streams
by record kind: 0x50 (0x80) 1110 streams
                0x30 (0x30)  447 streams
channels:       mono 1292, stereo 265
sample rate:    44100 Hz for all 1557 streams
decoded duration range: 0.673 s .. 274.831 s
container duration range: 0.645 s .. 274.794 s
```

### 9.3 Output verification

* 1557 `.wav` files present, 2.3 GB total.
* Every one of the 1557 files re-decodes through `ffmpeg -i … -f null -`
  with **zero** errors (`checked=1557 bad=0`).
* `ffprobe` on sampled outputs confirms `codec_name=pcm_s16le`,
  `sample_rate=44100`, `channels` matching the source `fmt ` chunk for all
  1557 streams, and durations matching the manifest exactly.

### 9.4 Dry run (parse-only, no WAV files written)

```
$ python3 tools/extract_sound.py work/iso/.../Packages/ -o /tmp/out --dry-run
packages scanned      : 645
packages failed       : 0
records seen          : 17852
streams extracted     : 1557
total duration        : 15896.309 s (4.42 h)
container duration    : 15896.309 s (4.42 h)  [WAVE fact chunk]
ATRAC3 bytes          : 128168568
manifest              : /tmp/out/manifest.json
failures              : 0
elapsed               : 0.6 s
```

(The dry-run manifest is still written — it is the parse-only artifact.)

---

## 10. Verification methods used

| Claim | Method |
|---|---|
| header layout | `verify_final.py`: 644/644 files, table size = 8×count, chain walk = `header[0x08]` |
| record chain contiguity | walk all 17851 records; every record starts with magic `02 22 00 1e`; 0 malformed |
| no encryption | decode payloads with no key → 0 decoder errors; container duration == ffprobe duration on the raw stream (40/40 sampled) |
| constant is not a key | `crypto.py`/`crypto2.py`/`crypto3.py`/`resolve.py`: hash + XOR hypothesis matrix, all negative |
| record GUID not a hash | `resolve.py`: md5/sha1/sha256 of payload, payload+id, id+payload over 5942 records → 0 hits |
| container split | `verify_final.py`: all 15 containers → 2 valid RIFF streams, byte-exact against header sizes, descriptor `+0x04` == next block size for 98197/98197 blocks |
| RIFF census | `verify_final.py`: 1557/1557 valid WAVE, tag `0x0270`, 44100 Hz, fact+smpl present, RIFF size == payload length |
| trailer semantics | `verify_final.py` / `resolve.py`: 3288 entries, **3288/3288** resolve same-directory with matching id and size |
| kind-`0x70` envelope | `verify_final.py`: 982/982 have `N-1` float pairs and a final level of exactly -96.0 dB |
| full extraction | `extract_sound.py` over all 645 files; 1557/1557 WAVs re-decode cleanly |

## 11. Open items / notes

* The 2673 opaque kind-`0x30` blobs use a game-specific codec that is not
  ATRAC3 and not a standard container. Their structure has not been
  determined; they are skipped by the extractor.
* The 982 kind-`0x70` records are clearly volume envelopes (final level
  always exactly -96.0 dB), but which metadata field references which
  envelope was not determined.
* Record GUIDs (4689 distinct for 17851 records, 16 bytes each) are not
  reproducible from any obvious hash of the payload or id; their derivation
  is unknown, but they are not needed for decoding.
* 7207 of the 12654 metadata records point at a record id that does not
  exist anywhere in the extracted tree. The missing targets are probably in
  assets outside `sound/bin/PSP/Packages/`.
* The `0x40`-family tag at header `0x14` / `0x2c` (`0f98cc08`,
  `1098cc08`, `0e98cc08`) correlates with localisation but its meaning is
  not established. `0x2c` is non-zero exactly when `0x30` holds a
  per-file value.
