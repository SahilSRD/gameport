// native_main.cpp - gameport native engine core.
//
// This file owns the engine state and the frame loop. The native side is initialised from the
// Java activity, receives touch input, runs the PSP game on the emulated processor and draws
// the picture the game produced through the OpenGL ES 2.0 renderer.
//
// Module layout (see README.md next to this file):
//   core/renderer.{h,cpp}    - OpenGL ES 2.0 renderer, shows the game's framebuffer
//   core/egl_context.{h,cpp} - EGL/GLES2 context helpers (the framework's GLSurfaceView owns
//                              the context today; the helpers are available for custom
//                              surfaces / off-screen rendering later)
//   core/asset_loader.{h,cpp}- the PSP's file system, backed by the app's assets
//   core/game_runtime.{h,cpp}- the guest: the module, the processor and the PSP API
//   psp/                     - the PSP itself: memory, the module loader, the processor,
//                              the vector unit, the geometry engine and the API
//   native_main.{h,cpp}      - engine core: state, frame loop, input handling
//   jni_bridge.cpp           - thin JNI layer that forwards Java calls into the engine core

#include "native_main.h"

#include "core/egl_context.h"

#include <android/log.h>

#include <chrono>

namespace gameport {

namespace {
constexpr const char *kLogTag = "gameport-engine";
constexpr const char *kVersionString = "gameport 0.1.0 (native arm64)";

// The time the guest is allowed to use per frame, and the time it aims
// for. The guest runs as fast as the host allows, but not so fast that
// the screen stops updating.
constexpr double kGuestTargetSeconds = 0.008;
constexpr double kGuestLimitSeconds = 0.020;
constexpr uint64_t kGuestMinimumBudget = 20000;
constexpr uint64_t kGuestMaximumBudget = 4000000;
} // namespace

bool Engine::initialize(AAssetManager *manager, const std::string &writableRoot) {
    if (initialized_) {
        return true;
    }

    EGLint eglMajor = 0;
    EGLint eglMinor = 0;
    core::egl::queryVersion(&eglMajor, &eglMinor);
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "%s starting (EGL %d.%d)", kVersionString,
                        eglMajor, eglMinor);

    if (!renderer_.initialize()) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "renderer initialisation failed");
        return false;
    }

    // The game sees the files of the app's assets as the PSP's own
    // devices.
    if (manager == nullptr) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "no asset manager");
        return false;
    }
    assets_ = std::make_unique<core::AssetLoader>(manager, writableRoot);

    // The main module is the decrypted executable. It is staged next to
    // the disc tree by tools/build_assets.py, because the app cannot
    // decrypt the EBOOT on its own.
    std::vector<uint8_t> moduleImage;
    if (!assets_->readAsset("eboot.bin", &moduleImage)) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag,
                            "the game executable (game/eboot.bin) is missing");
        return false;
    }

    if (!runtime_.initialize(assets_.get(), moduleImage)) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "the game could not be started: %s",
                            runtime_.lastError().c_str());
        return false;
    }

    initialized_ = true;
    frameCount_ = 0;
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "engine initialised");
    return true;
}

void Engine::shutdown() {
    if (!initialized_) {
        return;
    }
    renderer_.shutdown();
    assets_.reset();
    initialized_ = false;
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "engine shut down after %llu frames",
                        static_cast<unsigned long long>(frameCount_));
}

void Engine::resize(int width, int height) {
    renderer_.resize(width, height);
}

void Engine::render(float deltaSeconds) {
    if (!initialized_) {
        return;
    }

    // Let the guest run for a while and then show what it drew.
    if (runtime_.ready()) {
        const auto start = std::chrono::steady_clock::now();
        runtime_.runSlice(guestBudget_);
        const auto end = std::chrono::steady_clock::now();
        const double seconds =
            std::chrono::duration_cast<std::chrono::duration<double>>(end - start).count();

        // Keep the guest inside its share of the frame: it gets more time
        // when it uses less, and less when it uses more.
        if (seconds > kGuestLimitSeconds) {
            guestBudget_ = guestBudget_ * 3 / 4;
        } else if (seconds < kGuestTargetSeconds) {
            guestBudget_ = guestBudget_ * 11 / 10;
        }
        if (guestBudget_ < kGuestMinimumBudget) {
            guestBudget_ = kGuestMinimumBudget;
        }
        if (guestBudget_ > kGuestMaximumBudget) {
            guestBudget_ = kGuestMaximumBudget;
        }

        std::vector<uint8_t> pixels;
        runtime_.readFramebuffer(&pixels);
        renderer_.setGuestFramebuffer(pixels, runtime_.displayWidth(),
                                      runtime_.displayHeight());
    }

    renderer_.render(deltaSeconds);
    ++frameCount_;

    if (frameCount_ % 120 == 0) {
        __android_log_print(ANDROID_LOG_INFO, kLogTag, "%s", runtime_.status().c_str());
    }
}

void Engine::onTouch(int action, float x, float y) {
    {
        std::lock_guard<std::mutex> lock(inputMutex_);
        lastTouchAction_ = action;
        lastTouchX_ = x;
        lastTouchY_ = y;
        ++touchCount_;
    }

    __android_log_print(ANDROID_LOG_INFO, kLogTag, "touch action=%d x=%.1f y=%.1f", action, x, y);
}

const char *Engine::version() {
    return kVersionString;
}

Engine &engine() {
    return Engine::instance();
}

} // namespace gameport
