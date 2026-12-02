// psp_game_test.cpp - runs the game through the runtime the app uses.
//
// The test drives the same core::GameRuntime that the Android build
// uses, so that the guest is known to work before it is put into an
// APK. It runs the game for a while and then writes the picture the game
// drew into a PPM file.
//
//     cmake -S host -B work/build-host
//     cmake --build work/build-host
//     work/build-host/psp_game_test work/derived/ifrit.dec.elf [iso directory]
//                              [instruction budget] [picture.ppm]

#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "core/game_runtime.h"
#include "host_platform.h"

namespace {

using gameport::core::GameRuntime;
using gameport::host::HostPlatform;

std::vector<unsigned char> readFile(const char *path) {
    std::vector<unsigned char> data;
    std::FILE *file = std::fopen(path, "rb");
    if (file == nullptr) {
        return data;
    }
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    data.resize(static_cast<size_t>(size));
    if (size > 0) {
        const size_t read = std::fread(data.data(), 1, data.size(), file);
        (void)read;
    }
    std::fclose(file);
    return data;
}

} // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <module.elf> [iso directory] "
                             "[instruction budget] [picture.ppm]\n",
                     argv[0]);
        return 2;
    }

    const std::vector<unsigned char> image = readFile(argv[1]);
    if (image.empty()) {
        std::fprintf(stderr, "%s is empty or missing\n", argv[1]);
        return 2;
    }

    const std::string root = argc >= 3 ? argv[2] : "work/iso";
    const uint64_t budget =
        argc >= 4 ? std::strtoull(argv[3], nullptr, 10) : 20000000ull;
    const std::string picture = argc >= 5 ? argv[4] : std::string();

    HostPlatform platform(root);
    GameRuntime runtime;
    if (!runtime.initialize(&platform, image)) {
        std::fprintf(stderr, "the game could not be started: %s\n",
                     runtime.lastError().c_str());
        return 1;
    }

    // The game is run in slices, the way the app runs it: a slice per
    // frame, with the picture read back after every slice.
    constexpr uint64_t kSlice = 500000;
    uint64_t executed = 0;
    std::vector<uint8_t> pixels;
    while (executed < budget) {
        runtime.runSlice(kSlice);
        executed += kSlice;
        runtime.readFramebuffer(&pixels);
        if (executed % 5000000 == 0) {
            std::printf("%s\n", runtime.status().c_str());
        }
    }

    std::printf("%s\n", runtime.status().c_str());
    std::printf("the APIs the guest called the most:\n%s",
                runtime.apiSummary(20).c_str());

    if (!picture.empty()) {
        runtime.readFramebuffer(&pixels);
        const uint32_t width = runtime.displayWidth();
        const uint32_t height = runtime.displayHeight();
        std::FILE *out = std::fopen(picture.c_str(), "wb");
        if (out != nullptr) {
            std::fprintf(out, "P6\n%u %u\n255\n", width, height);
            for (uint32_t y = 0; y < height && (y + 1) * width * 4 <= pixels.size(); ++y) {
                for (uint32_t x = 0; x < width; ++x) {
                    const uint8_t *pixel = pixels.data() + (y * width + x) * 4;
                    std::fwrite(pixel, 1, 3, out);
                }
            }
            std::fclose(out);
        }
        std::printf("picture %ux%u written to %s\n", width, height, picture.c_str());
    }

    return 0;
}
