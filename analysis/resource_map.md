# Resource map — `IFRIT_BIN_PSP.BF` (Jade "BIG" container)

Catalogue of what lives inside the asset container of the PSP release of
*Prince of Persia: The Forgotten Sands*. The container is
`work/iso/PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF`; the goal is to let a porter
answer "which blob holds which asset" without re-reading the whole file.

Every number below was re-derived from the shipping container by
`tools/verify_resource_map.py`, which re-reads the file with the same
parser the extractor uses and compares the result against this document.

| Property | Value |
|---|---|
| Container | `work/iso/PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF` |
| Size on disk | 89,317,138 bytes (`0x552df12`) |
| TOC entries | 1,011 |
| Payload bytes | 74,877,830 (`0x4768b86`) |
| Table of contents | file offset `0x44` |
| Name / GUID table | file offset `0x80098` |
| Distinct file extensions | 3 |
| Zero-length entries | 1 |

---

## 1. How to read the container

The byte-level layout is documented in
[`analysis/bigfile_format.md`](bigfile_format.md); the reader is
[`tools/extract_bigfile.py`](../tools/extract_bigfile.py). Every entry in
the table of contents points at a `{u32 size, bytes[size]}` record, and
the payload bytes are the file content verbatim — raw, not compressed and
not encrypted (see §6).

```bash
# list every entry with its index, flags, offset and size
python3 tools/extract_bigfile.py \
    work/iso/PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF --list

# extract every entry and write a JSON manifest
python3 tools/extract_bigfile.py \
    work/iso/PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF \
    --extract --out work/big_out --manifest work/big_out/manifest.json
```

`extract_bigfile.py` keeps its work in `main()` behind an
`if __name__ == "__main__":` guard, so the verifier imports it and reuses
`Container`, `Entry.payload()` and `Container.scan_ifrit()` instead of
re-implementing the parser. The manifest it writes carries the per-entry
`index`, `name`, `guid`, `offset`, `size`, `sha256`, `flags`, `category`,
`ifrit_flags` and `ifrit_records` fields.

---

## 2. Directory tree

### 2.1 The table of contents is flat

None of the 1,011 entry names contains a path separator:
0 names contain a backslash and 0 contain a forward slash.
The names are the raw 64-byte name fields of the pre-GUID record and of
the GUID table, so the container stores **no per-entry directory**. The
hierarchy below is therefore reconstructed from the naming convention, and
the engine's real virtual paths — a much smaller, separate thing — are
listed in §2.2.

The convention is `<scope>_<Family>_<kind>_<flags>.bin`, where the trailing
eight hex digits are the entry's TOC `flags` value (1006 of 1011 entries)
and `<Family>` is one of `Art`, `Camera`, `Design`, `Sound`, `Sfx`, `Rtc`,
`Zat`, `Global`, `Manager`, `Combat`, `Placeholder`, `GPO`, `SFX` and the
like. `<scope>` is one of three things:

* a three-hex-digit level code (`110` … `540`) — 183 entries;
* a two-digit bank index (`01` … `08`, `98`, `99`) — 704 entries;
* a functional name (`Core`, `GPO_SFX_…`, `AIModels`, …) — 124 entries.

### 2.2 The virtual paths that do exist

Three places in the container hold folder names:

1. **The directory-tree stub** at file offset `0x840040` — 4 nodes of 84
   bytes (`analysis/bigfile_format.md` §7): `ROOT`, `ROOT/Bin`,
   `ROOT/EngineDatas` and `ROOT/EngineDatas/04 Technical Bank`.
2. **`WOLInfo.bin`** — 84 `ROOT/…` paths, all of them under
   `ROOT/EngineDatas/06 Levels/Game Maps/`:

   | Level folder | Paths |
   |---|---|
   | `000_Global` | 6 |
   | `100 - The Oasis` | 21 |
   | `200 - Palace Gardens` | 21 |
   | `300 - Underground` | 17 |
   | `400 - Sanctuary` | 19 |

