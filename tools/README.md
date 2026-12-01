# `tools/` — analysis and build tooling

Everything here runs on a normal Linux host against files under `work/`
(git-ignored). No tool requires the game to be running.

| Tool | What it does |
|---|---|
| `decrypt_eboot.sh` | Decrypts a retail `~PSP` executable (EBOOT.BIN) into a plain ELF. |
| `make_et_exec.py` | Converts a PSP `ET_SCE` PRX into an `ET_EXEC` copy carrying a `SHT_MIPS_ABIFLAGS` record, so REA's Allegrex lane will accept it. |
| `psp_module_inventory.py` | Static inventory of a decrypted module: segments, sections, relocations, imported libraries, strings. |
| `psp_imports.py` | Decodes the module's import tables and resolves every imported symbol to a PSP API name. |
| `psp_strings.py` | Extracts and categorises the printable strings embedded in a module. |
| `psp_nids.json` | The PSP NID → symbol-name table used by `psp_imports.py` (1,764 entries). |
| `scrape_psp_nids.py` | Regenerates `psp_nids.json` from the upstream PPSSPP HLE sources. |
| `verify_engine_doc.py` | Re-derives every number in `analysis/ifrit_engine.md` and checks the document still matches the data. |
| `extract_bigfile.py` | Extracts the Jade "BIG" asset container (`IFRIT_BIN_PSP.BF`). |
| `extract_sound.py` | Extracts the DARE sound packages into WAV files. |
| `rea_x64.sh` | Runs REA under `qemu-x86_64` so the Ghidra backend works on a non-x86-64 host. |
| `patch_rea_probe_timeout.sh` | Raises REA's Java-probe deadline (needed for the Allegrex lane). |
| `install_dispatch_java.sh` | Installs the fork-free dispatching JDK wrapper REA requires. |
| `android/ndk-arm64-clang.sh` | Builds the native library with the host's ARM64 clang instead of the NDK's x86-64 one. |

## Typical session

```bash
tools/decrypt_eboot.sh work/iso/PSP_GAME/SYSDIR/EBOOT.BIN work/derived/ifrit.dec.elf
python3 tools/psp_module_inventory.py work/derived/ifrit.dec.elf
python3 tools/psp_imports.py        work/derived/ifrit.dec.elf
python3 tools/psp_strings.py        work/derived/ifrit.dec.elf
python3 tools/verify_engine_doc.py  work/derived/ifrit.dec.elf
```

`tools/psp_imports.py` and `tools/psp_module_inventory.py` are independent
decoders that read the same import tables; their per-library counts must
agree, and `verify_engine_doc.py` fails if the analysis document drifts away
from what the tools report.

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

The scrape yields 1,764 unique NIDs with zero conflicting names, and every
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
