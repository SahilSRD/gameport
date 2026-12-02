# The ifrit engine on PSP — structure, subsystems and port mapping

Reverse-engineering notes for the main game module of *Prince of Persia: The
Forgotten Sands* (PSP, Ubisoft / Jade engine).

All findings below are backed by either REA's Ghidra-backed analysis of the
decrypted module (`analysis/evidence/ifrit_overview.json`, produced by
`tools/rea_x64.sh analyze`) or by static parsing with the tools in `tools/`.
Addresses are virtual addresses in the module's own address space
(`image_base = 0`).

---

## 1. Summary

| Question | Answer |
|---|---|
| What is the code? | A single statically-linked ELF32 Allegrex executable, `ifrit`, 6,337,748 bytes. |
| How big is the code? | `.text` is 0x419EC4 bytes (4.30 MB); REA/Ghidra recovers **14,754 procedures**. |
| How much data? | `.rodata` is 0x43D18 bytes (278 KB); **1,083 strings** are defined. |
| What runtime? | Jade/ifrit, Ubisoft's proprietary engine. |
| What is the asset container? | `USRDIR/IFRIT_BIN_PSP.BF`, a Jade "BIG" file with 1011 entries. |
| How many relocations? | **211,662** across 10 target sections. |
| What PSP APIs? | 23 resident libraries, **216 imported symbols** — all resolved to names. |

---

## 2. Module identity

Decrypted from `SYSDIR/EBOOT.BIN` (see `analysis/eboot_decryption.md`).

| Field | Value |
|---|---|
| Module name | `ifrit` |
| `e_type` | `0xFFA0` (ET_SCE — PSP relocatable) |
| `e_flags` | `0x10A23001` (noreorder, gs464, eabi32, mips2) |
| `e_entry` | `0x1700` |
| Program headers | 3 |
| Section headers | 53 |
| devkit version | `0x06020010` |
| decrypt mode | 9 |

The module is a **PSP relocatable** (`ET_SCE`), not a static executable. For
analysis, `tools/make_et_exec.py` produces an `ET_EXEC` copy carrying a
24-byte `SHT_MIPS_ABIFLAGS` record so that REA's PSP Allegrex profile admits
it. The copy preserves every original byte at its original offset.

### Load segments

| Segment | File offset | Virtual address | Size | Mem size | Flags |
|---|---|---|---|---|---|
| `LOAD0` | `0x000100` | `0x00000000` | `0x46B8DC` | `0x46B8DC` | RWE |
| `LOAD1` | `0x46B9E0` | `0x0046B8E0` | `0x00186C` | `0x05E2C0` | RW |
| `LOPROC+0xA0` | `0x46D250` | — | `0x19D670` | — | module info + relocations |

The third segment is the PSP-specific module-info segment (`PT_MIPS_LOPROC`
with `+0xA0`), which holds `.lib.ent`, `.lib.stub`, `.rodata.sceModuleInfo`,
`.rodata.sceResident`, `.rodata.sceNid` and the relocation tables.

### Module info structure

`.rodata.sceModuleInfo` (`0x41A870`, 0x34 bytes) follows the PSP SDK's
`PspModuleInfo` layout:

| Field | Value | Meaning |
|---|---|---|
| `moduleAttrs` | `0x0000` | user-mode module (not `0x0800` VSH, not `0x1000` kernel) |
| `moduleVersion` | `0x0101` | module version |
| `name` | `ifrit` | module name |
| `gp` | `0x00000000` | global offset table pointer (unused) |
| `libent` | `0x0041A588` | == `.lib.ent` section address |
| `libentend` | `0x0041A598` | == `.lib.ent` section end |
| `libstub` | `0x0041A5A0` | == `.lib.stub` section address |
| `libstubend` | `0x0041A76C` | == `.lib.stub` section end |

Every pointer matches the real section address exactly. This is the
cross-check that makes the import tables below trustworthy — a decoder that
agrees with the module's own bookkeeping is reading the right structure.

---

## 3. Sections

| Section | Address | Size | Notes |
|---|---|---|---|
| `.text` | `0x00000000` | `0x419EC4` | All executable code. |
| `.rel.text` | — | `0x131820` | 156,420 relocations against `.text`. |
| `.sceStub.text.*` (23) | `0x419EC4`+ | ~1.2 KB | PSP import stubs, one group per library. |
| `.lib.ent` | `0x41A588` | `0x10` | Library entry table. |
| `.lib.stub` | `0x41A5A0` | `0x1CC` | Stub dispatch table (23 × 20-byte records). |
| `.rodata.sceModuleInfo` | `0x41A770` | `0x34` | Module info structure. |
| `.rodata.sceResident` | `0x41A7A4` | `0x1D0` | The 23 resident PSP libraries. |
| `.rodata.sceNid` | `0x41A974` | `0x360` | 216 NIDs, one per imported symbol. |
| `.rodata` | `0x41ACD8` | `0x43D18` | Engine strings, asset paths, diagnostics. |
| `.data` | `0x45EA00` | `0xCE55` | Mutable engine state. |
| `.eh_frame` | — | — | Exception unwind tables. |
| `.cplinit` | — | `0x168` | C++ static-constructor list. |