3. **The character animation bundles** `PrincePop0_wow_2300c3ec.bin` and
   `Warrior_wow_0800b9de.bin`, which embed
   `ROOT/EngineDatas/03 Animation Bank/Acl…` paths.

The numeric folder inside a `WOLInfo.bin` path does not always agree with
its parent — the path
`ROOT/EngineDatas/06 Levels/Game Maps/300 - Underground/530/Global/03`
sits under *300 - Underground* but names folder `530` — so the numeric
codes in the entry names cannot be mapped one-to-one onto those five
level folders using the container alone.

### 2.3 Reconstructed tree

Second level is the category the extractor derives from the filename
(`extract_bigfile.category_of()`); the counts are entry counts.

```
IFRIT_BIN_PSP.BF/                           1011 entries
├── levels/                                 183 entries
│   ├── 110/                                12 entries
│   │   ├── wow/                            4 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Placeholder/                    1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   └── Zat/                            1 entry
│   ├── 120/                                8 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Placeholder/                    1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   └── Zat/                            1 entry
│   ├── 130/                                12 entries
│   │   ├── wow/                            4 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Placeholder/                    1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   └── Zat/                            1 entry
│   ├── 150/                                8 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Placeholder/                    1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   └── Zat/                            1 entry
│   ├── 210/                                8 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Placeholder/                    1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   └── Zat/                            1 entry
│   ├── 220/                                16 entries
│   │   ├── wow/                            8 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Placeholder/                    1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   └── Zat/                            1 entry
│   ├── 230/                                9 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Placeholder/                    1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   ├── Zat/                            1 entry
│   │   └── wow/                            1 entry
│   ├── 250/                                11 entries
│   │   ├── wow/                            4 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   └── Zat/                            1 entry
│   ├── 310/                                8 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Placeholder/                    1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   └── Zat/                            1 entry
│   ├── 320/                                14 entries
│   │   ├── wow/                            6 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Placeholder/                    1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   └── Zat/                            1 entry
│   ├── 330/                                10 entries
│   │   ├── wow/                            2 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Placeholder/                    1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   └── Zat/                            1 entry
│   ├── 410/                                8 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Placeholder/                    1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   └── Zat/                            1 entry
│   ├── 420/                                11 entries
│   │   ├── wow/                            3 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Placeholder/                    1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   └── Zat/                            1 entry
│   ├── 510/                                9 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Placeholder/                    1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   ├── Zat/                            1 entry
│   │   └── wow/                            1 entry
│   ├── 520/                                8 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Placeholder/                    1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   └── Zat/                            1 entry
│   ├── 530/                                8 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Placeholder/                    1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   └── Zat/                            1 entry
│   └── 540/                                23 entries
│   │   ├── wow/                            15 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Placeholder/                    1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   └── Zat/                            1 entry
├── banks/                                  704 entries
│   ├── 01/                                 153 entries
│   │   ├── Art/                            17 entries
│   │   ├── Camera/                         17 entries
│   │   ├── Design/                         17 entries
│   │   ├── Rtc/                            17 entries
│   │   ├── Sfx/                            17 entries
│   │   ├── Sound/                          17 entries
│   │   ├── Zat/                            17 entries
│   │   ├── wol/                            17 entries
│   │   └── wow/                            17 entries
│   ├── 02/                                 126 entries
│   │   ├── Art/                            14 entries
│   │   ├── Camera/                         14 entries
│   │   ├── Design/                         14 entries
│   │   ├── Rtc/                            14 entries
│   │   ├── Sfx/                            14 entries
│   │   ├── Sound/                          14 entries
│   │   ├── Zat/                            14 entries
│   │   ├── wol/                            14 entries
│   │   └── wow/                            14 entries
│   ├── 03/                                 126 entries
│   │   ├── Art/                            14 entries
│   │   ├── Camera/                         14 entries
│   │   ├── Design/                         14 entries
│   │   ├── Rtc/                            14 entries
│   │   ├── Sfx/                            14 entries
│   │   ├── Sound/                          14 entries
│   │   ├── Zat/                            14 entries
│   │   ├── wol/                            14 entries
│   │   └── wow/                            14 entries
│   ├── 04/                                 90 entries
│   │   ├── Art/                            10 entries
│   │   ├── Camera/                         10 entries
│   │   ├── Design/                         10 entries
│   │   ├── Rtc/                            10 entries
│   │   ├── Sfx/                            10 entries
│   │   ├── Sound/                          10 entries
│   │   ├── Zat/                            10 entries
│   │   ├── wol/                            10 entries
│   │   └── wow/                            10 entries
│   ├── 05/                                 90 entries
│   │   ├── Art/                            10 entries
│   │   ├── Camera/                         10 entries
│   │   ├── Design/                         10 entries
│   │   ├── Rtc/                            10 entries
│   │   ├── Sfx/                            10 entries
│   │   ├── Sound/                          10 entries
│   │   ├── Zat/                            10 entries
│   │   ├── wol/                            10 entries
│   │   └── wow/                            10 entries
│   ├── 06/                                 27 entries
│   │   ├── Art/                            3 entries
│   │   ├── Camera/                         3 entries
│   │   ├── Design/                         3 entries
│   │   ├── Rtc/                            3 entries
│   │   ├── Sfx/                            3 entries
│   │   ├── Sound/                          3 entries
│   │   ├── Zat/                            3 entries
│   │   ├── wol/                            3 entries
│   │   └── wow/                            3 entries
│   ├── 07/                                 18 entries
│   │   ├── Art/                            2 entries
│   │   ├── Camera/                         2 entries
│   │   ├── Design/                         2 entries
│   │   ├── Rtc/                            2 entries
│   │   ├── Sfx/                            2 entries
│   │   ├── Sound/                          2 entries
│   │   ├── Zat/                            2 entries
│   │   ├── wol/                            2 entries
│   │   └── wow/                            2 entries
│   ├── 08/                                 9 entries
│   │   ├── Art/                            1 entry
│   │   ├── Camera/                         1 entry
│   │   ├── Design/                         1 entry
│   │   ├── Rtc/                            1 entry
│   │   ├── Sfx/                            1 entry
│   │   ├── Sound/                          1 entry
│   │   ├── Zat/                            1 entry
│   │   ├── wol/                            1 entry
│   │   └── wow/                            1 entry
│   ├── 98/                                 18 entries
│   │   ├── Art/                            2 entries
│   │   ├── Camera/                         2 entries
│   │   ├── Design/                         2 entries
│   │   ├── Rtc/                            2 entries
│   │   ├── Sfx/                            2 entries
│   │   ├── Sound/                          2 entries
│   │   ├── Zat/                            2 entries
│   │   ├── wol/                            2 entries
│   │   └── wow/                            2 entries
│   └── 99/                                 47 entries
│   │   ├── Art/                            7 entries
│   │   ├── Camera/                         5 entries
│   │   ├── Design/                         5 entries
│   │   ├── Rtc/                            5 entries
│   │   ├── Sfx/                            5 entries
│   │   ├── Sound/                          5 entries
│   │   ├── Zat/                            5 entries
│   │   ├── wol/                            5 entries
│   │   └── wow/                            5 entries
└── engine/                                 124 entries
    ├── wow/                                82 entries
    ├── Manager/                            10 entries
    ├── Combat/                             8 entries
    ├── LevelDelta/                         8 entries
    ├── wol/                                6 entries
    ├── Meta/                               3 entries
    ├── Camera/                             1 entry
    ├── Global/                             1 entry
    ├── Icon/                               1 entry
    ├── Model/                              1 entry
    ├── Sfx/                                1 entry
    ├── fc000004/                           1 entry
    └── oin/                                1 entry
```

