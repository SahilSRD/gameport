#!/usr/bin/env bash
# Raise REA's hardcoded Java-probe deadline so the emulated x86_64 JVM can start.
#
# Why: REA's Ghidra provider probes the configured JAVA_HOME with a fixed
# 5 second deadline (DEFAULT_PROBE_TIMEOUT_MS in the CLI runtime bundle).
# On this ARM64 host the verified PSP Allegrex lane only runs when REA itself
# executes under x86_64 emulation (qemu-x86_64), so the probe launches an
# emulated JDK. An emulated JVM start plus shutdown regularly exceeds 5
# seconds and REA then reports the provider as "runtime_unavailable" even
# though the JVM is healthy.
#
# The patch only widens a deadline; it does not change any analysis result.
#
# Usage: tools/patch_rea_probe_timeout.sh [REA_PACKAGE_DIR]
set -euo pipefail

PKG="${1:-/usr/local/lib/node_modules/rea-agents}"
FILES=("$PKG"/dist/cli-runtime/KunaAdmission-*.js "$PKG"/dist/mcp/KunaAdmission-*.js)

changed=0
for file in "${FILES[@]}"; do
  [ -f "$file" ] || continue
  if grep -q "DEFAULT_PROBE_TIMEOUT_MS = 5e3" "$file"; then
    sed -i 's/DEFAULT_PROBE_TIMEOUT_MS = 5e3/DEFAULT_PROBE_TIMEOUT_MS = 6e4/' "$file"
    echo "patched: $file"
    changed=1
  fi
done

if [ "$changed" -eq 0 ]; then
  echo "no probe-timeout constant to patch (already patched or package layout changed)" >&2
  exit 0
fi