---

## 4. Relocations

The PSP SDK emits relocations in **`SHT_MIPS_REL` (`0x700000A0`)** sections,
not the generic `SHT_REL` (9) that a stock MIPS toolchain produces. A decoder
that only accepts `SHT_REL` sees *zero* relocations in a retail PSP module.
This was a real bug in `tools/psp_module_inventory.py`, now fixed.

The 8-byte entries are `u32 r_offset; u32 r_info`, with the generic MIPS
split `r_info = (symbol << 8) | type`. Only nine distinct `r_info` values
occur in the whole module, and every one decomposes into a known MIPS type in
the low byte.

| Target section | Entries | Types |
|---|---|---|
| `.text` | 156,420 | `R_MIPS_26` 55,481 · `R_MIPS_HI16` 31,963 · `R_MIPS_LO16` 68,976 |
| `.rodata` | 51,132 | `R_MIPS_32` |
| `.data` | 3,400 | `R_MIPS_32` |
| `.linkonce.d` | 583 | `R_MIPS_32` |
| `.lib.stub` | 69 | `R_MIPS_32` |
| `.cplinit` | 45 | `R_MIPS_32` |
| `.rodata.sceResident` | 6 | `R_MIPS_32` |
| `.rodata.sceModuleInfo` | 4 | `R_MIPS_32` |
| `.eh_frame` | 2 | `R_MIPS_32` |
| `.lib.ent` | 1 | `R_MIPS_32` |

**Totals:** `R_MIPS_LO16` 68,976 · `R_MIPS_26` 55,481 · `R_MIPS_32` 55,242 ·
`R_MIPS_HI16` 31,963 — **211,662 relocations**.

`R_MIPS_26` is the branch-and-link used for every direct call; the
`HI16`/`LO16` pairs address 32-bit constants in `.rodata` and `.data`. The
`R_MIPS_32` entries in `.rodata` are absolute pointers (for example the
`Dare::SND_PackageManager` vtable).

`r_offset` is the **absolute** virtual address of the relocated word, so the
inventory reports both the raw value and the offset relative to the target
section.

---

## 5. PSP imports

### 5.1 The import tables

A PSP module records its imports in four cooperating structures:

| Structure | Address | Size | Content |
|---|---|---|---|
| `.rodata.sceResident` | `0x41A8A4` | `0x1D0` | 23 library names, each preceded by a 4-byte attribute word |
| `.rodata.sceNid` | `0x41AA74` | `0x360` | 216 × `u32` NIDs — one per imported symbol |
| `.lib.stub` | `0x41A6A0` | `0x1CC` | 23 × 20-byte records binding name → NID range → stubs |
| `.sceStub.text.<lib>` | `0x419EC4`+ | ~1.2 KB | 216 × 8-byte import stubs |

A `.lib.stub` record is the PSP SDK's `SceLibStubEntry`:

```
u32 name           pointer to the library name in .rodata.sceResident
u16 version        library version
u16 flags          module attributes
u8  size           record size in 32-bit words (5, 6 or 7)
u8  numVars        number of imported variables
u16 numFuncs       number of imported functions
u32 nidData        pointer to the library's NID array
u32 firstSymAddr   address of the library's first import stub
u32 varData        pointer to the variable relocation list (size >= 6)
u32 extra          (size >= 7)
```

The record size is **variable**, so the table cannot be walked with a fixed
stride. In this module every record is 5 words (20 bytes), giving 23
records in the 0x1CC-byte section.

The NID pointer is the *end* of the library's NID run (the table is laid out
back-to-front), and the record's `numFuncs` gives the run length. Every
record was checked: the runs are contiguous, they tile the 216-entry NID
table exactly once, and each count matches the byte length of the
corresponding stub section divided by 8.

**A stub is 8 bytes, not 16.** The first word is the jump target
(`08 00 E0 03` = `j 0x03E00008`, into the stub dispatch table) and the second
is the delay-slot / padding word.

**The NID array is located by the record, not by a fixed section.** This
module keeps all 216 NIDs in `.rodata.sceNid`, but the game's VSH updater
module interleaves some libraries' NIDs into `.rodata.sceResident` right
after the library name instead. A decoder that assumes every NID lives in
`.rodata.sceNid` reads the wrong words for those libraries.

### 5.2 The 23 resident libraries

All 23, with their version, flags and their share of the 216 symbols:

| Library | Version | Flags | Symbols | Role in the port |
|---|---|---|---|---|
| `sceGe_user` | `0x0011` | `0x4001` | 14 | Graphics engine — the PSP's fixed-function 3D pipeline. |
| `sceDisplay` | `0x0011` | `0x4001` | 3 | Display mode and framebuffer setup. |
| `sceCtrl` | `0x0011` | `0x4001` | 2 | Dual-analog controller input. |
| `sceSuspendForUser` | `0x0011` | `0x4000` | 3 | Power ticks. |
| `UtilsForUser` | `0x0011` | `0x4001` | 6 | `libc` time/clock, d-cache maintenance. |
| `ThreadManForUser` | `0x0011` | `0x4001` | 37 | Threads, semaphores, event flags, callbacks. |
| `SysMemUserForUser` | `0x0011` | `0x4000` | 6 | Partition memory allocation. |
| `StdioForUser` | `0x0011` | `0x4001` | 3 | `stdin` / `stdout` / `stderr`. |
| `ModuleMgrForUser` | `0x0011` | `0x4001` | 8 | Module load/unload (the `psmf.prx` loader). |
| `LoadExecForUser` | `0x0011` | `0x4001` | 2 | `sceKernelExitGame`, exit callbacks. |
| `Kernel_Library` | `0x0011` | `0x0001` | 8 | `memcpy`/`memset`, LW mutexes, interrupt suspend. |
| `IoFileMgrForUser` | `0x0011` | `0x4001` | 17 | File I/O: open/read/write/close, directories. |
| `sceImpose` | `0x0011` | `0x4001` | 2 | Language mode (EU/Japanese). |
| `scePower` | `0x0011` | `0x4001` | 5 | Clock frequency control. |
| `sceUsb` | `0x0011` | `0x4009` | 4 | USB device control. |
| `sceUtility` | `0x0011` | `0x4001` | 15 | OSK, message dialogs, savedata. |
| `sceUmdUser` | `0x0011` | `0x4001` | 6 | UMD drive access. |
| `sceRtc` | `0x0011` | `0x4001` | 6 | Real-time clock. |
| `sceAtrac3plus` | `0x0011` | `0x0009` | 13 | ATRAC3+ audio decoding. |
| `sceAudio` | `0x0011` | `0x4001` | 13 | Audio output channels. |
| `sceSasCore` | `0x0011` | `0x4009` | 27 | SAS audio engine (the actual mixer). |
| `scePsmfPlayer` | `0x0000` | `0x0009` | 14 | PSMF video playback. |
| `sceMpeg` | `0x0011` | `0x0009` | 2 | MPEG init/finish. |

### 5.3 Every imported symbol

All **216** imported symbols resolve to named PSP API functions using the
public NID table in `tools/psp_nids.json`. The resolution is unambiguous:
each NID in `.rodata.sceNid` matches exactly one known PSP export NID.

<details>
<summary>Full symbol list (216)</summary>

**sceGe_user (14)** — `sceGeListSync`, `sceGeUnsetCallback`,
`sceGeRestoreContext`, `sceGeListEnQueueHead`, `sceGeEdramGetSize`,
`sceGeSaveContext`, `sceGeContinue`, `sceGeSetCallback`, `sceGeListEnQueue`,
`sceGeDrawSync`, `sceGeEdramSetAddrTranslation`, `sceGeGetCmd`,
`sceGeListUpdateStallAddr`, `sceGeEdramGetAddr`

**sceDisplay (3)** — `sceDisplaySetMode`, `sceDisplaySetFrameBuf`,
`sceDisplayWaitVblankStart`

**sceCtrl (2)** — `sceCtrlSetSamplingMode`, `sceCtrlReadBufferPositive`

**sceSuspendForUser (3)** — `sceKernelPowerTick`,
`sceKernelVolatileMemLock`, `sceKernelVolatileMemUnlock`

**UtilsForUser (6)** — `sceKernelLibcGettimeofday`,
`sceKernelDcacheWritebackAll`, `sceKernelLibcClock`,
`sceKernelDcacheInvalidateRange`, `sceKernelLibcTime`,
`sceKernelDcacheWritebackRange`

**ThreadManForUser (37)** — `sceKernelDelaySysClockThread`,
`sceKernelCreateFpl`, `sceKernelDelayThread`, `sceKernelCreateSema`,
`sceKernelSetEventFlag`, `sceKernelCreateCallback`,
`sceKernelChangeCurrentThreadAttr`, `sceKernelDeleteFpl`,
`sceKernelDeleteEventFlag`, `sceKernelStartThread`,
`sceKernelWaitThreadEnd`, `sceKernelDeleteSema`,
`sceKernelPollEventFlag`, `sceKernelWaitEventFlagCB`,
`sceKernelCheckCallback`, `sceKernelGetSystemTimeLow`,
`sceKernelTerminateDeleteThread`, `sceKernelSignalSema`,
`sceKernelWaitEventFlag`, `sceKernelCreateThread`, `sceKernelWaitSema`,
`sceKernelCreateEventFlag`, `sceKernelPollSema`,
`sceKernelDeleteLwMutex`, `sceKernelTerminateThread`,
`sceKernelTryAllocateFpl`, `sceKernelDelayThreadCB`,
`sceKernelChangeThreadPriority`, `sceKernelResumeThread`,
`sceKernelExitDeleteThread`, `sceKernelClearEventFlag`,
`sceKernelGetSystemTimeWide`, `sceKernelReferThreadStatus`,
`sceKernelSuspendThread`, `sceKernelDeleteThread`,
`sceKernelExitThread`, `sceKernelCreateLwMutex`

**SysMemUserForUser (6)** — `sceKernelPrintf`,
`sceKernelSetCompilerVersion`, `sceKernelAllocPartitionMemory`,
`sceKernelSetCompiledSdkVersion600_602`,
`sceKernelGetBlockHeadAddr`, `sceKernelFreePartitionMemory`