---

## 3. File-type census

Every extension present in the container, sorted by total bytes.

| Extension | Entries | Total bytes | Smallest entry | Smallest bytes | Largest entry | Largest bytes | Example |
|---|---|---|---|---|---|---|---|
| `.bin` | 1009 | 74,834,646 | `InvalidName_fc000004.bin` | 0 | `IncrementalBinInfo.bin` | 3,959,240 | `AIModels.bin` |
| `.ico` | 1 | 35,128 | `ps2_new.ico` | 35,128 | `ps2_new.ico` | 35,128 | `ps2_new.ico` |
| `.grs` | 1 | 8,056 | `size.grs` | 8,056 | `size.grs` | 8,056 | `size.grs` |

There are 3 extensions: 1,009 `.bin` payloads,
one `.ico` and one `.grs`. There is no ELF, JSON, Lua, XML, script or
text entry anywhere in the container, and no second copy of any extension.

---

## 4. The 40 largest entries

| Rank | Bytes | MiB | Entry | Directory |
|---|---|---|---|---|
| 1 | 3,959,240 | 3.78 | `IncrementalBinInfo.bin` | `engine/` |
| 2 | 1,879,154 | 1.79 | `Warrior_wow_0800b9de.bin` | `engine/` |
| 3 | 1,452,186 | 1.38 | `PrincePop0_wow_2300c3ec.bin` | `engine/` |
| 4 | 1,188,072 | 1.13 | `AIModels.bin` | `engine/` |
| 5 | 1,126,133 | 1.07 | `01_Art_wow_2301d394.bin` | `banks/01/` |
| 6 | 965,673 | 0.92 | `02_Art_wow_2200d987.bin` | `banks/02/` |
| 7 | 946,913 | 0.90 | `02_Art_wow_2f0023a3.bin` | `banks/02/` |
| 8 | 887,328 | 0.85 | `03_Art_wow_280086ba.bin` | `banks/03/` |
| 9 | 840,775 | 0.80 | `01_Art_wow_2200d953.bin` | `banks/01/` |
| 10 | 836,562 | 0.80 | `03_Art_wow_11018254.bin` | `banks/03/` |
| 11 | 827,217 | 0.79 | `03_Art_wow_2301d488.bin` | `banks/03/` |
| 12 | 760,626 | 0.73 | `01_Art_wow_180202ff.bin` | `banks/01/` |
| 13 | 755,902 | 0.72 | `IfritMenu_wow_26005ec5.bin` | `engine/` |
| 14 | 755,202 | 0.72 | `08_Art_wow_1802759e.bin` | `banks/08/` |
| 15 | 743,468 | 0.71 | `02_Art_wow_2200ec7f.bin` | `banks/02/` |
| 16 | 740,501 | 0.71 | `01_Art_wow_28006a72.bin` | `banks/01/` |
| 17 | 700,889 | 0.67 | `02_Art_wow_28006ac0.bin` | `banks/02/` |
| 18 | 679,163 | 0.65 | `04_Art_wow_2301c9b9.bin` | `banks/04/` |
| 19 | 674,279 | 0.64 | `02_Art_wow_11018196.bin` | `banks/02/` |
| 20 | 650,504 | 0.62 | `03_Art_wow_280078c2.bin` | `banks/03/` |
| 21 | 649,091 | 0.62 | `04_Art_wow_22016786.bin` | `banks/04/` |
| 22 | 636,743 | 0.61 | `05_Art_wow_18027562.bin` | `banks/05/` |
| 23 | 635,183 | 0.61 | `05_Art_wow_22016f8e.bin` | `banks/05/` |
| 24 | 632,214 | 0.60 | `05_Art_wow_22014e74.bin` | `banks/05/` |
| 25 | 628,559 | 0.60 | `Ahihud_wow_0800e889.bin` | `engine/` |
| 26 | 626,759 | 0.60 | `01_Art_wow_2301c8cd.bin` | `banks/01/` |
| 27 | 588,115 | 0.56 | `04_Art_wow_22016f7f.bin` | `banks/04/` |
| 28 | 585,041 | 0.56 | `03_Art_wow_28006afc.bin` | `banks/03/` |
| 29 | 583,286 | 0.56 | `02_Art_wow_11017813.bin` | `banks/02/` |
| 30 | 583,036 | 0.56 | `04_Art_wow_22014e62.bin` | `banks/04/` |
| 31 | 577,403 | 0.55 | `01_Art_wow_2f00232e.bin` | `banks/01/` |
| 32 | 571,475 | 0.55 | `02_Art_wow_280085ab.bin` | `banks/02/` |
| 33 | 569,631 | 0.54 | `01_Art_wow_28008525.bin` | `banks/01/` |
| 34 | 563,744 | 0.54 | `07_Art_wow_1802758d.bin` | `banks/07/` |
| 35 | 556,208 | 0.53 | `03_Art_wow_2200d9c4.bin` | `banks/03/` |
| 36 | 555,236 | 0.53 | `03_Art_wow_2f00241c.bin` | `banks/03/` |
| 37 | 547,345 | 0.52 | `03_Art_wow_110178dd.bin` | `banks/03/` |
| 38 | 541,912 | 0.52 | `07_Art_wow_22017a73.bin` | `banks/07/` |
| 39 | 525,618 | 0.50 | `01_Art_wow_110180cc.bin` | `banks/01/` |
| 40 | 518,057 | 0.49 | `04_Art_wow_22016bcb.bin` | `banks/04/` |

