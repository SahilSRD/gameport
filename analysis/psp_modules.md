# The PSP helper modules — updater, psmf and libpsmfplayer

The retail disc carries four PSP modules. Three of them sit outside the
main game executable, and all three have to be understood before the port
can replace them.

| File | Container | Role |
|---|---|---|
| `SYSDIR/EBOOT.BIN` | `~PSP` | The game itself (`ifrit`). See [`ifrit_engine.md`](ifrit_engine.md). |
| `SYSDIR/UPDATE/EBOOT.BIN` | `~PSP` | The updater that downloads and applies patches. |
| `USRDIR/psp/module/psmf.prx` | `~SCE` | The low-level PSMF container library. |
| `USRDIR/psp/module/libpsmfplayer.prx` | plain ELF | The PSMF player: demuxer plus H.264 decoder. |

---

## 1. Container formats

### 1.1 `~PSP`

A 0x150-byte header followed by a Kirk-encrypted payload. The header
records the module name, the devkit version, the decryption mode, the
encrypted size and a *tag* that selects the decryption scheme.

| Field | Offset | Notes |
|---|---|---|
| magic | `0x00` | `"~PSP"` |
| attribute | `0x04` | |
| modname | `0x0A` | 28 bytes, NUL padded |
| elf_size | `0x28` | |
| psp_size | `0x2C` | |
| entry | `0x30` | |
| devkitversion | `0x78` | |
| decrypt_mode | `0x7C` | |
| comp_size | `0xB0` | |
| tag | `0xD0` | Selects the key and the cipher. |
| scheck | `0xD4` | Signature area, empty for retail discs. |

The payload starts at `0x150`.

| Module | Tag | Mode | Decrypted size |
|---|---|---|---|
| `ifrit` | `0xD91613F0` | 9 | 6,337,748 |
| `updater` | `0x02000000` | 3 | 5,540,239 |

`tag = 0xD91613F0` is the "type 2" scheme, which is what most retail
modules use; `0x02000000` selects the simpler "type 0" scheme.

### 1.2 `~SCE`

A signed-module wrapper around an ordinary `~PSP` module:

```
0x00  "~SCE"
0x04  u32 header size (the payload starts at this offset)
0x08  ...
0x40  the ~PSP header
```

`psmf.prx` uses a 0x40-byte header. The Kirk decryptor only understands
`~PSP`, so the wrapper has to be stripped first; `tools/decrypt_eboot.sh`
does that automatically.

### 1.3 Compression

A module whose `~PSP` header has `comp_attribute` bit 0 set decrypts to a
**gzip stream**, not to the ELF. `psmf.prx` has `comp_attribute = 0x0001`
and decrypts to 6,418 bytes of gzip that expand to the 11,286-byte ELF.
The gzip member even carries the original file name (`psmf.prx.wos`).

A decoder that stops at "decryption succeeded" gets a file that starts
`1F 8B` and is not an ELF.

### 1.4 `SYSDIR/BOOT.BIN`

6,337,748 bytes of zeroes — a placeholder, not a bootable image.

---

## 2. Decrypting them

```bash
tools/decrypt_eboot.sh work/iso/PSP_GAME/SYSDIR/EBOOT.BIN            work/derived/ifrit.dec.elf
tools/decrypt_eboot.sh work/iso/PSP_GAME/SYSDIR/UPDATE/EBOOT.BIN     work/derived/updater.dec.elf
tools/decrypt_eboot.sh work/iso/PSP_GAME/USRDIR/psp/module/psmf.prx  work/derived/psmf.dec.elf
```

`libpsmfplayer.prx` needs no decryption: it is a plain ELF.

---

## 3. The updater

`SYSDIR/UPDATE/EBOOT.BIN` is a **VSH-mode** module (`moduleAttrs` has
bit `0x0800` set) named `updater`, version `0x0101`. It is the PSP's
self-update system, not part of the game.

Its import structure differs from the game's in two ways, and both were
real decoder bugs before they were found:

* **One combined stub section.** The game has one `.sceStub.text.<library>`
  section per library. The updater has a single `.sceStub.text` section
  of 1,208 bytes holding all 151 stubs, and the per-library split comes
  only from the `.lib.stub` records' `firstSymAddr` pointers.
