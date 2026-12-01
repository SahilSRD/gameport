// native_main.h - public interface of the gameport native engine core.
//
// The engine core is implemented in native_main.cpp; the JNI layer (jni_bridge.cpp) only uses
// this interface, so new subsystems can be added without touching the JNI glue.

#pragma once

#include "core/renderer.h"

#include <cstdint>
#include <mutex>

namespace gameport {

class Engine {
public:
    static Engine &instance() {
        static Engine engine;
        return engine;
    }

    /** Creates the renderer and queries the EGL implementation. Returns false on failure. */
    bool initialize();

    /** Releases GL resources owned by the engine. */
    void shutdown();

    /** Propagates a new surface size to the renderer. */
    void resize(int width, int height);

    /** Renders one frame. `deltaSeconds` is the time since the previous frame. */
    void render(float deltaSeconds);

    /** Records a touch event and logs it. Safe to call from the UI thread. */
    void onTouch(int action, float x, float y);

    /** Number of frames rendered so far. */
    uint64_t frameCount() const { return frameCount_; }

    /** Human readable version string, e.g. "gameport 0.1.0 (native arm64)". */
    static const char *version();

private:
    Engine() = default;

    core::Renderer renderer_;
    std::mutex inputMutex_;

    bool initialized_ = false;
    uint64_t frameCount_ = 0;
    uint64_t touchCount_ = 0;
    int lastTouchAction_ = 0;
    float lastTouchX_ = 0.0f;
    float lastTouchY_ = 0.0f;
};

/** Process-wide engine instance. */
Engine &engine();

} // namespace gameport