**StdioForUser (3)** — `sceKernelStdin`, `sceKernelStdout`,
`sceKernelStderr`

**ModuleMgrForUser (8)** — `sceKernelUnloadModule`,
`sceKernelStopModule`, `sceKernelGetModuleIdByAddress`,
`sceKernelGetModuleId`, `sceKernelStartModule`,
`sceKernelQueryModuleInfo`,
`sceKernelStopUnloadSelfModuleWithStatus`, `sceKernelLoadModule`

**LoadExecForUser (2)** — `sceKernelExitGame`,
`sceKernelRegisterExitCallback`

**Kernel_Library (8)** — `sceKernelCpuSuspendIntr`, `sceKernelMemset`,
`sceKernelLockLwMutex`, `sceKernelUnlockLwMutex`, `sceKernelMemcpy`,
`sceKernelGetThreadId`, `sceKernelTryLockLwMutex_600`,
`sceKernelCpuResumeIntr`

**IoFileMgrForUser (17)** — `sceIoMkdir`, `sceIoWrite`, `sceIoDevctl`,
`sceIoIoctl`, `sceIoRead`, `sceIoRename`, `sceIoClose`, `sceIoGetstat`,
`sceIoChangeAsyncPriority`, `sceIoDopen`, `sceIoChstat`, `sceIoDread`,
`sceIoDclose`, `sceIoRemove`, `sceIoOpen`, `sceIoRmdir`, `sceIoLseek`

**sceImpose (2)** — `sceImposeGetLanguageMode`, `sceImposeSetLanguageMode`

**scePower (5)** — `scePowerRegisterCallback`,
`scePowerGetPllClockFrequencyInt`, `scePowerGetBusClockFrequencyInt`,
`scePowerSetClockFrequency350`, `scePowerGetCpuClockFrequencyInt`

**sceUsb (4)** — `sceUsbActivate`, `sceUsbStart`, `sceUsbStop`,
`sceUsbDeactivate`

**sceUtility (15)** — `sceUtilityLoadModule`,
`sceUtilityMsgDialogInitStart`, `sceUtilityOskShutdownStart`,
`sceUtilityOskUpdate`, `sceUtilitySavedataInitStart`,
`sceUtilityMsgDialogShutdownStart`, `sceUtilitySavedataGetStatus`,
`sceUtilityMsgDialogUpdate`, `sceUtilitySavedataShutdownStart`,
`sceUtilityMsgDialogGetStatus`, `sceUtilityGetSystemParamInt`,
`sceUtilitySavedataUpdate`, `sceUtilityUnloadModule`,
`sceUtilityOskGetStatus`, `sceUtilityOskInitStart`

**sceUmdUser (6)** — `sceUmdCheckMedium`,
`sceUmdWaitDriveStatWithTimer`, `sceUmdGetDriveStat`,
`sceUmdWaitDriveStat`, `sceUmdRegisterUMDCallBack`, `sceUmdActivate`

**sceRtc (6)** — `sceRtcGetTime_t`, `sceRtcGetCurrentTick`,
`sceRtcTickAddYears`, `sceRtcGetDayOfWeek`,
`sceRtcGetCurrentClockLocalTime`, `sceRtcSetDosTime`

**sceAtrac3plus (13)** — `sceAtracSetData`, `sceAtracReinit`,
`sceAtracSetMOutHalfwayBuffer`, `sceAtracGetStreamDataInfo`,
`sceAtracReleaseAtracID`, `sceAtracDecodeData`, `sceAtracGetAtracID`,
`sceAtracAddStreamData`, `sceAtracSetLoopNum`, `sceAtracGetRemainFrame`,
`sceAtracGetSoundSample`, `sceAtracGetMaxSample`,
`sceAtracGetNextDecodePosition`

**sceAudio (13)** — `sceAudioOutput2Reserve`,
`sceAudioOutput2OutputBlocking`, `sceAudioOutput2Release`,
`sceAudioOutput2GetRestSample`, `sceAudioOutputBlocking`,
`sceAudioOutputPannedBlocking`, `sceAudioChReserve`,
`sceAudioChRelease`, `sceAudioChangeChannelConfig`,
`sceAudioGetChannelRestLength`, `sceAudioChangeChannelVolume`,
`sceAudioSetChannelDataLen`, `sceAudioOutputPanned`

**sceSasCore (27)** — `__sceSasSetADSR`, `__sceSasGetAllEnvelopeHeights`,
`__sceSasRevParam`, `__sceSasGetPauseFlag`, `__sceSasRevType`,
`__sceSasInit`, `__sceSasSetVolume`, `__sceSasCoreWithMix`,
`__sceSasSetSL`, `__sceSasGetEndFlag`, `__sceSasGetEnvelopeHeight`,
`__sceSasSetKeyOn`, `__sceSasSetPause`, `__sceSasSetVoice`,
`__sceSasSetADSRmode`, `__sceSasSetKeyOff`, `__sceSasCore`,
`__sceSasSetPitch`, `__sceSasSetNoise`, `__sceSasGetGrain`,
`__sceSasSetSimpleADSR`, `__sceSasSetGrain`, `__sceSasRevEVOL`,
`__sceSasGetOutputmode`, `__sceSasSetVoicePCM`,
`__sceSasSetOutputmode`, `__sceSasRevVON`