* **NIDs interleaved with the names.** The updater stores three
  libraries' NID arrays inline in `.rodata.sceResident`, directly after
  the library name, instead of in `.rodata.sceNid`. A decoder that reads
  every NID out of `.rodata.sceNid` reads the wrong words for those
  libraries.

| | Game (`ifrit`) | Updater |
|---|---|---|
| Mode | user | VSH |
| Libraries | 23 | 32 |
| Imported symbols | 216 | 158 |
| NIDs in `.rodata.sceNid` | 216 | 151 |
| Stub sections | 23 (one per library) | 1 (combined) |
| Symbols resolved | 216 / 216 | 123 / 158 |

The 35 unresolved updater symbols all belong to VSH-internal libraries
that no emulator implements: `scePSAR`, `sceChkuppkg`, `sceIplUpdate`,
`sceSuspendCancler`, `sceChkDegeneration`, `sceNetworkUpdate`,
`sceLeptonUpdate`, `SetDisplayBuffer`, `batemu_inst`, `sceResmgr` and
`sceVshBridge` (7 of its 9 symbols — the other two are
`vshKernelLoadModuleBufferVSH` and `vshCtrlReadBufferPositive`). They
are firmware-update machinery and are irrelevant to the port.

The updater's remaining imports describe what the updater does:

| Library | Symbols | Purpose |
|---|---|---|
| `ThreadManForUser` | 33 | Threads, semaphores, event flags, callbacks, VPLs and FPLs. |
| `IoFileMgrForUser` | 14 | File I/O, including `sceIoAssign` / `sceIoUnassign` for the UMD device. |
| `sceReg` | 12 | The PSP registry: `sceRegOpenRegistry`, `sceRegGetKeyValue`, … |
| `sceGe_user` | 10 | Draws the updater's own text screen with display lists. |
| `sceAudio` | 9 | Plays the updater's sound effects. |
| `sceUmdUser` | 7 | Access-point and UMD drive control. |
| `scePower` | 5 | Battery state and standby requests. |
| `sceCtrl` | 4 | Controller input. |
| `ModuleMgrForUser` | 4 | `sceKernelLoadModule`, `sceKernelStartModule`, `sceKernelStopModule`, `sceKernelUnloadModule`. |
| `sceDisplay` | 3 | Display mode and framebuffer. |
| `sceSuspendForUser` | 3 | `sceKernelPowerLock`, `sceKernelPowerUnlock`, `sceKernelPowerTick`. |
| `sceNet` | 2 | `sceNetInit`, `sceNetTerm`. |
| `sceNetInet` | 2 | Socket layer. |
| `sceNetApctl` | 2 | Access-point control. |
| `sceNetAdhocctl` | 2 | Ad-hoc mode. |
| `sceRtc` | 2 | Clock. |
| `UtilsForUser` | 2 | D-cache writeback. |
| `SysMemUserForUser` | 1 | `sceKernelDevkitVersion`. |
| `sceHprm` | 1 | `sceHprmReadLatch`. |
| `sceDmac` | 1 | `sceDmacMemcpy`. |
| `LoadExecForUser` | 1 | `sceKernelExitGameWithStatus`. |

Note the **network** libraries: `sceNet`, `sceNetInet`, `sceNetApctl` and
`sceNetAdhocctl` are present, but the updater's HTTP stack lives in a
separate module rather than being imported here.

**The port does not need any of this.** The updater is PSP firmware
plumbing, not game code; on Android there is no UMD update path to
reimplement.

---

## 4. The PSMF video modules

### 4.1 `psmf.prx` — `scePsmf_library`

Decrypted: 11,286 bytes, `e_type = 0xFFA0` (ET_SCE).

**It imports nothing.** Its module info has `libstub == libstubend`, an
empty import table:

```
libent     = 0x00002744
libentend  = 0x00002768   (0x24 bytes = 9 library-entry words)
libstub    = 0x00002770
libstubend = 0x00002770   (empty - no imports)
```

That is correct, not a decoding failure: `psmf.prx` is a leaf library. It
exports the `scePsmf*` container API and calls nothing outside itself.

