# `tools/` — analysis and build tooling

Everything here runs on a normal Linux host against files under `work/`
(git-ignored). No tool requires the game to be running.

| Tool | What it does |
|---|---|
| `extract_iso.sh` | Unpacks the PSP UMD (ISO) into the working tree. |
| `decrypt_eboot.sh` | Decrypts a retail `~PSP` or `~SCE` executable into a plain ELF, unwrapping the gzip compression some modules use. |
| `make_et_exec.py` | Converts a PSP `ET_SCE` PRX into an `ET_EXEC` copy carrying a `SHT_MIPS_ABIFLAGS` record, so REA's Allegrex lane will accept it. |
| `psp_module_inventory.py` | Static inventory of a decrypted module: segments, sections, relocations, imported libraries, strings. |
| `psp_imports.py` | Decodes the module's import tables and resolves every imported symbol to a PSP API name. Works on modules with or without a section table. |
| `psp_nid_hash.py` | Computes a PSP NID from a symbol name and confirms a resolution independently of the NID table. |
| `psp_strings.py` | Extracts and categorises the printable strings embedded in a module. |
| `psp_nids.json` | The PSP NID → symbol-name table used by `psp_imports.py` (1,767 entries). |
| `scrape_psp_nids.py` | Regenerates `psp_nids.json` from the upstream PPSSPP HLE sources. |
| `verify_engine_doc.py` | Re-derives every number in `analysis/ifrit_engine.md` and checks the document still matches the data. |
| `verify_modules_doc.py` | The same for `analysis/psp_modules.md`, covering the updater and the PSMF modules. |
| `extract_bigfile.py` | Extracts the Jade "BIG" asset container (`IFRIT_BIN_PSP.BF`). |
| `verify_resource_map.py` | Re-derives every number in `analysis/resource_map.md` and checks the document still matches the data. |
| `extract_sound.py` | Extracts the DARE sound packages into WAV files. |
| `rea_x64.sh` | Runs REA under `qemu-x86_64` so the Ghidra backend works on a non-x86-64 host. |
| `patch_rea_probe_timeout.sh` | Raises REA's Java-probe deadline (needed for the Allegrex lane). |
| `install_dispatch_java.sh` | Installs the fork-free dispatching JDK wrapper REA requires. |
| `android/ndk-arm64-clang.sh` | Builds the native library with the host's ARM64 clang instead of the NDK's x86-64 one. |

## Typical session

```bash
tools/extract_iso.sh <image.iso> work/iso
tools/decrypt_eboot.sh work/iso/PSP_GAME/SYSDIR/EBOOT.BIN work/derived/ifrit.dec.elf
python3 tools/psp_module_inventory.py work/derived/ifrit.dec.elf
python3 tools/psp_imports.py        work/derived/ifrit.dec.elf
python3 tools/psp_strings.py        work/derived/ifrit.dec.elf
python3 tools/psp_nid_hash.py       --check work/derived/ifrit.dec.elf
python3 tools/verify_engine_doc.py  work/derived/ifrit.dec.elf
python3 tools/verify_modules_doc.py
```

`tools/psp_imports.py` and `tools/psp_module_inventory.py` are independent
decoders that read the same import tables; their per-library counts must
agree, and the two verifiers fail if an analysis document drifts away
from what the tools report.

## Reading a PSP module

A retail PRX may be shipped **without a section table**, in which case
the import tables can only be reached through the program headers:

1. The `PspModuleInfo` structure is at the *first* segment's
   `p_paddr & 0x7FFFFFFF`, which is a **file offset**.
2. The `PT_LOAD` segments map virtual addresses to file offsets.
3. `.lib.stub` lives between `libstub` and `libstubend`, and each record
   points at its NID array and its stubs.

`tools/psp_imports.py` does all of this automatically and reports which
path it took:

```
import tables from   : sections     # or: segments
```

Both `libpsmfplayer.prx` and `psmf.prx` are shipped without section
tables; see `analysis/psp_modules.md`.

---

## Provenance of `psp_nids.json`

The PSP names its exported functions with 32-bit numeric identifiers called
*NIDs*. A module records the NIDs of the functions it imports in its
`.rodata.sceNid` section. To turn those numbers back into readable API names
the table is scraped from the public PPSSPP HLE sources, whose
`Core/HLE/sce*.cpp` files pair every known NID with its function name:

```cpp
{0x03444EB4, sceGeListSync, ...},
```

* **Upstream**: `hrydgard/ppsspp` — <https://github.com/hrydgard/ppsspp>
* **Files read**: `Core/HLE/sce*.cpp` (79 files when the table was generated)
* **Upstream licence**: GPL-2.0-or-later

No upstream source is vendored into this repository. `scrape_psp_nids.py`
downloads the files, parses the numeric facts out of them, and discards the
source; what is committed is a table of interface identifiers and public
function names. To regenerate it:

```bash
python3 tools/scrape_psp_nids.py            # rewrite tools/psp_nids.json
python3 tools/scrape_psp_nids.py --check    # verify the checked-in file
```

The scrape yields 1,767 unique NIDs with zero conflicting names, and every
one of the 216 NIDs imported by the game's main module resolves.

### A note on NID hashing

The PSP also defines a name-hash function:

```
nid = 0
for byte in name:
    nid = ((nid << 5) & 0x7fffffff) | (nid >> 27)
    nid ^= byte
```

It does **not** reproduce the NIDs stored in a module: the stored values are
the *export* NIDs of the target functions, which are assigned by the PSP
firmware rather than derived from the symbol name. Name resolution therefore
requires a table of known NIDs, not a hash. `psp_imports.py` keeps the hash
function only as a sanity check on names that were resolved from the table.

### The SHA-1 NID

There *is* a way to confirm a resolution independently. A PSP function's
NID is the first four bytes of the SHA-1 hash of its symbol name, read as
a little-endian 32-bit word:

```
nid = le32(sha1(name)[0:4])
```

`sha1("sceGeListSync")` starts `03 44 4e b4`, which is exactly the NID
`0x03444EB4` stored in the game module. `tools/psp_nid_hash.py` applies
this check:

```bash
python3 tools/psp_nid_hash.py --name sceGeListSync
python3 tools/psp_nid_hash.py --check work/derived/ifrit.dec.elf
```

213 of the game's 216 imported symbols are confirmed this way. The other
three are PPSSPP display aliases rather than the original SDK symbol
names (`scePowerSetClockFrequency350` is the same function as
`scePowerSetClockFrequency`). Across the whole 1,767-entry table, 1,470
entries are confirmed; the rest are aliases or synthesised placeholders.

The SHA-1 scheme is also a *resolver* for a known name: given a candidate
name, computing its hash tells you whether it is the function behind a
given NID.

---

## Licensing note for the other tools

`decrypt_eboot.sh` deliberately does not vendor PPSSPP's Kirk decryption
code (also GPL). It fetches the upstream files at a pinned revision into the
git-ignored `work/` directory, builds a small driver against them, and
throws the sources away afterwards. Everything committed in this repository
is original work.

The game assets themselves — the ISO, the decrypted EBOOT, the BIG file, the
sound packages — are Ubisoft's copyrighted property. They are never committed
(see `app/.gitignore`); only the *format* descriptions and the tools that
read them live here.

---

## Resource map of the BIG container

`analysis/resource_map.md` catalogues what lives inside the Jade "BIG"
asset container (`work/iso/PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF`): the
extension census, the reconstructed directory tree with per-folder entry
counts, the 40 largest entries, a per-category description of the meshes,
textures, audio, video, scripts, materials, localisation and engine data,
and the notable findings (nothing is compressed, one entry is empty, and
where the `99 c0 ff ee` ifrit record stream appears).

```bash
python3 tools/verify_resource_map.py
python3 tools/verify_resource_map.py /path/to/IFRIT_BIN_PSP.BF
```

`tools/verify_resource_map.py` imports `tools/extract_bigfile.py`, re-reads
the container, rebuilds every figure the document quotes and then parses
`analysis/resource_map.md` itself, so the map cannot drift away from the
data. It prints one line per check and exits non-zero if any of them
fails:

```
ok   entries: 1011
ok   distinct extensions: 3
...
307/307 checks passed
ALL CHECKS PASS
```

The container itself stores no paths: all 1011 entry names are flat file
names, and the engine's own `ROOT/…` folder names only survive inside
`WOLInfo.bin` and in the directory-tree stub at file offset `0x840040`.
See `analysis/bigfile_format.md` for the byte-level layout and
`analysis/ifrit_engine.md` for the engine that reads the container.
