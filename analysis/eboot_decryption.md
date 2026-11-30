# Retail PSP EBOOT decryption (`~PSP` type 9)

## What the file is

`SYSDIR/EBOOT.BIN` (6,338,096 bytes) is the retail PSP executable of the game.
It is not an ELF file: it is a PSP module with a 0x150 byte `~PSP` header in
front of an encrypted ELF payload. `SYSDIR/BOOT.BIN` is a 6,337,748 byte
all-zero placeholder; the decrypted payload has exactly that size.

The header layout is the PSP `PSP_Header` used by PPSSPP
(`Core/ELF/PrxDecrypter.h`):

| offset | size | field | value in this game |
| --- | --- | --- | --- |
| 0x00 | 4 | `signature` | `~PSP` (`0x5053507E`) |
| 0x04 | 2 | `attribute` | `0x0000` |
| 0x06 | 2 | `comp_attribute` | `0x0000` |
| 0x08 | 1 | `module_ver_lo` | `0x01` |
| 0x09 | 1 | `module_ver_hi` | `0x01` |
| 0x0A | 28 | `modname` | `ifrit` |
| 0x26 | 1 | `version` | `0x00` |
| 0x27 | 1 | `nsegments` | `0x00` |
| 0x28 | 4 | `elf_size` | `0x0060B4D4` (6,337,748) - decrypted ELF size |
| 0x2C | 4 | `psp_size` | `0x0060B630` (6,338,096) - file size |
| 0x30 | 4 | `entry` | `0x00001700` - entry point of the game |
| 0x34 | 4 | `modinfo_offset` | `0x0041A870` |
| 0x38 | 4 | `bss_size` | `0x0005CA54` |
| 0x3C | 8 | `seg_align[4]` | `0x0080, 0x0080` |
| 0x44 | 16 | `seg_address[4]` | `0x0046B8E0, 0, 0x0046B8DC, 0` |
| 0x54 | 16 | `seg_size[4]` | `0x0046B8DC, 0x0005E2C0, 0, 0` |
| 0x64 | 20 | `reserved[5]` | zero |
| 0x78 | 4 | `devkitversion` | `0x06020010` (PSPSDK 6.20.0010) |
| 0x7C | 4 | `decrypt_mode` | `9` |
| 0x80 | 0x30 | `key_data0` | Kirk key material |
| 0xB0 | 4 | `comp_size` | `0x0060B4D4` |
| 0xB4 | 4 | `_80` | `0x00000080` |
| 0xB8 | 8 | `reserved2[2]` | zero |
| 0xC0 | 0x10 | `key_data1` | Kirk key material |
| 0xD0 | 4 | `tag` | `0xD91613F0` |
| 0xD4 | 0x58 | `scheck` | zero here (not sign-checked) |
| 0x12C | 4 | `key_data2` | key material |
| 0x130 | 4 | `oe_tag` | key material |
| 0x134 | 0x1C | `key_data3` | key material |

The encrypted payload starts at **0x150** and runs to the end of the file.
The whole payload region has an entropy of ~7.95 bits/byte, so no part of it
is plaintext, compressed or merely XOR-obfuscated with a repeating key.

## Decryption

The cipher is the PSP's **Kirk** engine. The decryption routine for this
module is the "type 2" branch of the upstream PSP PRX decryptor (the tag
`0xD91613F0` selects it), which:

1. expands the tag's key/code pair into a 0x30 byte XOR buffer,
2. rebuilds the Kirk command-1 header from the module header,
3. verifies a SHA-1 over the reconstructed header,
4. runs the Kirk AES decryption over the payload.

The implementation used here is the upstream one from PPSSPP
(`Core/ELF/PrxDecrypter.cpp` plus `ext/libkirk`), which is fetched and built
on demand by `tools/decrypt_eboot.sh`; no GPL source is vendored in this
repository.

```
tools/decrypt_eboot.sh work/iso/PSP_GAME/SYSDIR/EBOOT.BIN work/derived/ifrit.dec.elf
```

Result:

```
~PSP header: modname="ifrit" devkit=06020010 decrypt_mode=9 elf_size=6337748 psp_size=6338096 tag=d91613f0
decrypted 6337748 bytes
```

No fuse id is needed: retail ISO executables are not sign-checked
(`scheck` is all zero), so the decryption is console independent.

## The decrypted ELF

```
Type:                 Processor Specific (0xFFA0)  <- PSP ET_SCE, not ET_EXEC
Machine:              MIPS R3000 (Allegrex)
Entry point address:  0x1700
Flags:                0x10a23001  (noreorder, gs464, eabi32, mips2)
Program headers:      3
Section headers:      53
```

Program headers:

| type | offset | vaddr | filesz | memsz | flags |
| --- | --- | --- | --- | --- | --- |
| LOAD | 0x000100 | 0x00000000 | 0x46B8DC | 0x46B8DC | RWE |
| LOAD | 0x46B9E0 | 0x0046B8E0 | 0x00186C | 0x05E2C0 | RW |
| `LOPROC+0xa0` | 0x46D250 | 0x00000000 | 0x19D670 | 0 | - |

The third segment is the PSP module-info segment and carries the relocation
tables (`.rel.text`, `.rel.lib.ent`, `.rel.rodata.sceModuleInfo`,
`.rel.rodata.sceResident`, `.rel.rodata`, `.rel.data`, `.rel.eh_frame`,
`.rel.cplinit`, `.rel.linkonce.d`).

Notable sections: `.text`, the PSP stub groups (`.sceStub.text.sceGe_user`,
`.sceStub.text.sceDisplay`, `.sceStub.text.sceCtrl`, `.sceStub.text.sceMpeg`,
`.sceStub.text.scePsmfPlayer`, `.sceStub.text.sceAtrac3plus`,
`.sceStub.text.sceRtc`, `.sceStub.text.sceUmdUser`, `.sceStub.text.sceUtility`,
`.sceStub.text.sceUsb`, `.sceStub.text.scePower`, `.sceStub.text.sceImpose`),
the library tables `.lib.ent` / `.lib.stub`, `.rodata.sceModuleInfo`,
`.rodata.sceResident`, `.rodata.sceNid`, `.rodata`, `.data`, `.eh_frame`,
`.ctors`, `.dtors`.

## Making it analysable

REA's PSP Allegrex profile only admits **static ET_EXEC** ELF32 images with
the verified PSPSDK producer declaration (`e_flags == 0x10a23001`) and a
24-byte MIPS ABI flags record. Retail modules are `ET_SCE` (`0xFFA0`) and
carry no ABI flags record, so `tools/make_et_exec.py` rewrites a *copy*:

* `e_type` becomes `ET_EXEC` (2),
* `e_flags` is left untouched (`0x10a23001`),
* one `SHT_MIPS_ABIFLAGS` section (`0x7000002A`) is appended to the existing
  section table, pointing at a 24-byte ABI record that declares MIPS-II,
  32-bit registers, single-precision hard float, no ASEs, `flags1 = 1`,
* every original byte keeps its file offset, so all segment offsets, the
  module-info segment and the code bytes stay byte-identical.

```
python3 tools/make_et_exec.py work/derived/ifrit.dec.elf work/derived/ifrit.et_exec.elf
```

The result is what REA imports with the `PspElfLoader` and the
`Allegrex:LE:32:default` language (see `docs/REA_X64_LANE.md`).