34 of the 40 largest entries are `Art` bundles. The other
6 are
`IncrementalBinInfo.bin` (the incremental-build GUID table),
`Warrior_wow_0800b9de.bin` (a character animation bundle),
`PrincePop0_wow_2300c3ec.bin` (a character animation bundle),
`AIModels.bin` (the AI model bank),
`IfritMenu_wow_26005ec5.bin` (the ifrit menu bundle),
`Ahihud_wow_0800e889.bin` (a character animation bundle).

---

## 5. What is in each category

The extractor's own filename classification, with the size distribution of
each group:

| Category | Entries | Total bytes | Smallest | Median | Largest |
|---|---|---|---|---|---|
| `Art` | 97 | 38,675,031 | 112 | 457,567 | 1,126,133 |
| `Design` | 95 | 17,822,019 | 116 | 200,565 | 489,195 |
| `wow` | 208 | 9,686,394 | 108 | 6,140 | 1,879,154 |
| `Meta` | 3 | 4,010,972 | 8,056 | 43,676 | 3,959,240 |
| `Sfx` | 96 | 1,424,843 | 109 | 123 | 112,584 |
| `Model` | 1 | 1,188,072 | 1,188,072 | 1,188,072 | 1,188,072 |
| `Camera` | 96 | 529,241 | 116 | 4,266 | 89,759 |
| `Combat` | 8 | 425,176 | 21,989 | 46,114 | 101,736 |
| `Sound` | 95 | 412,493 | 115 | 1,127 | 58,283 |
| `LevelDelta` | 8 | 367,936 | 43,217 | 46,436 | 47,507 |
| `Rtc` | 95 | 182,335 | 112 | 1,275 | 15,150 |
| `Zat` | 95 | 37,287 | 111 | 114 | 2,793 |
| `Icon` | 1 | 35,128 | 35,128 | 35,128 | 35,128 |
| `wol` | 84 | 26,154 | 32 | 335 | 406 |
| `Global` | 1 | 18,538 | 18,538 | 18,538 | 18,538 |
| `Placeholder` | 16 | 18,350 | 241 | 1,079 | 2,466 |
| `Manager` | 10 | 17,803 | 253 | 284 | 15,087 |
| `oin` | 1 | 58 | 58 | 58 | 58 |
| `fc000004` | 1 | 0 | 0 | 0 | 0 |

