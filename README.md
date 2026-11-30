# gameport — Prince of Persia: The Forgotten Sands (PSP) → native Android ARM64

Static analysis and native-port workspace for the PSP retail release
(`Prince of Persia - The Forgotten Sands (Asia) (En) (v1.01)`, Ubisoft / Jade engine).

- ISO source: `/sdcard/REA/Game1/Prince of Persia - The Forgotten Sands (Asia) (En) (v1.01).iso`
- Target APK: `arm64-v8a`, `minSdk 21`, `targetSdk 34`
- Analysis engine: [REA](https://github.com/morluto/rea) (Ghidra provider)

## Layout

| Path | Purpose |
|---|---|
| `tools/` | ISO extraction, bigfile unpacking, sound decoding, PSP module tools |
| `analysis/` | REA evidence + findings (see `analysis/FINDINGS.md`) |
| `app/` | Android Gradle project (native ARM64 C++ core) |
| `docs/` | Porting notes: format maps, MIPS→ARM64 strategy |
| `.github/workflows/` | CI: APK build + analysis artifact upload |

## Workflow

```bash
tools/extract_iso.sh <iso> work/iso          # unpack UMD
tools/extract_bigfile.py <IFRIT_BIN_PSP.BF> out/   # unpack Jade BIG bigfile
tools/extract_sound.py <Packages dir> out/    # decode ATRAC3 sound packages
```
