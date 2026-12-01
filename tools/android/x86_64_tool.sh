#!/bin/sh
# Run an x86_64 Android build-tools binary on an ARM64 Linux host.
#
# Google's Android build-tools (aapt2, zipalign, ...) are published as x86-64
# ELF binaries only. On an ARM64 host they fail with "Exec format error", and
# AGP reports it as an obscure "AAPT2 ... Daemon #0: Daemon startup failed".
#
# qemu-user can execute an x86_64 ELF directly, so wrapping the binary in a
# shell script (interpreted by the native kernel) and running it under
# qemu-x86_64 works.
#
# Usage: tools/android/x86_64_tool.sh /opt/android-sdk/build-tools/34.0.0/aapt2 ARGS...
set -eu

QEMU="${QEMU:-/usr/bin/qemu-x86_64}"

if [ "$#" -lt 1 ]; then
  echo "usage: $0 <x86_64-binary> [args...]" >&2
  exit 2
fi

exec "$QEMU" "$@"