**scePsmfPlayer (14)** — `scePsmfPlayerStop`,
`scePsmfPlayerConfigPlayer`, `scePsmfPlayerCreate`,
`scePsmfPlayerBreak`, `scePsmfPlayerSetTempBuf`,
`scePsmfPlayerSetPsmf`, `scePsmfPlayerGetAudioOutSize`,
`scePsmfPlayerGetVideoData`, `scePsmfPlayerStart`,
`scePsmfPlayerDelete`, `scePsmfPlayerUpdate`,
`scePsmfPlayerGetAudioData`, `scePsmfPlayerReleasePsmf`,
`scePsmfPlayerGetCurrentStatus`

**sceMpeg (2)** — `sceMpegInit`, `sceMpegFinish`

</details>

### 5.4 Independent confirmation with the NID hash

A PSP function's NID is the first four bytes of the SHA-1 hash of its
symbol name, read as a little-endian 32-bit word:

```
nid = le32(sha1(name)[0:4])
```

For example `sha1("sceGeListSync")` starts `03 44 4e b4`, which is the
NID `0x03444EB4` stored in `.rodata.sceNid`. Because the mapping is
computed from the name, it cannot *produce* a resolution — but it can
*confirm* one, independently of the table the resolution came from.

`tools/psp_nid_hash.py --check` resolves every import and then hashes each
resolved name:

| Result | Count | Meaning |
|---|---|---|
| SHA-1 confirmed | **213 / 216** | The resolved name is the original SDK symbol name. |
| Alias | 3 | PPSSPP's display name differs from the original symbol name. |

The three aliases are:

| NID | Resolved name | Notes |
|---|---|---|
| `0xEBD177D6` | `scePowerSetClockFrequency350` | The same function as `scePowerSetClockFrequency`; PPSSPP comments it as "also the same as SetClockFrequency". |
| `0x8F2DF740` | `sceKernelStopUnloadSelfModuleWithStatus` | — |
| `0x35669D4C` | `sceKernelSetCompiledSdkVersion600_602` | — |

Applying the same check to the whole 1,767-entry NID table confirms 1,470
entries. The remaining 297 are either display aliases or synthesised
placeholders (PPSSPP writes entries such as `sceUsbCam_00631D06` for NIDs
it knows but cannot name); none of them affects this module's imports.

### 5.5 What the import list says about the port

The symbol list is the most actionable part of this analysis, because it is
the *complete* list of PSP services the game uses:

- **Rendering is entirely `sceGe_user`.** The game uses the GE's display
  lists (`sceGeListEnQueue`, `sceGeListSync`, `sceGeDrawSync`) and EDRAM
  translation (`sceGeEdramGetAddr`, `sceGeEdramSetAddrTranslation`). There
  is no use of the raw vertex/index APIs, so the engine draws with display
  lists and fixed-function state. This maps onto an OpenGL ES 3.0
  immediate-mode renderer that batches into display lists.
- **Audio is a two-layer stack.** `sceAtrac3plus` decodes ATRAC3+,
  `sceAudio` manages output channels, and `sceSasCore` (27 symbols — the
  largest group) is the software mixer with ADSR envelopes, pitch, noise and
  grain. `sceSasCoreWithMix` is the real entry point. A direct port must
  reproduce the SAS voice model, not just decode audio.
- **Threading is `sceKernel` heavy** — 37 symbols for threads, semaphores,
  event flags, callbacks and FPLs, plus `sceKernelWaitThreadEnd`. The engine
  is heavily threaded; the port needs a working thread/semaphore layer
  before anything else will run correctly.
- **Memory is partition-based**: `sceKernelAllocPartitionMemory` /
  `sceKernelFreePartitionMemory` with `sceKernelGetBlockHeadAddr` for
  allocation headers.
- **Filesystem use is limited to `sceIo*`** (17 symbols) and is entirely
  `disc0:`/`ms0:` style.
- **Video is delegated**: `sceMpegInit`/`sceMpegFinish` plus 14
  `scePsmfPlayer*` calls, with two helper modules loaded at runtime.

---

## 6. Subsystems, from the embedded strings

4,258 printable strings of 5+ characters were extracted
(`tools/psp_strings.py`). The categorised ones below are the ones that
identify a subsystem.

### 6.1 Asset container

```
game:IFRIT_BIN_PSP.BF
```

The engine opens its whole asset set through a single Jade "BIG" file. The
container is documented in `analysis/bigfile_format.md`; it holds 1011
entries (1009 `.bin` payloads plus the name/GUID table).

### 6.2 Configuration and filesystem roots

```
disc0:/PSP_GAME/USRDIR/JADE_PSP.INI
disc0:/PSP_GAME/USRDIR/
disc0:
host0:
game:
```

The engine uses a small path vocabulary — `game:`, `disc0:`, `disc1:`,
`host0:`, `ms0:` — where the prefix selects a virtual filesystem root. On
PSP these map onto the UMD (`disc0:`), the host filesystem (`host0:`) and the
in-memory bigfile (`game:`). The port replaces them with an Android
`AssetManager`-backed virtual filesystem.

