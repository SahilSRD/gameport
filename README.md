# gameport — Prince of Persia: The Forgotten Sands (PSP) → native Android ARM64

Static analysis and native-port workspace for the PSP retail release
(`Prince of Persia - The Forgotten Sands (Asia) (En) (v1.01)`, Ubisoft / Jade engine).

- ISO source: `/sdcard/REA/Game1/Prince of Persia - The Forgotten Sands (Asia) (En) (v1.01).iso`
- Target APK: `arm64-v8a`, `minSdk 21`, `targetSdk 34`
- Analysis engine: [REA](https://github.com/morluto/rea) (Ghidra provider)

## Layout

| Path | Purpose |
|---|---|
| `tools/` | Decryption, module analysis, asset extraction (see `tools/README.md`) |
| `analysis/` | Format specifications and engine findings |
| `app/` | Android Gradle project (native ARM64 C++ core) |
| `docs/` | Build and porting notes |
| `.github/workflows/` | CI: release APK build |

## Documentation

| Document | Contents |
|---|---|
| [`docs/STATUS.md`](docs/STATUS.md) | **Current implementation status** — verified build/test results, working/stubbed subsystems, known blockers |
| [`analysis/ifrit_engine.md`](analysis/ifrit_engine.md) | The ifrit engine: module layout, relocations, all 216 PSP imports, subsystems, port mapping |
| [`analysis/psp_modules.md`](analysis/psp_modules.md) | The updater and the PSMF video modules: container formats, import tables, the H.264 decode path |
| [`analysis/bigfile_format.md`](analysis/bigfile_format.md) | The Jade "BIG" asset container (`IFRIT_BIN_PSP.BF`) |
| [`analysis/sound_format.md`](analysis/sound_format.md) | The DARE sound package format and ATRAC3 extraction |
| [`analysis/eboot_decryption.md`](analysis/eboot_decryption.md) | How `~PSP` executables are decrypted |
| [`docs/ANDROID_BUILD.md`](docs/ANDROID_BUILD.md) | Reproducible Android build, tool-version matrix, asset install |
| [`docs/REA_X64_LANE.md`](docs/REA_X64_LANE.md) | Running REA's Ghidra backend on a non-x86-64 host |
| [`tools/README.md`](tools/README.md) | Tool reference and data provenance |

## Workflow

```bash
# Unpack the UMD (7z, or any ISO extractor) into work/iso
tools/extract_iso.sh "Prince of Persia - The Forgotten Sands (Asia) (En) (v1.01).iso" work/iso

# Decrypt and analyse the main module
tools/decrypt_eboot.sh work/iso/PSP_GAME/SYSDIR/EBOOT.BIN work/derived/ifrit.dec.elf
python3 tools/psp_module_inventory.py work/derived/ifrit.dec.elf
python3 tools/psp_imports.py        work/derived/ifrit.dec.elf
python3 tools/psp_strings.py        work/derived/ifrit.dec.elf
python3 tools/verify_engine_doc.py  work/derived/ifrit.dec.elf

# The helper modules: the updater and the PSMF video libraries
tools/decrypt_eboot.sh work/iso/PSP_GAME/USRDIR/psp/module/psmf.prx work/derived/psmf.dec.elf
python3 tools/verify_modules_doc.py

# Unpack the asset container and the sound packages
python3 tools/extract_bigfile.py work/iso/PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF \
    -o work/big --extract
python3 tools/extract_sound.py work/iso/PSP_GAME/USRDIR/sound/bin/PSP/Packages \
    -o work/sound

# Build the Android APK
cd app && ./gradlew assembleRelease
```

## Copyrighted material

The game data — ISO, decrypted EBOOT, BIG file, sound packages — belongs to
Ubisoft and is **never committed**. `app/.gitignore` excludes
`app/src/main/assets/game/` so the assets can only be installed locally; see
`app/src/main/assets/README.md` for the expected layout.

What lives in this repository is original analysis: format specifications,
decoders written from scratch, and the port's own source.
