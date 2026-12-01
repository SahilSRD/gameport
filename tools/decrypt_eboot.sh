#!/usr/bin/env bash
# Decrypt a retail PSP executable into a plain ELF.
#
# Two container formats are handled:
#
#   ~PSP  A "type 9" module: a 0x150 byte ~PSP header followed by a
#         Kirk-encrypted ELF payload. The game's EBOOT.BIN and the
#         updater's EBOOT.BIN use this.
#
#   ~SCE  A signed-module wrapper: a 4 byte magic, a 4 byte header
#         size, then the header itself, then an ordinary ~PSP module.
#         The game's USRDIR/psp/module/psmf.prx uses this.
#
# The decryption itself is the PSP's Kirk engine, implemented upstream by
# PPSSPP (Core/ELF/PrxDecrypter.cpp and ext/libkirk).
#
# This script does not vendor that GPL source. It fetches the upstream files
# at a pinned commit into the (git-ignored) work directory, builds a small
# standalone driver, and decrypts the requested file.
#
# Usage:
#   tools/decrypt_eboot.sh <input.EBOOT.BIN> <output.elf>
#
# Optional third argument: a PSP fuse id (only needed for modules that were
# flashed onto a real console, not for retail ISO executables).
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORK_DIR="${GAMEPORT_WORK_DIR:-$REPO_ROOT/work}"
BUILD_DIR="$WORK_DIR/psp-decryptor"
PPSSPP_REPO="hrydgard/ppsspp"
PPSSPP_REF="${PPSSPP_REF:-master}"

if [ "$#" -lt 2 ]; then
  echo "usage: $0 <input.EBOOT.BIN> <output.elf> [fuse-id]" >&2
  exit 2
fi

INPUT="$1"
OUTPUT="$2"
FUSE="${3:-}"

mkdir -p "$BUILD_DIR"

# Pick a C and a C++ compiler. Prefer the environment, then gcc/g++, then
# clang/clang++, so the script works on hosts that ship only one of them.
find_compiler() { # find_compiler <env-var> <candidates...>
  local var="$1"; shift
  local from_env="${!var:-}"
  if [ -n "$from_env" ] && command -v "$from_env" >/dev/null 2>&1; then
    echo "$from_env"; return 0
  fi
  local candidate
  for candidate in "$@"; do
    if command -v "$candidate" >/dev/null 2>&1; then
      echo "$candidate"; return 0
    fi
  done
  return 1
}

CC="$(find_compiler CC gcc cc clang clang-21 || true)"
CXX="$(find_compiler CXX g++ c++ clang++ clang++-21 || true)"
if [ -z "$CC" ] || [ -z "$CXX" ]; then
  echo "$0: no C/C++ compiler found (tried \$CC/\$CXX, gcc, g++, cc, c++, clang, clang++)" >&2
  exit 1
fi
echo "==> using C compiler:   $CC"
echo "==> using C++ compiler: $CXX"

if [ ! -x "$BUILD_DIR/pspdecrypt" ]; then
  echo "==> building the PSP PRX decryptor (upstream PPSSPP @$PPSSPP_REF)"
  mkdir -p "$BUILD_DIR/src/ext/libkirk" "$BUILD_DIR/src/Core/ELF" "$BUILD_DIR/src/Common"

  fetch() { # fetch <repo-path> <destination>
    curl -sSL --retry 3 -o "$2" \
      "https://raw.githubusercontent.com/$PPSSPP_REPO/$PPSSPP_REF/$1"
  }

  for f in kirk_engine.c kirk_engine.h amctrl.c amctrl.h SHA1.c SHA1.h AES.c AES.h bn.c bn.h ec.c ec.h kirk_common.h; do
    fetch "ext/libkirk/$f" "$BUILD_DIR/src/ext/libkirk/$f"
  done
  fetch "Core/ELF/PrxDecrypter.cpp" "$BUILD_DIR/src/Core/ELF/PrxDecrypter.cpp"
  fetch "Core/ELF/PrxDecrypter.h" "$BUILD_DIR/src/Core/ELF/PrxDecrypter.h"
  fetch "Common/CommonTypes.h" "$BUILD_DIR/src/Common/CommonTypes.h"
  fetch "Common/Swap.h" "$BUILD_DIR/src/Common/Swap.h"

  # Small shims for the two PPSSPP headers that pull in the whole engine.
  cat > "$BUILD_DIR/src/Common/Log.h" <<'EOF'
#pragma once
#include <cstdio>
namespace Log {
enum class Level { Debug, Info, Warn, Error, Loader, LoaderBase };
static constexpr Level Loader = Level::Loader;
static constexpr Level LoaderBase = Level::LoaderBase;
}
#define DEBUG_LOG(level, ...) do { std::fprintf(stderr, "[DEBUG] "); std::fprintf(stderr, __VA_ARGS__); std::fprintf(stderr, "\n"); } while (0)
#define INFO_LOG(level, ...)  do { std::fprintf(stderr, "[INFO] ");  std::fprintf(stderr, __VA_ARGS__); std::fprintf(stderr, "\n"); } while (0)
#define WARN_LOG(level, ...)  do { std::fprintf(stderr, "[WARN] ");  std::fprintf(stderr, __VA_ARGS__); std::fprintf(stderr, "\n"); } while (0)
#define ERROR_LOG(level, ...) do { std::fprintf(stderr, "[ERROR] "); std::fprintf(stderr, __VA_ARGS__); std::fprintf(stderr, "\n"); } while (0)
EOF

  cat > "$BUILD_DIR/src/Common/Common.h" <<'EOF'
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include "Common/CommonTypes.h"
#include "Common/Swap.h"
EOF

  cat > "$BUILD_DIR/src/main.cpp" <<'EOF'
