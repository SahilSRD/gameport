#!/usr/bin/env bash
# Run REA's Ghidra-backed analysis on this ARM64 host.
#
# REA's PSP Allegrex Ghidra profile is only verified on a Linux x64 host:
# it checks the architecture of the host, of the configured JDK and of
# Ghidra's native decompiler before it admits a PSP target. This machine is
# linux/arm64, so REA itself is executed under qemu-x86_64.
#
# Two JVMs are involved (see docs/REA_X64_LANE.md):
#
#   * REA's *probe* (java -XshowSettings:properties -version) has to report
#     os.arch=amd64, because REA compares it with the x86_64 decompiler it
#     found in the installation. The x86_64 JDK is used for that, run under
#     qemu-user.
#
#   * The Ghidra *analysis* JVM has to run natively on ARM64. qemu-user cannot
#     exec another x86_64 binary (the child's execve reaches the kernel and
#     dies with SIGILL), and Ghidra's native decompiler is an x86_64 ELF. With
#     a native ARM64 JVM, Ghidra resolves the decompiler through
#     Ghidra/Features/Decompiler/os/linux_arm_64/decompile, which is a
#     qemu-user wrapper around the real x86_64 decompiler.
#
# Both JDKs are reached through the same dispatching wrapper, which is
# installed as the x86_64 JDK's bin/java and selected by the probe's
# arguments. REA resolves the analysis JVM through the java.home that its
# own probe reported, which is the real x86_64 JDK directory.
#
# Environment set up here:
#   * JAVA_HOME               -> /opt/ghidra-x64-java (the dispatching wrapper)
#   * REA_GHIDRA_STARTUP_TIMEOUT_MS -> headroom for the Ghidra start
#
# Usage:
#   tools/rea_x64.sh analyze <file> [extra rea args...]
#   tools/rea_x64.sh open <file> ...
#   tools/rea_x64.sh <any rea subcommand> [args...]
set -euo pipefail

NODE_X64="${NODE_X64:-/opt/node-x64/bin/node}"
QEMU="${QEMU:-/usr/bin/qemu-x86_64}"
REA="${REA:-/usr/local/bin/rea}"

export JAVA_HOME="${JAVA_HOME:-/opt/ghidra-x64-java}"
export REA_GHIDRA_STARTUP_TIMEOUT_MS="${REA_GHIDRA_STARTUP_TIMEOUT_MS:-600000}"

if [ ! -x "$NODE_X64" ]; then
  echo "missing $NODE_X64 (see docs/REA_X64_LANE.md)" >&2
  exit 1
fi

exec "$QEMU" "$NODE_X64" "$REA" "$@"
