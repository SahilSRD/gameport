#!/bin/sh
# Native ARM64 stand-in for the Android NDK's x86_64 clang driver.
#
# Why this exists
# ---------------
# The Android NDK ships only x86_64 host tools
# (toolchains/llvm/prebuilt/linux-x86_64/bin/clang). On an ARM64 Linux host
# those binaries cannot run natively, and running them under qemu-x86_64 does
# not work either: clang re-executes its own x86_64 frontend ("clang -cc1")
# as a child process, and qemu-user cannot exec an x86_64 ELF from inside an
# emulated process (the child's execve reaches the kernel and dies with
# SIGILL).
#
# The NDK is, however, architecture-neutral in everything that matters for
# producing Android binaries:
#
#   * sysroot/          headers and import libraries for every Android ABI
#   * lib/clang/17/     the Android clang runtime (compiler-rt builtins,
#                       libunwind) and the builtin headers
#
# so an ARM64 clang can target Android by pointing at those directories.
#
# This wrapper therefore invokes the host's ARM64 clang with:
#
#   --target=aarch64-none-linux-android<API>   Android ABI triple
#   --sysroot=<NDK>/sysroot                    Android headers + import libs
#   -resource-dir=<NDK>/lib/clang/17           Android clang runtime
#   -rtlib=compiler-rt -unwindlib=libunwind    Android uses compiler-rt
#                                               builtins plus the NDK's
#                                               libunwind, not libgcc
#   -fuse-ld=<host ld.lld>                     the NDK's ld.lld is x86_64
#
# The NDK's own clang driver carries an Android-specific patch that selects
# the C++ runtime and links it automatically. The upstream driver does not, so
# this wrapper reproduces that behaviour:
#
#   * "-static-libstdc++" (what the NDK toolchain file passes for
#     ANDROID_STL=c++_static) is translated into the NDK's libc++_static.a
#     and libc++abi.a plus the NDK's libunwind.a;
#   * "-nostdlib++" (ANDROID_STL=none) is passed through unchanged.
#
# The API level is taken from the first --target=...android<N> argument the
# caller passes; when the caller does not pass one, ANDROID_API_LEVEL or
# ANDROID_PLATFORM_API_LEVEL is used, defaulting to 21.
#
# Installation (ARM64 Linux host only; see docs/ANDROID_BUILD.md):
#
#   NDK=/opt/android-sdk/ndk/26.3.11579264
#   cp tools/android/ndk-arm64-clang.sh \
#      "$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang"
#   cp tools/android/ndk-arm64-clang.sh \
#      "$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang++"
#   chmod +x "$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang"*
#
set -eu

NDK_ROOT="${NDK_ROOT:-/opt/android-sdk/ndk/26.3.11579264}"
TOOLCHAIN="${TOOLCHAIN:-$NDK_ROOT/toolchains/llvm/prebuilt/linux-x86_64}"
HOST_CLANG="${HOST_CLANG:-/usr/lib/llvm-21/bin/clang}"
HOST_LLD="${HOST_LLD:-/usr/lib/llvm-21/bin/ld.lld}"

api=""
target=""
static_libstdcxx=0
link_only=0

for arg in "$@"; do
  case "$arg" in
    --target=*)
      target="$arg"
      case "$arg" in
        *android[0-9]*) api="${arg##*android}" ;;
      esac
      ;;
    -static-libstdc++) static_libstdcxx=1 ;;
    -c|-S|-E|-M|-MM) ;;
    -shared|-Wl,*|"") ;;
    *) link_only=1 ;;
  esac
done

if [ -z "$api" ]; then
  api="${ANDROID_API_LEVEL:-${ANDROID_PLATFORM_API_LEVEL:-21}}"
fi
if [ -z "$target" ]; then
  target="--target=aarch64-none-linux-android${api}"
fi

# Rebuild the argument list, replacing the GNU-driver spelling of the static
# C++ runtime with the Android libraries the NDK would have used.
new_args=""
for arg in "$@"; do
  case "$arg" in
    -static-libstdc++) continue ;;
  esac
  new_args="$new_args
$arg"
done

# shellcheck disable=SC2086
set -- $new_args

if [ "$static_libstdcxx" = 1 ] && [ "$link_only" = 1 ]; then
  set -- "$@" \
    "$TOOLCHAIN/sysroot/usr/lib/aarch64-linux-android/libc++_static.a" \
    "$TOOLCHAIN/sysroot/usr/lib/aarch64-linux-android/libc++abi.a" \
    "$TOOLCHAIN/lib/clang/17/lib/linux/aarch64/libunwind.a"
fi

exec "$HOST_CLANG" \
  "$target" \
  --sysroot="$TOOLCHAIN/sysroot" \
  -resource-dir="$TOOLCHAIN/lib/clang/17" \
  -fuse-ld="$HOST_LLD" \
  -rtlib=compiler-rt \
  -unwindlib=libunwind \
  -Wno-unused-command-line-argument \
  "$@"