Because the module has no section table, the import tables can only be
reached through the program headers. See §5.

### 4.2 `libpsmfplayer.prx` — `scePsmfP_library`

75,080 bytes, a plain ELF (not `~SCE`-encrypted), **also with no section
table**: `e_shoff = 0`, `e_shnum = 0`.

Its import list is the most important finding in this document, because
it names the video decode path exactly:

| Library | Symbols | What the port needs |
|---|---|---|
| `sceMpeg` | **29** | The AVC/H.264 decoder: `sceMpegCreate`, `sceMpegAvcDecodeYCbCr`, `sceMpegAvcDecodeFlush`, `sceMpegAvcDecodeStopYCbCr`, `sceMpegAvcInitYCbCr`, `sceMpegAvcQueryYCbCrSize`, `sceMpegAvcCsc`, `sceMpegAvcCopyYCbCr`, `sceMpegGetAvcAu`, `sceMpegMallocAvcEsBuf`, `sceMpegFreeAvcEsBuf`, `sceMpegRingbuffer*`, `sceMpegCreate`, `sceMpegDelete`, … |
| `scePsmf` | **14** | The PSMF container: `scePsmfGetVideoInfo`, `scePsmfVerifyPsmf`, `scePsmfSetPsmf`, `scePsmfQueryStreamSize`, `scePsmfQueryStreamOffset`, `scePsmfSpecifyStreamWithStreamType`, `scePsmfGetEPWithId`, `scePsmfGetEPidWithTimestamp`, `scePsmfCheckEPmap`, `scePsmfGetPresentationStartTime`, `scePsmfGetPresentationEndTime`, `scePsmfGetNumberOfSpecificStreams`, `scePsmfGetCurrentStreamType` |
| `sceHttp` | 20 | Streaming over HTTP (unused for local PMF files). |
| `sceParseHttp` | 1 | `sceParseHttpResponseHeader`. |
| `ThreadManForUser` | 26 | Threads, semaphores, event flags, VPLs. |
| `IoFileMgrForUser` | 9 | File I/O, including the async variants. |
| `sceUmdUser` | 4 | `sceUmdWaitDriveStatCB`, `sceUmdCancelWaitDriveStat`, `sceUmdGetDriveStat`, `sceUmdWaitDriveStat`. |
| `Kernel_Library` | 6 | `sceKernelMemcpy`, `sceKernelMemset`, LW mutexes. |
| `UtilsForUser` | 2 | D-cache maintenance. |
| `sceDmac` | 1 | `sceDmacMemcpy`. |
| `sceNet` | 1 | `sceNetFreeThreadinfo`. |
| `scePspNpDrm_user` | 1 | `sceNpDrmEdataSetupKey`. |

**114 imported symbols across 12 libraries, all resolved.**

The important conclusion: **the PSP's video path is MPEG-4 AVC/H.264**.
`sceMpegAvcDecodeYCbCr` and friends are the PSP's dedicated hardware AVC
decoder. The PMF files are therefore H.264 elementary streams in a
PSP-specific container, and the port needs:

1. a PMF demuxer (the `scePsmf*` API), and
2. an H.264 decoder — the NDK ships one in `media/NdkMediaCodec`, but
   that needs a `Surface`; a software decoder such as FFmpeg is simpler
   to drive from the engine's own frame loop.

`sceMpegAtracDecode` and `sceMpegGetAtracAu` are also present, so the
same library handles ATRAC3 audio carried inside the video stream.

### 4.3 The video assets

21 PMF files under `USRDIR/video/`, all beginning with the magic
`PSMF0015`:

```
01_Prince_Mistake.pmf    02_Lamya_Regeneration.pmf
01_Tales.pmf             03_Talah_Liberation.pmf
02_Tales.pmf             04_Talah_Regeneration.pmf
03_Tales.pmf             05_Interlude1.pmf
04_Tales.pmf             06_Najmah_Liberation.pmf
05_Tales.pmf             07_Najmah_Regeneration.pmf
08_Interlude2.pmf        09_AhihudKill1.pmf
10_AhihudKill2.pmf       11_Epilogue.pmf
Credits.pmf              Ifrit_intro.pmf
loading.pmf              poplogo.pmf
ubilogo.pmf
```

