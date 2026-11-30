#!/usr/bin/env bash
# Run REA on this ARM64 host through x86_64 emulation.
#
# REA's PSP Allegrex Ghidra profile is only verified on a Linux x64 host:
# it checks the architecture of the host, of the configured JDK and of
# Ghidra's native decompiler before it admits a PSP target. This machine is
# linux/arm64, so REA itself is executed under qemu-x86_64, the JDK is the
# x86_64 one, and Ghidra's x86_64 decompiler is spawned from the emulated JVM.
#
# Environment set up here:
#   * JAVA_HOME               -> /opt/ghidra-x64-java (qemu-wrapped x86_64 JDK 25)
#   * JAVA_TOOL_OPTIONS       -> keeps the emulated JVM small and fast and
#                                switches process creation to plain fork/exec
#                                (the JDK's posix_spawn helper is x86_64 code
#                                that cannot be spawned from an emulated JVM)
#   * REA_GHIDRA_STARTUP_TIMEOUT_MS -> headroom for the emulated Ghidra start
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
export JAVA_TOOL_OPTIONS="${JAVA_TOOL_OPTIONS:--XX:TieredStopAtLevel=1 -XX:+UseSerialGC -Xshare:auto -Xms16m -Djdk.lang.Process.launchMechanism=FORK}"
export REA_GHIDRA_STARTUP_TIMEOUT_MS="${REA_GHIDRA_STARTUP_TIMEOUT_MS:-600000}"

if [ ! -x "$NODE_X64" ]; then
  echo "missing $NODE_X64 (see docs/REA_X64_LANE.md)" >&2
  exit 1
fi

exec "$QEMU" "$NODE_X64" "$REA" "$@"
