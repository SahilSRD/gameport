# Game assets

This directory is intentionally (almost) empty: the original PSP game data lives in
`work/iso` (extracted by the tooling under `tools/`) and is **not** copied into the repository.

Prince of Persia: The Forgotten Sands (PSP) is a commercial Ubisoft title. Its data files
(bigfiles, sound packages, videos) are copyrighted and must never be committed to this
repository. They are installed locally only — see `docs/ANDROID_BUILD.md` for the exact
copy commands.

## Expected layout

The native asset loader (planned as `app/src/main/cpp/core/asset_loader.{h,cpp}`) reads the
game resources from `assets/game/` at runtime:

```
app/src/main/assets/
  README.md                 this file (the only tracked file in assets/)
  game/                     <- installed locally, NOT tracked
    data/                   unpacked Jade BIG bigfile tree
      *.bin                 extracted model / texture / animation chunks
    sound/                  decoded sound packages
      *.wav                 SFX, one file per cue
      *.ogg / *.at3         music streams (ATRAC3)
    video/                  pre-rendered FMV segments
      *.pmf                 PSP video container
    fonts/                  bitmap fonts extracted from the PSP EBOOTs
    levels/                 level data (converted by tools/)
```

The `.gitignore` at the repository root already excludes `build/`, `*.apk`, `local.properties`
and `work/`, so the extracted tree under `work/iso` stays out of version control. The
module-local `app/.gitignore` additionally excludes `app/src/main/assets/game/`, so the
assets can be installed directly into the module without any risk of committing them.

## Naming conventions

| Kind | Extension | Produced by |
|---|---|---|
| Jade BIG bigfile | `*.BF` | `tools/extract_bigfile.py` |
| PSP EBOOT module | `*.PRX` | `tools/extract_iso.sh` (ISO unpacking) |
| Sound package | `*.SPK` / `*.LSPK` | `tools/extract_sound.py` |
| PSP video container | `*.PMF` | `tools/extract_iso.sh` (ISO unpacking) |
| Decoded PCM audio | `*.wav` | `tools/extract_sound.py` |

The `androidResources.noCompress` list in `app/build.gradle.kts` keeps these extensions
stored uncompressed inside the APK (`bin`, `gao*`, `pmf`, `spk`, `lpk`, `lspk`, `pk`, `bao`),
so the native loader can `mmap` them straight out of the APK instead of inflating them at
startup.
