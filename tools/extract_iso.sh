#!/usr/bin/env bash
# Unpack a PSP UMD (ISO) into the working tree.
#
# The retail disc image is a plain ISO 9660 filesystem; no special tooling is
# required beyond a general archive extractor. This wrapper just picks one
# that is installed, keeps the output inside the git-ignored work directory,
# and prints the resulting layout.
#
# Usage:
#   tools/extract_iso.sh <image.iso> [output-dir]
#
# With no output directory the image is unpacked into "work/iso".
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

if [ "$#" -lt 1 ]; then
  echo "usage: $0 <image.iso> [output-dir]" >&2
  exit 2
fi

IMAGE="$1"
OUT_DIR="${2:-$REPO_ROOT/work/iso}"

if [ ! -f "$IMAGE" ]; then
  echo "$0: no such file: $IMAGE" >&2
  exit 1
fi

case "$IMAGE" in
  *.iso|*.ISO|*.bin|*.BIN|*.img|*.IMG) ;;
  *) echo "$0: warning: '$IMAGE' has an unusual extension" >&2 ;;
esac

# Pick an extractor: prefer 7-Zip, fall back to bsdtar.
EXTRACTOR=""
for candidate in 7z 7za 7zz; do
  if command -v "$candidate" >/dev/null 2>&1; then
    EXTRACTOR="$candidate"
    break
  fi
done

if [ -z "$EXTRACTOR" ] && command -v bsdtar >/dev/null 2>&1; then
  EXTRACTOR="bsdtar"
fi

if [ -z "$EXTRACTOR" ]; then
  echo "$0: no extractor found (need 7z, 7za, 7zz or bsdtar)" >&2
  exit 1
fi

mkdir -p "$OUT_DIR"

echo "extracting $IMAGE"
echo "      -> $OUT_DIR"
echo "using $EXTRACTOR"

if [ "$EXTRACTOR" = "bsdtar" ]; then
  "$EXTRACTOR" -xf "$IMAGE" -C "$OUT_DIR"
else
  "$EXTRACTOR" x -y -o"$OUT_DIR" "$IMAGE" >/dev/null
fi

echo
echo "disc layout:"
find "$OUT_DIR" -maxdepth 2 -mindepth 1 -type d | sort | while read -r dir; do
  printf '  %s\n' "${dir#"$OUT_DIR"/}"
done

# Sanity-check the two directories a PSP UMD always has.
for required in SYSDIR USRDIR; do
  if [ ! -d "$OUT_DIR/PSP_GAME/$required" ]; then
    if [ -d "$OUT_DIR/$required" ]; then
      continue
    fi
    echo "$0: warning: PSP_GAME/$required not found - is this a PSP UMD?" >&2
  fi
done

echo
echo "done."
echo
echo "next:"
echo "  tools/decrypt_eboot.sh $OUT_DIR/PSP_GAME/SYSDIR/EBOOT.BIN work/derived/ifrit.dec.elf"
echo "  python3 tools/extract_bigfile.py $OUT_DIR/PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF -o work/big --extract"
