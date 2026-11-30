# Running REA's PSP Allegrex lane on an ARM64 host

REA's Ghidra provider has a verified PSP/Allegrex profile, but it is gated to a
**Linux x64 host**:

```js
// rea-agents/dist/ghidra/GhidraPspProfile.js
export const isGhidraPspTarget = (target) => target.kind === "executable" &&
    target.format === "elf" && target.architecture === "mips" &&
    target.mips !== undefined && (target.mips.flags & 0x00ff0000) === 0x00a20000;
```

The profile additionally requires:

* ELF32, little endian,
* `e_type == ET_EXEC` (retail modules are `ET_SCE`, so
  `tools/make_et_exec.py` rewrites a copy),
* `e_flags == 0x10a23001` (noreorder, gs464, eabi32, mips2) - the PSPSDK
  declaration used by the game,
* a 24-byte MIPS ABI flags record declaring MIPS-II, 32-bit GPRs, single
  precision hard float, no ASEs, `flags1 = 1`,
* the caller-installed `ghidra-allegrex` Ghidra extension, which provides the
  `PspElfLoader` and the `Allegrex:LE:32:default` language.

## What was set up on this host

| piece | where | why |
| --- | --- | --- |
| Node 22 x64 | `/opt/node-x64` | REA itself must run as an x64 process, otherwise the profile is rejected before it starts |
| x86_64 JDK 25 | `/usr/lib/jvm/java-25-openjdk-amd64` | REA compares the probe JDK's `os.arch` with the decompiler's architecture |
| qemu-user | `/usr/bin/qemu-x86_64` | runs the x64 Node/JDK on this ARM64 host |
| Ghidra 12.2 | `/opt/ghidra` | the provider's supported version |
| `ghidra-allegrex` | `/opt/ghidra/Ghidra/Extensions/ghidra-allegrex` | the caller-installed extension REA requires (upstream: `kotcrab/ghidra-allegrex`, release `v21.6`) |
| dispatching JDK wrapper | `/opt/ghidra-x64-java/bin/java` | probe runs under x64 emulation, the Ghidra analysis JVM runs natively (see below) |
| decompiler wrapper | `/opt/ghidra/Ghidra/Features/Decompiler/os/linux_arm_64/decompile` | launches the x86_64 decompiler through qemu-user |

### Why two JVMs

qemu-user cannot `execve` another x86_64 binary: the child's exec reaches the
kernel, which tries to run x86_64 code on ARM64 and kills it with SIGILL
(exit code 132). That breaks the Ghidra analysis JVM, which has to spawn
Ghidra's native x86_64 decompiler.

The fix is to let the **analysis** JVM run natively on ARM64. Ghidra then
resolves the decompiler through `os/linux_arm_64/decompile`, which is a
qemu-user wrapper around the real x86_64 binary, and the decompiler starts
normally. REA's **probe** still has to see an x86_64 JDK, because it compares
`os.arch` with the x86_64 decompiler it found in the installation. The wrapper
at `/opt/ghidra-x64-java/bin/java` dispatches on its arguments:

* `-XshowSettings:properties -version` (REA's probe) -> x86_64 JDK under qemu,
* everything else (LaunchSupport, the analysis JVM) -> native ARM64 JDK.

### Probe deadline

REA probes the JDK with a fixed 5 second deadline
(`DEFAULT_PROBE_TIMEOUT_MS` in the CLI runtime bundle). An emulated JVM start
regularly exceeds that, and REA then reports the provider as
`runtime_unavailable`. `tools/patch_rea_probe_timeout.sh` widens the deadline
to 60 seconds; it changes no analysis behaviour.

## Usage

```sh
tools/rea_x64.sh analyze work/derived/ifrit.et_exec.elf --json
```

`tools/rea_x64.sh` sets `JAVA_HOME`, the JVM options and the Ghidra startup
timeout, then runs REA under `qemu-x86_64`.

## Reproducing the setup from scratch

```sh
# x64 Node
curl -sSLO https://nodejs.org/dist/v22.23.5/node-v22.23.5-linux-x64.tar.xz
tar xJf node-v22.23.5-linux-x64.tar.xz -C /opt/node-x64 --strip-components=1

# x64 JDK and qemu-user
apt-get install -y openjdk-25-jdk-headless:amd64 qemu-user libc6:amd64 libstdc++6:amd64

# the Allegrex extension
git clone https://github.com/kotcrab/ghidra-allegrex.git
GHIDRA_INSTALL_DIR=/opt/ghidra ./gradlew buildExtension
unzip -q dist/*.zip -d /tmp && cp -r /tmp/ghidra-allegrex /opt/ghidra/Ghidra/Extensions/
```
