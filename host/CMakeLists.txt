cmake_minimum_required(VERSION 3.16)
project(gameport_host LANGUAGES C CXX)

# Host side test harness for the PSP runtime.
#
# The Android build compiles the same sources for arm64-v8a; this build
# compiles them for the development machine so the loader and the CPU core
# can be exercised against the real decrypted module.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(PSP_SOURCES
    ../app/src/main/cpp/psp/memory.cpp
    ../app/src/main/cpp/psp/elf.cpp
    ../app/src/main/cpp/psp/module.cpp
    ../app/src/main/cpp/psp/nid.cpp
    ../app/src/main/cpp/psp/cpu.cpp
    ../app/src/main/cpp/psp/vfpu.cpp
    ../app/src/main/cpp/psp/ge.cpp
    ../app/src/main/cpp/psp/hle.cpp
    ../app/src/main/cpp/psp/api_kernel.cpp
    ../app/src/main/cpp/psp/api_io.cpp
    ../app/src/main/cpp/psp/api_graphic.cpp
    ../app/src/main/cpp/psp/api_audio.cpp
    ../app/src/main/cpp/psp/audio_mixer.cpp
    ../app/src/main/cpp/psp/audio_stream_loader.cpp
    ../app/src/main/cpp/psp/api_media.cpp
    ../app/src/main/cpp/psp/api_utility.cpp
)

add_executable(psp_loader_test
    psp_loader_test.cpp
    ${PSP_SOURCES}
)

target_include_directories(psp_loader_test PRIVATE ../app/src/main/cpp)
target_compile_options(psp_loader_test PRIVATE -Wall -Wextra)

add_executable(psp_cpu_test
    psp_cpu_test.cpp
    ${PSP_SOURCES}
)

target_include_directories(psp_cpu_test PRIVATE ../app/src/main/cpp)
target_compile_options(psp_cpu_test PRIVATE -Wall -Wextra)

# The game test drives the same runtime the app uses, so the guest is
# known to work before it is put into an APK.
add_executable(psp_game_test
    psp_game_test.cpp
    host_platform.cpp
    ../app/src/main/cpp/core/game_runtime.cpp
    ${PSP_SOURCES}
)

target_include_directories(psp_game_test PRIVATE ../app/src/main/cpp .)
target_compile_options(psp_game_test PRIVATE -Wall -Wextra)

add_executable(gameport_regression_tests
    regression_tests.cpp
    ../app/src/main/cpp/core/game_runtime.cpp
    ${PSP_SOURCES}
)

target_include_directories(gameport_regression_tests PRIVATE ../app/src/main/cpp .)
target_compile_options(gameport_regression_tests PRIVATE -Wall -Wextra)
