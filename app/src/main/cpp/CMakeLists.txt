cmake_minimum_required(VERSION 3.22.1)
project(gameport LANGUAGES C CXX)

# Native library loaded from Java via System.loadLibrary("gameport").
add_library(gameport SHARED
    native_main.cpp
    jni_bridge.cpp
    core/renderer.cpp
    core/egl_context.cpp
)

target_compile_features(gameport PRIVATE cxx_std_17)
target_compile_options(gameport PRIVATE -Wall -Wextra -fvisibility=hidden)

# jni.h already marks the JNI entry points with __attribute__((visibility("default"))),
# so -fvisibility=hidden keeps every other symbol internal to the library.

target_link_libraries(gameport
    log
    android
    EGL
    GLESv2
    jnigraphics
)
