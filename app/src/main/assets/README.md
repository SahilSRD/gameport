# Game assets

This directory holds the game's data files. The files themselves are **not** part of the
repository: *Prince of Persia: The Forgotten Sands* is a commercial Ubisoft title, and its
bigfiles, sound packages and videos are copyrighted. They are staged on the developer's
machine and packaged into the APK by the Android build, but they are never committed.

The only tracked file in this directory is this README.

## Staging the assets

The data is extracted from the UMD image into `work/iso` by `tools/extract_iso.sh`. That tree
is then copied into the module's assets folder by:

```
python3 tools/build_assets.py
```

The tool needs nothing but Python 3. It removes the staged subtree (`game/disc0`) before it
copies, so a re-run can never leave a stale file behind, and it refuses to stage the data
into a directory that git would track. Files that other steps stage in `game/` itself are
left alone.

It also stages the decrypted main module (`work/derived/ifrit.dec.elf`, produced by
`tools/decrypt_eboot.sh`) as `game/eboot.bin`. The app cannot decrypt the EBOOT on its own,
so the module is read straight out of the APK before the guest starts.

| Option | Meaning |
|---|---|
| `--iso DIR` | extracted ISO tree (default `work/iso`) |
| `--out DIR` | destination (default `app/src/main/assets/game`) |
| `--skip-videos` | skip `USRDIR/video` — this is the default |
| `--no-skip-videos` | copy the 21 PMF videos as well |
| `--skip-sound` | skip `USRDIR/sound/bin` |
| `--no-skip-sound` | copy the sound packages — this is the default |
| `--module FILE` | decrypted main module (default `work/derived/ifrit.dec.elf`) |
| `--no-module` | stage the disc tree without the executable |

The videos are skipped by default because they are 293 MB of the 572 MB disc and the movie
player is not part of the port yet. The sound packages are copied by default, because the
game reads them from the disc while it runs.

## Layout

```
app/src/main/assets/
  README.md                 this file (the only tracked file in assets/)
  game/                     <- staged locally, NOT tracked
    eboot.bin               the decrypted main module
    disc0/
      PSP_GAME/
        SYSDIR/...          system files (updates)
        USRDIR/
          IFRIT_BIN_PSP.BF  Jade BIG bigfile
          JADE_PSP.INI      the game's configuration
          images/...
          psp/...           the EBOOT modules
          sound/bin/...     the sound packages
          video/...         the PMF movies (only with --no-skip-videos)
```

## How the loader finds the files

`app/src/main/cpp/core/asset_loader.{h,cpp}` implements the PSP's file system on top of
Android's `AAssetManager`. The PSP's devices all show the same UMD content, so the device
prefix only selects the `disc0` subtree:

| PSP path | asset in the APK |
|---|---|
| `disc0:/PSP_GAME/USRDIR/JADE_PSP.INI` | `game/disc0/PSP_GAME/USRDIR/JADE_PSP.INI` |
| `ms0:/PSP_GAME/USRDIR/JADE_PSP.INI` | `game/disc0/PSP_GAME/USRDIR/JADE_PSP.INI` |
| `umd:/PSP_GAME/USRDIR/JADE_PSP.INI` | `game/disc0/PSP_GAME/USRDIR/JADE_PSP.INI` |
| `umd1:/PSP_GAME/USRDIR/JADE_PSP.INI` | `game/disc0/PSP_GAME/USRDIR/JADE_PSP.INI` |

The assets inside an APK are read only. The loader therefore refuses every call that would
change the file system (`mkdir`, `rmdir`, `remove`, `rename` and `write`) with the PSP's
read-only error `0x80020008`, and it reports the size of a file from the asset manager
instead of from a directory entry.

## Git

`app/.gitignore` excludes `/src/main/assets/game/`, so the staged data never shows up in
`git status` and cannot be committed by accident. The root `.gitignore` excludes `work/`,
which keeps the extracted ISO tree out of the repository as well.

The `androidResources.noCompress` list in `app/build.gradle.kts` keeps the extensions of the
container files (`bin`, `pmf`, `spk`, `lpk`, `lspk`, `pk`, `bao`, …) stored uncompressed
inside the APK, so the native loader can read them straight out of the package.