`JADE_PSP.INI` is the platform configuration file:

```ini
BigFile  = game:./ifrit_bin_psp.bf
Bin      = on
Region   = america
Sound    = off
Videos   = on
UnlockAll= on
StartMap = 06014C3C
```

`StartMap = 06014C3C` is the initial level identifier.

### 6.3 Video

22 PSMF video files are referenced:

```
game:video/poplogo.pmf          game:video/01_Tales.pmf
game:video/Ifrit_intro.pmf      game:video/02_Tales.pmf
game:video/01_Prince_Mistake.pmf
game:video/02_Lamya_Regeneration.pmf
game:video/03_Talah_Liberation.pmf
game:video/04_Talah_Regeneration.pmf
game:video/05_Interlude1.pmf
game:video/06_Najmah_Liberation.pmf
game:video/07_Najmah_Regeneration.pmf
game:video/08_Interlude2.pmf
game:video/09_AhihudKill1.pmf
game:video/11_Epilogue.pmf
game:video/Credits.pmf
game:video/ubilogo.pmf
```

PSMF playback is delegated to two helper modules loaded at runtime:

```
disc0:/PSP_GAME/USRDIR/psp/module/psmf.prx
disc0:/PSP_GAME/USRDIR/psp/module/libpsmfplayer.prx
```

`libpsmfplayer.prx` is a plain ELF (not `~SCE`-encrypted) but ships **without
a section table**, so its imports cannot be read with the section-based
decoder; it needs segment-based recovery.

### 6.4 Audio — the "DARE" package system