The `01_Tales` … `05_Tales` sequence are the five "Tales" chapters that
play between the acts; the rest are cut-scenes, logos and the loading
loop.

---

## 5. Reading a module with no section table

A retail PRX may be shipped with its section table stripped. Everything
the import tables need is still there, but it has to be reached through
the program headers:

1. **Find the module info.** The PSP firmware looks for the
   `PspModuleInfo` structure at the *first* segment's physical address
   (`p_paddr & 0x7FFFFFFF`), which is a **file offset**, not a virtual
   address. For `libpsmfplayer.prx` that is `0xD6C4`; the structure
   there reads `name = "scePsmfP_library"`, which confirms the location.

   ```
   u16 moduleAttrs
   u16 moduleVersion
   char name[28]
   u32 gp
   u32 libent, libentend
   u32 libstub, libstubend
   ```

2. **Build a virtual-address map** from the `PT_LOAD` segments. For
   `libpsmfplayer.prx`, segment 0 maps virtual `0x00000000` to file
   `0x000000A0`, so `file = vaddr + 0xA0`.

3. **Walk `.lib.stub`** between `libstub` and `libstubend`, following the
   variable record size.

4. **Follow the record's pointers.** `nidData` gives the NID array and
   `firstSymAddr` gives the stubs; both are virtual addresses that the
   segment map resolves.

For `libpsmfplayer.prx` the module info says:

```
libent     = 0x0000D504   libentend = 0x0000D528
libstub    = 0x0000D530   libstubend = 0x0000D620   (0xF0 bytes = 12 records)
```

and the module info itself sits at virtual `0xD624` — immediately after
the import table ends at `0xD620`, which is a good sign that the walk
landed in the right place.

`tools/psp_imports.py` does all of this automatically: it uses the
section table when there is one and falls back to the program headers when
there is not. The report says which path it took:

```
$ python3 tools/psp_imports.py work/iso/PSP_GAME/USRDIR/psp/module/libpsmfplayer.prx
file                 : work/iso/PSP_GAME/USRDIR/psp/module/libpsmfplayer.prx
module               : scePsmfP_library (user mode, version 0x0101)
module info pointers : libent=True libstub=True
import tables from   : segments
imported libraries   : 12
imported symbols     : 114
symbols resolved     : 114
```

---

## 6. What the port has to do

| PSP component | Port replacement |
|---|---|
| `updater` (VSH updater) | **Nothing.** It is firmware plumbing. |
| `psmf.prx` (`scePsmf*`) | A PMF demuxer in C++, driven by the same `scePsmf*` call names so the engine's logic ports directly. |
| `libpsmfplayer.prx` (`sceMpegAvc*`) | An H.264 decoder. The PSP had a hardware AVC decoder; the port needs a software one (FFmpeg) or the NDK's `NdkMediaCodec`. |
| `sceMpegAtracDecode` / `sceMpegGetAtracAu` | ATRAC3 audio inside the video stream — already covered by the DARE/ATRAC3 work in [`sound_format.md`](sound_format.md). |
| `sceHttp*` | Not needed: the PMF files are local assets, not streamed. |

---

## 7. Reproducing this

```bash
# Decrypt the three encrypted modules
tools/decrypt_eboot.sh work/iso/PSP_GAME/SYSDIR/UPDATE/EBOOT.BIN     work/derived/updater.dec.elf
tools/decrypt_eboot.sh work/iso/PSP_GAME/USRDIR/psp/module/psmf.prx  work/derived/psmf.dec.elf

# Decode the import tables
python3 tools/psp_imports.py work/derived/updater.dec.elf
python3 tools/psp_imports.py work/derived/psmf.dec.elf
python3 tools/psp_imports.py work/iso/PSP_GAME/USRDIR/psp/module/libpsmfplayer.prx

# Confirm the resolved names against the SHA-1 NID hash
python3 tools/psp_nid_hash.py --check work/derived/updater.dec.elf
python3 tools/psp_nid_hash.py --check work/derived/psmf.dec.elf
python3 tools/psp_nid_hash.py --check work/iso/PSP_GAME/USRDIR/psp/module/libpsmfplayer.prx
```