### 5.1 Meshes / geometry

The geometry and animation payloads are the `Art`, `Design`, `Camera`,
`Sound`, `Sfx` and `Rtc` families — 574 entries in total —
and the `Art` family alone accounts for 38,675,031 bytes
(51.7 % of all payload bytes). The only
per-object type tag visible inside these bundles is `.gao`, which occurs
1,140 times across 613 payloads
(68,925,594 bytes of payload). What `.gao` expands to is
not established; the data only shows that it tags an object inside a
bundle. The bundles are named `<bank>_<Family>_<kind>_<flags>.bin` and
their sizes are strongly skewed: the `Art` bundles run from 112 bytes to
1,126,133 bytes with a median of
457,567 bytes, i.e. one large mesh
bank per level plus a long tail of small stubs.

### 5.2 Textures / images

Texture data is thin in this container. The `.txg` and `.txu` markers
appear only in the eight `_fdXX0004.bin` level-delta entries
(367,936 bytes in total, 43,217 … 47,507 bytes each),
and `.w3D` appears in 6 `Design` entries
(2,244,987 bytes). The `.UHO` marker appears in
31 `Design` entries (8,385,469 bytes);
its expansion is unknown. The one image-shaped entry, `ps2_new.ico`
(35,128 bytes), is *not* a Windows icon: it is a
Jade texture header followed by 97 texture records and a 128 x 128
16-bit pixel block at payload offset `0x938`
(`analysis/bigfile_format.md` §10.1). No payload starts with a PNG,
JPEG, GIF or DDS header.