The sound system is called **DARE** (Ubisoft's audio package format):

```
PackageHandleRepository
Dare::SND_PackageManager::StreamingInfosLock
PACKAGE
Couldn't read package header.
Obsolete package file; DARE's version and package's version doesn't match.
Couldn't read package header baos.
Could not load BAO from package.
Could not load streamed package file header.
Could not load streamed package file header baos.
Could not read huge objects package file names.
Could not load huge objects package.
Before LoadPackage:%s
After LoadPackage:%s
```

"BAO" is the DARE audio object container; "huge objects" are large
pre-decoded sounds that are streamed rather than resident. The format is
documented in `analysis/sound_format.md`.

The PSP build uses the *streaming* path (`SND_PackageManager`), while the
retail disc also carries `SND0.AT3` (160,048 bytes of ATRAC3) and the
`USRDIR/sound/bin/PSP/Packages/` tree (645 packages, 166 MB, 4.43 h of
audio).

### 6.5 Flyweight manager

```
../../../Common/inc/FlyweightManager.h
```

The "flyweight" pattern is the engine's shared-object cache: a
reference-counted, shared instance of an object handed out to many owners.
Three separate references exist, so the manager is used in at least three
distinct places in the engine.

### 6.6 Error handling

```
Dare Error: %s\nDo you want this error to be displayed next time?\n
Dare Error: %s\n
Dare Error:%s
An error occurred, please reboot your console...
Initialization Error happened
Transfer error.
```

The "reboot your console" message is a PSP-specific artefact: the PSP OS
could not be restarted from inside a game, so the game had to ask the user to
power-cycle. The Android port replaces this with an activity restart or a
fatal dialog.

### 6.7 Versions

```
34.0.29
3.13.00
```

Two independent version strings. `3.13.00` appears twice (once in `.rodata`,
once in `.data`), so it is a live engine-version field rather than a
compile-time constant; `34.0.29` appears once and is likely a content or
build revision.

---

## 7. Decompiler output

REA's Ghidra bridge decompiles the module with the `ghidra-allegrex`
extension (`Allegrex:LE:32:default`, Ghidra 12.2). The output is idiomatic
C-like pseudocode with correct Allegrex semantics.

For example, the function at `.text:0x11b0` tests a bit-mask argument:

```c
undefined4 FUN__text__000011b0(undefined4 param_1, uint param_2)
{
  if (((param_2 & 0x90000) == 0) ||
      (iVar3 = FUN__text__00000d8c(), *(int *)(iVar3 + 0x18) != 0)) {
    if (((param_2 & 0x40000) != 0) &&
        (iVar3 = FUN__text__00000d8c(), *(int *)(iVar3 + 0x18) == 1))
    {
      ...
      DAT_00461670 = 0;
      *(undefined4 *)(iVar3 + 0x18) = 0;
    }
  }
  ...
}
```

The `0x90000` / `0x40000` masks are engine-level state flags, and
`*(int *)(iVar3 + 0x18)` is a field of a singleton reached through a
getter. The decompiler resolves global data (`DAT_...`), local types and
call targets correctly.

---

## 8. The geometry engine's display lists

The engine does not send its scene to the GE one command at a time. It
builds display lists in memory and hands them to `sceGeListEnQueue`, so
the whole frame is a fixed byte string that can be read out of a memory
dump and decoded word by word. Every word is one command:
`cmd = word >> 24`, `data = word & 0xFFFFFF`. Matrix data is not a
separate payload; it is a run of the matching `*MATRIXDATA` commands.

### 8.1 Which lists run, and in what order

`GAMEPORT_GE_TRACE` records the calls in the order the guest makes them:

| # | Call | What it is |
|---|---|---|
| 1 | `sceGeListEnQueue(0x08C67F00, 0, -1, 0)` | the state list, once at start-up |
| 2 | `sceGeListEnQueue(0x40010A00, 0x40010A00, 0, …)` | a list in the scratch pad |
| 3 | `sceGeListUpdateStallAddr(0x35000000, 0x40010D98)` | releases the scratch list |
| 4 | `sceGeListEnQueue(0x44198000, …)` / `(0x441B8000, …)` | the per-frame lists, alternating |

The state list sets the registers the engine never changes again: it
zeroes commands `0x01`–`0x28` (which includes `ALPHABLENDENABLE`,
`ALPHATESTENABLE` and `ZTESTENABLE`), sets the scissor to the full
480×272 screen through `REGION1`/`REGION2`, and loads eight identity bone
matrices. It does **not** set the world matrix, so the world matrix is
whatever the per-frame list leaves behind.

### 8.2 The stall protocol

A list is enqueued before it is filled in. The engine runs it up to the
stall address it was given and then waits; `sceGeListUpdateStallAddr`
moves the address on and the engine continues. The port therefore keeps
a queue of lists, each with its own program counter and stall address,
instead of running a list to its end at enqueue time.

### 8.3 The per-frame list

`0x041983C0` is representative (the other buffer is byte-identical apart
from the clear vertices' address):

```
D3000101  CLEARMODE 0x0101      clear colour only, keep alpha
1280011C  VERTEXTYPE 0x00011C   through mode, 16-bit position, no texture
10040000  BASE 0x040000         video RAM
011980F0  VADDR 0x001980F0      the 60 clear vertices
0406003C  PRIM  0x06003C        60 rectangles
D3000000  CLEARMODE 0            leave clear mode
3E000000  PROJNUM 0
3F… ×16   PROJDATA              the projection matrix
5C/5D     AMBIENTCOLOR/ALPHA
4A/4B/48/49  TEXOFFSET/TEXSCALE
23000000  ZTESTENABLE 0
55/58/56/57  MATERIALAMBIENT/ALPHA/DIFFUSE/SPECULAR
3C000000  VIEWNUM 0
3D… ×12   VIEWDATA              the view matrix
C6/C7     TEXFILTER/TEXWRAP
10080000  BASE 0x080000         user RAM
0AC693F0  CALL 0x08C693F0       a sub-list that sets up the texture
C5/B0/B1/C4  CLUTFORMAT/CLUTADDR/CLUTADDRUPPER/LOADCLUT
DBFF0001  ALPHATEST 0xFF0001
12000182  VERTEXTYPE 0x000182   16-bit texcoord, float32 position
10000000  BASE 0                scratch pad
01001E68  VADDR 0x001E68        the scene strip
04040040  PRIM  0x040040        a 64-vertex triangle strip
0F000000  FINISH
0C000000  END
```

The sub-list at `0x08C693F0` is seven commands long and only sets up the
texture: `TEXADDR0 0xC68BF0`, `TEXBUFWIDTH0 0x080040`,
`TEXSIZE0 0x000606`, `TEXFLUSH`, `TEXMODE 1`, `TEXFORMAT 4` (CLUT4),
`RET`.

### 8.4 Matrices

The world, view and texture matrices are **four columns of three
numbers**: the first three columns are the rotation, the fourth is the
translation, and the fourth row is implicitly `(0, 0, 0, 1)`. The
projection matrix is four columns of **four** numbers. The engine emits
an orthographic projection and leaves the whole fourth row at zero, so
the coordinates that come out of it are already normalised and there is
no perspective divide. The port treats a zero `w` as `w = 1`.

The emitter is `0x08B0F5FC`–`0x08B0F740`. It maps a matrix index through
`a0 = 2 * (t0 ^ (2 if t0 is even else 0))` to the command pairs
`0x3A/0x3B` world, `0x3C/0x3D` view, `0x3E/0x3F` projection and
`0x40/0x41` texture. The projection sends 16 consecutive source floats;
the other three send 12, taking source floats
`0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14` (every fourth is dropped).

### 8.5 The scene strip

The strip's vertices live in the scratch pad at `0x00001E68`, and the
vertex type `0x000182` decodes to 16-bit texture coordinates followed by
a float32 position, 16 bytes per vertex. The four vertices that the game
actually writes are

| vertex | position | uv |
|---|---|---|
| 0 | `(-0.26, 0.26, -0.01)` | `(0, 0)` |
| 1 | `(-0.26, -0.26, -0.01)` | `(0, 0.5)` |
| 2 | `(0.26, 0.26, -0.01)` | `(0.5, 0)` |
| 3 | `(0.26, -0.26, -0.01)` | `(0.5, 0.5)` |

a 0.52 × 0.52 quad in the z = -0.01 plane. The list asks for **64**
vertices, so the other 60 are read from whatever the scratch pad holds
at the time; that region is reused as a text buffer, so the vertices are
garbage. `GAMEPORT_WATCH` over `0x1E68`–`0x2268` shows the game writing
only those four vertices, once, at start-up; the remaining writes in
that range come from a string formatter.

With the projection above, `x = 0.4167 * ndc + 0.8375` and
`y = 0.7353 * ndc - 0.7132`, and the viewport maps that to
`screen_x = 240 * x + 240`, `screen_y = -136 * y + 136`, which puts the
quad at (415, 207)–(467, 259) on the 480×272 screen.

### 8.6 What the first frame looks like

The frame is the clear rectangles (opaque black) followed by the strip.
The strip's colour is the material ambient colour modulated by the
texture, and the texture's CLUT at `0x041E4000` starts at
`0x00001A22` (alpha 0) and `0x0D001F2A` (alpha 0x0D), so most of it is
transparent under the frame's blend mode (`src = SRCALPHA`,
`dst = INVSRCALPHA`, `ADD`). The visible result is a single textured quad
in the bottom right corner of an otherwise black screen.

---

## 9. Port mapping

| PSP subsystem | PSP implementation | Android implementation |
|---|---|---|
| Asset access | `game:` → `IFRIT_BIN_PSP.BF` bigfile | `AssetManager` + a BIG-file reader (`tools/extract_bigfile.py` gives the format) |
| Path roots | `disc0:`, `host0:`, `ms0:` | A virtual-filesystem layer mapping the roots onto Android paths |
| Audio decode | ATRAC3+ via `sceAtrac3plus` | Decode with ffmpeg to PCM/Opus (`tools/extract_sound.py`) and play through `AudioTrack` / ExoPlayer |
| Audio mixing | `sceSasCore` voice model (27 symbols) | A software mixer reproducing the SAS ADSR/pitch/noise model |
| Video | PSMF via `scePsmfPlayer` + `psmf.prx` | Decode the PMF frames with a software H.264/MPEG decoder; the PSP's PSMF path is outside REA's verified lane |
| Graphics | `sceGe_user` fixed-function pipeline | A software geometry engine (`app/src/main/cpp/psp/ge.cpp`) that rasterises the display lists into the emulated video RAM; the app uploads that framebuffer as a texture |
| Input | `sceCtrl` dual-analog | Android `Input`/`MotionEvent` with gamepad support |
| Threads | `ThreadManForUser` (37 symbols) | `pthread` / `std::thread` + semaphores, event flags, callbacks |
| Memory | `SysMemUserForUser` partition memory | `malloc` / Android heap |
| Files | `StdioForUser`, `IoFileMgrForUser` | `AAssetManager`, `fopen` |
| Modules | `ModuleMgrForUser`, `LoadExecForUser` | Static linking into the APK |
| Clock | `sceRtc`, `UtilsForUser` | `clock_gettime` |
| Config | `JADE_PSP.INI` | A bundled config file / `SharedPreferences` |
| Save thumbnails | `game:images/savethumb_*`, `game:images/pic1.png` | App-private storage |

---

## 10. How to reproduce

```bash
# 1. Extract the ISO
7z x PSP_GAME.iso -o work/iso

# 2. Decrypt the EBOOT
tools/decrypt_eboot.sh work/iso/PSP_GAME/SYSDIR/EBOOT.BIN work/derived/ifrit.dec.elf

# 3. Build the ET_EXEC analysis copy
python3 tools/make_et_exec.py \
    work/derived/ifrit.dec.elf work/derived/ifrit.et_exec.elf

# 4. Static inventory
python3 tools/psp_module_inventory.py work/derived/ifrit.dec.elf
python3 tools/psp_imports.py        work/derived/ifrit.dec.elf
python3 tools/psp_strings.py        work/derived/ifrit.dec.elf

# 5. Decompiler-backed analysis (needs the x64 lane, see docs/REA_X64_LANE.md)
tools/rea_x64.sh analyze   work/derived/ifrit.et_exec.elf --json > analysis/evidence/ifrit_overview.json
tools/rea_x64.sh search    work/derived/ifrit.et_exec.elf --pattern "IFRIT" --kind strings --json
tools/rea_x64.sh decompile work/derived/ifrit.et_exec.elf --procedure ".text:0x11b0" --json
```

---

## 11. Limitations

- This is a **static** analysis of a relocatable module. The relocation
  destinations are not applied, so cross-references into imported PSP
  libraries resolve only to the stub groups.
- REA's PSP profile covers ELF32 `ET_EXEC` only; PRX relocations, PBP/ISO
  containers and live overlays are outside the verified lane.
- `ghidra-allegrex` does not model VFPU prefix effects completely in
  decompiled output. Vector behaviour must be verified independently.
- Procedure names are Ghidra-generated (`FUN__text__...`); the retail
  module is stripped and carries no symbol table.
- The engine's C++ class hierarchy is inferred from RTTI strings such as
  `ENG::CDareInterface::EventPackageList` and
  `ENG::VID::PSMF::pParam->bufAddr`, not from a recovered type graph.
- The `.lib.stub` attribute words (for example `0x40010011`) are recorded
  but not decoded; they are per-library module attributes whose meaning is
  not needed for the port.
