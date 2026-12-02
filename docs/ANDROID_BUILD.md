# Building the Android APK

The port targets a standalone native Android application:

| Property | Value |
|---|---|
| Package / namespace | `com.gameport` |
| ABI | `arm64-v8a` only |
| `minSdkVersion` | 21 (Android 5.0) |
| `targetSdkVersion` | 34 (Android 14) |
| `compileSdk` | 34 |
| NDK | 26.3.11579264 (`r26d`) |
| CMake | 3.22.1 |
| AGP | 8.2.2 / Gradle 8.2 / JDK 17 |
| C++ standard | C++17 (`-std=c++17`, `ANDROID_STL=c++_static`) |

The APK is self-contained: it ships one native library, `lib/arm64-v8a/libgameport.so`,
which is loaded by `com.gameport.MainActivity` through `System.loadLibrary("gameport")`.

## Layout

```
app/
  settings.gradle.kts     the app module *is* the Gradle root project
  build.gradle.kts        AGP configuration (ABI filters, NDK, CMake)
  gradle/wrapper/         Gradle 8.2 wrapper (checked in)
  gradlew, gradlew.bat    wrapper scripts
  src/main/
    AndroidManifest.xml
    java/com/gameport/MainActivity.java
    assets/README.md      expected game-data layout (assets themselves are NOT tracked)
    cpp/
      CMakeLists.txt
      native_main.{cpp,h}     engine core
      jni_bridge.cpp          JNI entry points
      core/renderer.{cpp,h}   GLES2 renderer
      core/egl_context.{cpp,h} EGL surface helpers
    res/                    strings, theme, vector launcher icon
```

The Gradle project lives **inside** `app/`: there is no outer wrapper, so every Gradle
command is run from `app/`.

## Requirements on the build host

| Tool | Version | Notes |
|---|---|---|
| JDK | 17 | AGP 8.2.2 does **not** run on newer JDKs — the Kotlin DSL version parser rejects version strings such as `25.0.5.1`. |
| Android SDK platform | `platforms;android-34` | |
| Android build-tools | `build-tools;34.0.0` | |
| CMake | `cmake;3.22.1` | must match `externalNativeBuild.cmake.version` in `build.gradle.kts` |
| NDK | `ndk;26.3.11579264` (r26d) | must match `android.ndkVersion` in `build.gradle.kts` |

`ANDROID_HOME` (or `ANDROID_SDK_ROOT`) must point at the SDK. On a fresh machine the
components are installed with `sdkmanager`:

```bash
sdkmanager --install \
  "platform-tools" \
  "platforms;android-34" \
  "build-tools;34.0.0" \
  "cmake;3.22.1" \
  "ndk;26.3.11579264"
```

If the SDK and NDK are not inside `$ANDROID_HOME`, point Gradle at them with
`app/local.properties` (git-ignored):

```properties
sdk.dir=/path/to/android-sdk
ndk.dir=/path/to/android-sdk/ndk/26.3.11579264
```

## Building

```bash
cd app
./gradlew assembleDebug      # app/build/outputs/apk/debug/gameport-debug.apk
./gradlew assembleRelease    # app/build/outputs/apk/release/gameport-release-unsigned.apk
```

The release variant has no `signingConfig`, so `assembleRelease` produces an **unsigned**
APK. Add a signing configuration before shipping a real build.

Explicit environment for a fully reproducible invocation:

```bash
cd app
JAVA_HOME=/usr/lib/jvm/java-17-openjdk-arm64 \
ANDROID_HOME=/opt/android-sdk \
ANDROID_SDK_ROOT=/opt/android-sdk \
./gradlew assembleDebug assembleRelease
```

## Installing the game assets

Prince of Persia: The Forgotten Sands (PSP) is a commercial Ubisoft title. Its data
(bigfiles, sound packages, videos) is copyrighted and **must not be committed to this
repository**. It is installed locally only.

The native asset loader reads its data from `app/src/main/assets/game/`. The directory is
git-ignored (`app/.gitignore`), so nothing under it can be committed by accident.

Typical local install (paths refer to the extraction tooling under `tools/`):

