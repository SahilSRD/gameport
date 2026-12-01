# Game assets

This directory is intentionally (almost) empty: the original PSP game data lives in
`work/iso` (extracted by the tooling under `tools/`) and is **not** copied into the repository.

The native asset loader (planned as `app/src/main/cpp/core/asset_loader.{h,cpp}`) will read the
game resources from this directory at runtime, for example:

```
app/src/main/assets/
  fonts/          bitmap fonts extracted from the PSP EBOOTs
  textures/       tile textures / atlases
  levels/         level data (converted by tools/)
  audio/          music and SFX
```

A `README.md` placeholder is kept here so the directory always exists in version control.