### 5.3 Audio

There is **no** audio payload in this container: 0 of the 1011 payloads
contains the `RIFF` magic, and none starts with an ATRAC/VAG/ADPCM
header. The `Sound` and `Sfx` families (95 + 96 entries,
1,837,336 bytes)
carry event and bank metadata, not samples — their payloads are the same
kind of compiled definition bundle as everything else. The actual audio
lives in `USRDIR/sound/bin/PSP/Packages/`, documented in
`analysis/sound_format.md`.

### 5.4 Video

No video is stored in the container: 0 payloads start with the `PSMF`
magic. The byte sequence `PSMF` occurs exactly once inside the payload
of `Warrior_wow_0800b9de.bin` at payload offset 1,819,888,
in the middle of compressed-looking mesh data, so it is a coincidence
rather than a container header. The cut-scenes are the
`USRDIR/video/*.pmf` files the engine opens through `game:video/…`
(`analysis/ifrit_engine.md` §6.3).

### 5.5 Scripts / configuration / definitions

The `.wow` marker identifies the container format of a compiled
definition bundle; it occurs 1,088 times across
996 payloads (69,275,664 bytes). Those bundles
hold the game's class and object definitions in binary form, not source
text: `Core_wow_fa000005.bin` contains the strings `UIComponentDrawer`,
`__LevelInfo`, `__Reward`, `PlaceHolder`, `Autosave`, `Russian`,
`RubaiPoem`, `Combo` and `Patch` verbatim
(`analysis/bigfile_format.md` §9.6). The configuration-like entries are
the manager bundles (`Audio_Managers`, `Input_Manager`,
`SaveGame_Manager`, `Time_Manager`, `FX_Manager`, …), `GameInfo_wow_…`
and `Interfaces2_wow_…`; the extractor groups the 10
`*_Manager_*` entries under the `Manager` category
(17,803 bytes).

### 5.6 Shaders and materials

No shader source is stored in the container. The strings `shader`,
`Shader`, `pshader`, `vshader` and `Effect` occur in 0 payloads. What is
stored are material *references*: `Material` appears in 5 payloads
(`GPO_SM_Door_Support_wow_09017a16.bin` names a `Material` object,
`GPO_TX_Mover_Feedback_wow_040494ab.bin` a `Material` instance,
`AISupport_wow_2300c3b2.bin` the class `DeathMaterialHolder`, and
`AIModels.bin` the diagnostic string
`Invalid MaterialId passed to ChangeElement`). The shaders themselves are
part of the engine module, not of the asset container. The one entry with
a graphics token, `GFX_Water_Map120_wow_0404961b.bin` (12,572 bytes), is
an ordinary `.wow` bundle with a single `.gao` object.

