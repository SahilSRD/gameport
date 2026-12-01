# Building the Android APK

The port targets a standalone native Android application:

| Property | Value |
|---|---|
| Package | `com.gameport` |
| ABI | `arm64-v8a` only |
| `minSdkVersion` | 21 (Android 5.0) |
| `targetSdkVersion` | 34 (Android 14) |
| `compileSdk` | 34 |
| NDK | 26.3.11579264 (`r26d`) |
| CMake | 3.22.1 |
| AGP | 8.2.2 / Gradle 8.2 / JDK 17 |

The APK is self-contained: it ships one native library, `lib/arm64-v8a/libgameport.so`,
which is loaded by `com.gameport.MainActivity` through `System.loadLibrary("gameport")`.

## Layout

```
app/
  settings.gradle.kts     the app module *is* the Gradle root project
  build.gradle.kts        AGP configuration (ABI filters, NDK, CMake)
  gradle/wrapper/         Gradle 8.2 wrapper
  src/main/
    AndroidManifest.xml
    java/com/gameport/MainActivity.java
    cpp/
      CMakeLists.txt
      native_main.{cpp,h}     engine core
      jni_bridge.cpp          JNI entry points
      core/renderer.{cpp,h}   render loop
      core/egl_context.{cpp,h} EGL surface handling
```

## Build

```bash
cd app
./gradlew assembleDebug
```

The APK is written to `app/build/outputs/apk/debug/gameport-debug.apk`.

Requirements on the build host:

- JDK 17 (AGP 8.2.2 does not run on newer JDKs: the Kotlin DSL version parser
  rejects version strings such as `25.0.5.1`).
- Android SDK with `platforms;android-34`, `build-tools;34.0.0`,
  `cmake;3.22.1` and `ndk;26.3.11579264`.
- `ANDROID_HOME` (or `ANDROID_SDK_ROOT`) pointing at the SDK.

## CI

`.github/workflows/android.yml` builds the debug APK on every push and pull
request against `main`. It:

1. checks the repository out,
2. installs JDK 17 via `actions/setup-java`,
3. installs the SDK components listed above via `sdkmanager`,
4. runs `./gradlew assembleDebug`,
5. verifies that the APK exists and contains **only** `lib/arm64-v8a/`,
6. uploads the APK as the `gameport-debug-arm64` artifact.

The workflow runs on `ubuntu-latest` (x86_64), where the stock Android NDK
host tools work unchanged.

## Building on an ARM64 Linux host

The Android NDK and the SDK build tools are published as **x86-64 only**
binaries. On an ARM64 host they fail with `Exec format error` or, under
qemu-user, with `SIGILL` — clang re-executes its own x86-64 frontend as a
child process and qemu-user cannot exec an x86-64 ELF from inside an emulated
process.

Three host-side adjustments make the stock build work on ARM64. They are
local to the build machine; the repository and the CI workflow are unchanged.

### 1. `aapt2`

`aapt2` is a plain executable with no child processes, so it runs correctly
under qemu-user. AGP selects it with the `android.aapt2FromMavenOverride`
property, and it requires the override path to be **named** `aapt2`:

```sh
mkdir -p /opt/android-sdk/arm64-tools
cat > /opt/android-sdk/arm64-tools/aapt2 <<'EOF'
#!/bin/sh
exec /usr/bin/qemu-x86_64 \
  "$HOME/.gradle/caches/transforms-3/7d0c54a2e635a87f62f9b614a3c1c5d3/transformed/aapt2-8.2.2-10154469-linux/aapt2" "$@"
EOF
chmod +x /opt/android-sdk/arm64-tools/aapt2
echo 'android.aapt2FromMavenOverride=/opt/android-sdk/arm64-tools/aapt2' \
  >> ~/.gradle/gradle.properties
```

The cache path above is specific to AGP 8.2.2; re-run the build once to let
Gradle populate the cache, then point the wrapper at the `aapt2` it unpacked.

### 2. CMake and ninja

CMake 3.22.1 and ninja are also x86-64. The SDK ships a native ARM64 CMake
build, and the host's `ninja` package is ARM64 as well:

```sh
cp -a /opt/cmake-3.22.1-aarch64 /opt/cmake-3.22.1-arm64
cp /usr/bin/ninja /opt/cmake-3.22.1-arm64/bin/ninja
cp -a /opt/cmake-3.22.1-arm64/* /opt/android-sdk/cmake/3.22.1/
```

### 3. The NDK toolchain

The NDK's `toolchains/llvm/prebuilt/linux-x86_64/` directory is
architecture-neutral except for the host binaries in `bin/`. The sysroot,
the Android clang runtime and the import libraries are what actually define
the target, so a native ARM64 clang can drive them.

`tools/android/ndk-arm64-clang.sh` (in this repository) is the shim used
locally. It:

- invokes the host's ARM64 `clang` with
  `--target=aarch64-none-linux-android<API>`,
- points `--sysroot` at the NDK sysroot and `-resource-dir` at the NDK's
  `lib/clang/17` directory,
- selects `-rtlib=compiler-rt -unwindlib=libunwind` (Android uses
  compiler-rt builtins and the NDK's libunwind, not `libgcc`),
- points `-fuse-ld` at the host's ARM64 `ld.lld`,
- reproduces the NDK driver's Android-specific C++ runtime handling:
  `-static-libstdc++` becomes the NDK's `libc++_static.a`, `libc++abi.a` and
  `libunwind.a`.

Install it over the NDK's `clang`/`clang++` and add the ARM64 `llvm-ar`,
`llvm-nm`, `llvm-objcopy`, `llvm-ranlib`, `llvm-readelf` and `llvm-strip`
from the host LLVM installation.

## Verifying the result

```bash
$ANDROID_HOME/build-tools/34.0.0/aapt2 dump badging \
    app/build/outputs/apk/debug/gameport-debug.apk

unzip -l app/build/outputs/apk/debug/gameport-debug.apk | grep '\.so'
```

The output must show `sdkVersion:'21'`, `targetSdkVersion:'34'` and exactly
one native library, `lib/arm64-v8a/libgameport.so`.