```bash
# 1. Unpack the UMD into work/iso (never committed; work/ is git-ignored).
tools/extract_iso.sh \
  "/sdcard/REA/Game1/Prince of Persia - The Forgotten Sands (Asia) (En) (v1.01).iso" \
  work/iso

# 2. Stage the tree the native loader reads. The tool copies the whole
#    UMD into app/src/main/assets/game/disc0/, skipping the 293 MB of
#    PMF videos unless --no-skip-videos is given, and stages the
#    decrypted module as game/eboot.bin. It refuses to write anywhere
#    git would track.
tools/decrypt_eboot.sh
python3 tools/build_assets.py --iso work/iso
```

The staged tree is one directory per PSP device, so the PSP path
`disc0:/PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF` becomes the asset
`game/disc0/PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF`:

```
app/src/main/assets/game/
  eboot.bin                              the decrypted main module
  disc0/PSP_GAME/SYSDIR/...
  disc0/PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF
  disc0/PSP_GAME/USRDIR/JADE_PSP.INI
  disc0/PSP_GAME/USRDIR/images/...
  disc0/PSP_GAME/USRDIR/psp/...          the EBOOT modules
  disc0/PSP_GAME/USRDIR/sound/bin/...    the sound packages
  disc0/PSP_GAME/USRDIR/video/...        only with --no-skip-videos
```

The expected layout, file names and the extensions that are stored **uncompressed** inside
the APK are documented in `app/src/main/assets/README.md`. `androidResources.noCompress`
in `app/build.gradle.kts` lists those extensions (`bin`, `gao*`, `pmf`, `spk`, `lpk`,
`lspk`, `pk`, `bao`) so the native loader can `mmap` them straight out of the APK.

## Architecture of the native port

```
Java (MainActivity)                Native (libgameport.so)
───────────────────                ───────────────────────
GLSurfaceView  ──onSurfaceCreated──▶ nativeInit(assets, filesDir) ─▶ Engine::initialize()
               ──onSurfaceChanged──▶ nativeResize() ─▶ Engine::resize()
               ──onDrawFrame───────▶ nativeRender() ─▶ Engine::render()
               ──onTouchEvent──────▶ nativeTouch()  ─▶ Engine::onTouch()
               ──nativeVersion()────▶ version()     ─▶ "gameport 0.1.0 (native arm64)"
               ──onDestroy─────────▶ nativeShutdown()▶ Engine::shutdown()
```

### C++ engine skeleton (`cpp/native_main.{h,cpp}`)

`gameport::Engine` is the process-wide engine core. It owns the renderer, keeps the frame
counter, and serialises touch input with a `std::mutex` because `onTouch` runs on the UI
thread while rendering runs on the GL thread. `Engine::version()` returns the build string
`gameport 0.1.0 (native arm64)`.

New subsystems (asset loader, audio, the decoded game logic) are added as modules under
`cpp/core/` and driven from the engine core, so the JNI layer never has to change.

### JNI bridge (`cpp/jni_bridge.cpp`)

The JNI file contains nothing but glue. Each entry point unwraps the JNI arguments and
forwards to the engine core; the symbols are exported with default visibility while every
other symbol in the library stays hidden (`-fvisibility=hidden`).

| JNI symbol | Java declaration | Purpose |
|---|---|---|
| `Java_com_gameport_MainActivity_nativeInit` | `private native boolean nativeInit(AssetManager, String)` | create the engine, the asset file system and the guest |
| `Java_com_gameport_MainActivity_nativeResize` | `private native void nativeResize(int, int)` | propagate the surface size |
| `Java_com_gameport_MainActivity_nativeRender` | `private native void nativeRender(float)` | render one frame |
| `Java_com_gameport_MainActivity_nativeTouch` | `private native void nativeTouch(int, float, float)` | forward a touch event |
| `Java_com_gameport_MainActivity_nativeVersion` | `private native String nativeVersion()` | version / build string |
| `Java_com_gameport_MainActivity_nativeShutdown` | `private native void nativeShutdown()` | tear the engine down |

### EGL / GLES2 renderer (`cpp/core/egl_context.{h,cpp}`, `cpp/core/renderer.{h,cpp}`)

`GLSurfaceView` owns the EGL context in the current design: the framework creates it and
hands the current context to the native renderer on the GL thread.
`core::egl` provides thin wrappers (`queryVersion`, `selectConfig`, `createContext`,
`createWindowSurface`, `makeCurrent`, `destroy`) so the native side can create an
equivalent context itself later — for off-screen rendering, tooling, or a custom
`Surface` — without duplicating EGL boilerplate.