### 5.7 Localization / strings

The container itself carries very little localised text. The only
language-specific tokens are six placeholder markers of the form
`[Lang-NNNN]`, each inside one of the eight `_fdXX0004.bin` level-delta
entries:

| Entry | Locale token |
|---|---|
| `_fd2a0004.bin` | `[Fre-1927]` |
| `_fd3a0004.bin` | `[Spa-1927]` |
| `_fd4a0004.bin` | `[Ita-2683]` |
| `_fd5a0004.bin` | `[Ger-1927]` |
| `_fd6a0004.bin` | `[Dut-1927]` |
| `_fd7a0004.bin` | `[Rus-1927]` |

The remaining two level-delta entries, `_fd1a0004.bin` and
`_fd8a0004.bin`, carry no token.

The literal word `Russian` appears in all eight of those entries, and
`French`, `Spanish`, `English`, `Arabic`, `Persian`, `German`, `Italian`,
`Japanese` and `Korean` appear in 0 payloads. Localised *audio* is the
other side of the coin: the sound packages carry `English/`, `French/`
and `Spanish/` variants (`analysis/sound_format.md`).

### 5.8 Engine data and metadata

The entries that are not art are the engine's own data:

| Entry | Bytes | What it is |
|---|---|---|
| `Core_wow_fa000005.bin` | 43,588 | Core engine definitions (class names, UI, level info). |
| `Global_wow_66038e5e.bin` | 18,538 | Global definitions. |
| `AIModels.bin` | 1,188,072 | AI model bank; 58 ifrit records, the most in the container. |
| `size.grs` | 8,056 | Resource-size index: 1007 `{flags, size}` pairs matching TOC entries. |
| `WOLInfo.bin` | 43,676 | World-object-list index with the 84 `ROOT/…` paths. |
| `IncrementalBinInfo.bin` | 3,959,240 | Incremental-build GUID table; 109,643 GUID tokens, 92.91 % printable. |
| `Univers_oin_cc00008e.bin` | 58 | One-line stub. |
| `InvalidName_fc000004.bin` | 0 | Empty entry; the name table still claims 4 bytes. |

The eight entries above fall into the extractor's `Meta`, `Model`,
`Global`, `oin` and `fc000004` categories. The `LevelDelta` category adds
the eight `_fdXX0004.bin` bundles and the `Icon` category adds
`ps2_new.ico`.

---

## 6. Notable findings

### 6.1 Nothing is compressed or encrypted

No payload starts with a known compressed or image container header:

| Signature | Bytes | Payloads starting with it |
|---|---|---|
| gzip | `1f 8b 08` | 0 |
| zlib | `78 9c` | 0 |
| xz | `fd 37 7a 58 5a 00` | 0 |
| bzip2 | `42 5a 68` | 0 |
| zip | `50 4b 03 04` | 0 |
| PNG | `89 50 4e 47 0d 0a 1a 0a` | 0 |
| JPEG | `ff d8 ff` | 0 |
| GIF | `47 49 46 38` | 0 |
| RIFF/WAVE | `52 49 46 46` | 0 |
| PSMF video | `50 53 4d 46` | 0 |
| Ogg | `4f 67 67 53` | 0 |
| DDS texture | `44 44 53 20` | 0 |
| ELF | `7f 45 4c 46` | 0 |

Shannon entropy over the 1010 non-empty payload bodies runs
from 3.044 bits/byte (the 32-byte `.wol` stubs, e.g.
`IfritTales_wol_2600ca22.bin`) to 7.878 bits/byte
(`02_Design_wow_1801dfc9.bin`), mean 6.357. No payload exceeds 7.9
bits/byte, so no body is encrypted or obfuscated, and the payload bytes
are the asset files verbatim.

