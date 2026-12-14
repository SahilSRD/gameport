cmake_minimum_required(VERSION 3.22.1)
project(gameport LANGUAGES C CXX)

# Native library loaded from Java via System.loadLibrary("gameport").
add_library(gameport SHARED
    native_main.cpp
    jni_bridge.cpp
    core/renderer.cpp
    core/egl_context.cpp
    core/asset_loader.cpp
    core/file_asset_loader.cpp
    core/game_runtime.cpp
    # The PSP itself. These are the same sources the host test builds, so
    # the game runs the same way on the phone as it does on the
    # development machine.
    psp/memory.cpp
    psp/elf.cpp
    psp/module.cpp
    psp/nid.cpp
    psp/cpu.cpp
    psp/vfpu.cpp
    psp/ge.cpp
    psp/hle.cpp
    psp/api_kernel.cpp
    psp/api_io.cpp
    psp/api_graphic.cpp
    psp/api_audio.cpp
    psp/audio_mixer.cpp
    psp/audio_stream_loader.cpp
    psp/api_media.cpp
    psp/api_utility.cpp
)

target_compile_features(gameport PRIVATE cxx_std_17)
target_compile_options(gameport PRIVATE -Wall -Wextra -fvisibility=hidden)

# jni.h already marks the JNI entry points with __attribute__((visibility("default"))),
# so -fvisibility=hidden keeps every other symbol internal to the library.

target_include_directories(gameport PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(gameport
    log
    android
    EGL
    GLESv2
    jnigraphics
    aaudio
)