`core::Renderer` is a minimal OpenGL ES 2.0 renderer: a vertex-coloured gradient quad plus
an animated triangle, both driven from a single shared vertex buffer using byte offsets.
GLES 2.0 is used throughout because it is safe on API 21+; no GLES 3.x-only entry points
are referenced. The renderer is the stable place where the real Prince of Persia renderer
will be plugged in.

Touch handling is logged through `__android_log_print` from `Engine::onTouch`, which is
the intended hook point for mapping screen coordinates to the game's virtual viewport.

## CI

`.github/workflows/android.yml` builds the **release** APK on every push and pull request
against `main`. The job:

1. checks the repository out (`actions/checkout@v4`),
2. installs JDK 17 (`actions/setup-java@v4`),
3. sets up Gradle and its cache (`gradle/actions/setup-gradle@v4`),
4. sets up the Android SDK (`android-actions/setup-android@v3`),
5. caches the SDK/NDK and Gradle directories (`actions/cache@v4`),
6. installs `platforms;android-34`, `build-tools;34.0.0`, `cmake;3.22.1` and
   `ndk;26.3.11579264` with `sdkmanager`,
7. runs `./gradlew validateSigningDebug assembleRelease`,
8. verifies that the APK exists, contains **only** `lib/arm64-v8a/libgameport.so`, and
   reports `sdkVersion:'21'` / `targetSdkVersion:'34'`,
9. uploads the APK as the `gameport-release-arm64` artifact.

The workflow is unattended and uses no secrets.

> AGP 8.2.2 provides no task literally named `validateDebug`; Gradle reports it as
> ambiguous between `validateSigningDebug` and `validateSigningDebugAndroidTest`. The
> workflow therefore calls `validateSigningDebug`, which is the per-variant task that
> AGP 8.2.2 actually defines.

## Building on an ARM64 Linux host

The Android NDK and the SDK build tools are published as **x86-64 only** binaries. On an
ARM64 host they fail with `Exec format error` or, under qemu-user, with `SIGILL` — clang
re-executes its own x86-64 frontend as a child process and qemu-user cannot exec an
x86-64 ELF from inside an emulated process.

Three host-side adjustments make the stock build work on ARM64. They are local to the
build machine; the repository and the CI workflow are unchanged.

### 1. `aapt2`

`aapt2` is a plain executable with no child processes, so it runs correctly under
qemu-user. AGP selects it with the `android.aapt2FromMavenOverride` property, and it
requires the override path to be **named** `aapt2`:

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

The cache path above is specific to AGP 8.2.2; re-run the build once to let Gradle
populate the cache, then point the wrapper at the `aapt2` it unpacked.

### 2. CMake and ninja

CMake 3.22.1 and ninja are also x86-64. The SDK ships a native ARM64 CMake build, and
the host's `ninja` package is ARM64 as well:

```sh
cp -a /opt/cmake-3.22.1-aarch64/* /opt/android-sdk/cmake/3.22.1/
cp /usr/bin/ninja /opt/android-sdk/cmake/3.22.1/bin/ninja
```

Do **not** leave a second directory with the same package id in
`$ANDROID_HOME/cmake/` — AGP then reports
`[CXX5304] Observed package id 'cmake;3.22.1' in inconsistent location`.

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
from the host LLVM installation:

```sh
NDK=/opt/android-sdk/ndk/26.3.11579264
cp tools/android/ndk-arm64-clang.sh "$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang"
cp tools/android/ndk-arm64-clang.sh "$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang++"
chmod +x "$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang"*
```

`llvm-strip` and `llvm-objcopy` are also needed by AGP: it strips the native
libraries itself (`stripDebugDebugSymbols` / `stripReleaseDebugSymbols`).

## Verifying the result

```bash
$ANDROID_HOME/build-tools/34.0.0/aapt2 dump badging \
    app/build/outputs/apk/debug/gameport-debug.apk

unzip -l app/build/outputs/apk/debug/gameport-debug.apk | grep '\.so'
```

The output must show `sdkVersion:'21'`, `targetSdkVersion:'34'` and exactly
one native library, `lib/arm64-v8a/libgameport.so`.