#include <cstdio>
#include <vector>
#include "Core/ELF/PrxDecrypter.h"
int main(int argc, char **argv) {
  if (argc < 3) { std::fprintf(stderr, "usage: %s <in> <out> [fuse]\n", argv[0]); return 2; }
  std::FILE *in = std::fopen(argv[1], "rb");
  if (!in) { std::perror(argv[1]); return 1; }
  std::fseek(in, 0, SEEK_END); long size = std::ftell(in); std::fseek(in, 0, SEEK_SET);
  std::vector<u8> input((size_t)size);
  if (size <= 0 || std::fread(input.data(), 1, input.size(), in) != input.size()) { std::fclose(in); return 1; }
  std::fclose(in);
  const PSP_Header *header = (const PSP_Header *)input.data();
  std::fprintf(stderr, "~PSP header: modname=\"%.28s\" devkit=%08x decrypt_mode=%u elf_size=%u psp_size=%u tag=%08x\n",
    header->modname, (unsigned)header->devkitversion, (unsigned)header->decrypt_mode,
    (unsigned)header->elf_size, (unsigned)header->psp_size, (unsigned)header->tag);
  u32 fuseId[2] = {0, 0}; const u32 *fuseIdPtr = nullptr;
  if (argc >= 4) { if (!pspParseFuseId(argv[3], fuseId)) { std::fprintf(stderr, "bad fuse id\n"); return 1; } fuseIdPtr = fuseId; }
  std::vector<u8> output(input.size());
  int decrypted = pspDecryptPRX(input.data(), output.data(), (u32)input.size(), nullptr, fuseIdPtr);
  if (decrypted < 0) { std::fprintf(stderr, "decryption failed\n"); return 1; }
  std::fprintf(stderr, "decrypted %d bytes\n", decrypted);
  std::FILE *out = std::fopen(argv[2], "wb");
  if (!out) { std::perror(argv[2]); return 1; }
  std::fwrite(output.data(), 1, (size_t)decrypted, out);
  std::fclose(out);
  return 0;
}
EOF

  ( cd "$BUILD_DIR/src" \
    && "$CXX" -O2 -std=c++17 -I. -c Core/ELF/PrxDecrypter.cpp -o PrxDecrypter.o \
    && for f in ext/libkirk/*.c; do
         "$CC" -O2 -c "$f" -o "${f%.c}.o" -I. -Iext/libkirk
       done \
    && "$CXX" -O2 -std=c++17 -I. -c main.cpp -o main.o \
    && "$CXX" -O2 -o "$BUILD_DIR/pspdecrypt" main.o PrxDecrypter.o ext/libkirk/*.o )
fi

mkdir -p "$(dirname "$OUTPUT")"

# A "~SCE" file wraps an ordinary ~PSP module behind a small header:
#
#   0x00  "~SCE"
#   0x04  u32 header size (the payload starts at this offset)
#   0x08  ...
#   0x40  the ~PSP header, in the retail case
#
# Strip the wrapper first; the Kirk decryptor only understands ~PSP.
PAYLOAD="$INPUT"
if [ "$(head -c 4 "$INPUT")" = "~SCE" ]; then
  HEADER_SIZE="$(
    od -An -tu4 -N4 -j4 --endian=little "$INPUT" | tr -d '[:space:]'
  )"
  if [ -z "$HEADER_SIZE" ] || [ "$HEADER_SIZE" -lt 8 ]; then
    echo "$0: $INPUT: bad ~SCE header size" >&2
    exit 1
  fi
  FILE_SIZE="$(wc -c < "$INPUT")"
  if [ "$HEADER_SIZE" -ge "$FILE_SIZE" ]; then
    echo "$0: $INPUT: ~SCE header size $HEADER_SIZE exceeds the file size" >&2
    exit 1
  fi
  echo "==> ~SCE wrapper: stripping $HEADER_SIZE header bytes"
  PAYLOAD="$BUILD_DIR/$(basename "$INPUT").payload"
  tail -c "+$((HEADER_SIZE + 1))" "$INPUT" > "$PAYLOAD"
  if [ "$(head -c 4 "$PAYLOAD")" != "~PSP" ]; then
    echo "$0: $INPUT: expected a ~PSP module at offset $HEADER_SIZE, found '$(head -c 4 "$PAYLOAD" | tr -d '\0')'" >&2
    exit 1
  fi
fi

if [ -n "$FUSE" ]; then
  "$BUILD_DIR/pspdecrypt" "$PAYLOAD" "$OUTPUT" "$FUSE"
else
  "$BUILD_DIR/pspdecrypt" "$PAYLOAD" "$OUTPUT"
fi

# A module whose ~PSP header has the compression flag set (comp_attribute
# bit 0) decrypts to a gzip stream rather than to the ELF itself. The
# game's psmf.prx is one of those.
if [ "$(head -c 2 "$OUTPUT" | od -An -tx1 | tr -d ' \n')" = "1f8b" ]; then
  echo "==> payload is gzip-compressed, decompressing"
  if command -v gzip >/dev/null 2>&1; then
    gzip -dc "$OUTPUT" > "$OUTPUT.tmp" && mv "$OUTPUT.tmp" "$OUTPUT"
  else
    python3 - "$OUTPUT" <<'PY'
import gzip, shutil, sys
path = sys.argv[1]
with gzip.open(path, "rb") as source, open(path + ".tmp", "wb") as target:
    shutil.copyfileobj(source, target)
PY
    mv "$OUTPUT.tmp" "$OUTPUT"
  fi
fi

echo "==> wrote $OUTPUT"
