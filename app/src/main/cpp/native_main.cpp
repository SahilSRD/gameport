// native_main.cpp - gameport native engine core.
//
// This file owns the engine state and the frame loop. It is intentionally small but real:
// the native side is initialised from the Java activity, receives touch input, and draws
// through the OpenGL ES 2.0 renderer that lives in core/renderer.cpp.
//
// Module layout (see README.md next to this file):
//   core/renderer.{h,cpp}    - OpenGL ES 2.0 renderer (gradient + animated triangle)
//   core/egl_context.{h,cpp} - EGL/GLES2 context helpers (the framework's GLSurfaceView owns
//                              the context today; the helpers are available for custom
//                              surfaces / off-screen rendering later)
//   native_main.{h,cpp}      - engine core: state, frame loop, input handling
//   jni_bridge.cpp           - thin JNI layer that forwards Java calls into the engine core
//
// Future subsystems (audio, asset loader, the actual game logic) are expected to be added as
// new modules under core/ and driven from the engine core below.

#include "native_main.h"

#include "core/egl_context.h"

#include <android/log.h>

namespace gameport {

namespace {
constexpr const char *kLogTag = "gameport-engine";
constexpr const char *kVersionString = "gameport 0.1.0 (native arm64)";
} // namespace

bool Engine::initialize() {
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
    renderer_.render(deltaSeconds);
    ++frameCount_;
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