The resource-type markers embedded in the payloads:

| Marker | Occurrences | Payloads | Payload bytes |
|---|---|---|---|
| `.gao` | 1,140 | 613 | 68,925,594 |
| `.wow` | 1,088 | 996 | 69,275,664 |
| `.wol` | 84 | 1 | 43,676 |
| `.UHO` | 31 | 31 | 8,385,469 |
| `.txg` | 8 | 8 | 367,936 |
| `.txu` | 8 | 8 | 367,936 |
| `.w3D` | 6 | 6 | 2,244,987 |

### 6.2 Three pairs share a prefix, but no two entries are identical

3 pairs of entries share both their size and the
SHA-256 of their first 64 bytes:

| Entries | Size | Identical bytes |
|---|---|---|
| `02_wol_2301d56d.bin` / `03_wol_2200edf7.bin` | 337 | 214 |
| `01_wol_2f002508.bin` / `05_wol_1801c949.bin` | 311 | 217 |
| `99_wol_390006a6.bin` / `99_wol_3c02b8e4.bin` | 257 | 216 |

Each pair is a pair of `.wol` stubs whose shared prefix is the common
world-object-list preamble; the entries differ after that. Across the
whole container there are 0 byte-identical payload pairs.

### 6.3 One empty entry, one outsized entry

* Exactly 1 of the 1,011 entries is
  zero-length: `InvalidName_fc000004.bin` (TOC index 3). Its name-table record
  still claims 4 bytes, one of the three known
  size mismatches (`analysis/bigfile_format.md` §5.4).
* `IncrementalBinInfo.bin` is 3,959,240 bytes,
  5.29 % of all payload bytes and
  4.43 % of the file; it is a flat table of
  109,643 GUID tokens and is 92.91 % printable ASCII.
* The smallest non-empty payloads are the six `.wol` stubs of 32 bytes
  (`IfritTales_wol_…`, `PrinceSkinIfrit_wol_…`, `PrinceSkinSOT_wol_…`).

### 6.4 Where the `99 c0 ff ee` ifrit record stream appears

The big-endian sentinel `99 c0 ff ee` occurs 2,918 times
inside 1,006 of the 1,011 payloads
(`extract_bigfile.scan_ifrit()` counts these as `ifrit_count`). The first
sentinel sits at payload offset:

| First sentinel offset | Payloads |
|---|---|
| 12 | 5 |
| 13 | 296 |
| 14 | 704 |
| 15 | 1 |

The densest payload is `AIModels.bin` with 58 sentinels. The
5 payloads with no sentinel at all are
`ps2_new.ico`,
`InvalidName_fc000004.bin`,
`size.grs`,
`WOLInfo.bin`,
`IncrementalBinInfo.bin`.

The flags word that follows the first sentinel (`ifrit_flags`) equals the
entry's TOC flags for 914 of the 1,006
sentinel-bearing entries. The 92 exceptions are nested
sub-resources and collapse onto two values:

| Inner flags | Entries |
|---|---|
| `0x470087dc` | 84 |
| `0xfa000004` | 8 |

### 6.5 The container carries no paths, only names

0 of the 1,011 entry names contain a
backslash or a forward slash, so the tree in §2.3 is a reconstruction
from the naming convention, not something the container stores. A porter
that needs the engine's own folder names has to take them from
`WOLInfo.bin` (the `ROOT/…` paths) and from the directory stub at
`0x840040`.

---

## 7. Reproducing this map

```bash
# the verifier re-reads the container and checks every number above
python3 tools/verify_resource_map.py

# against a container somewhere else
python3 tools/verify_resource_map.py /path/to/IFRIT_BIN_PSP.BF
```

The verifier imports `tools/extract_bigfile.py`, rebuilds the extension
census, the category census, the reconstructed tree, the top-40 list,
the ifrit statistics and the duplicate scan from the raw file, then
parses this document and compares the two.
