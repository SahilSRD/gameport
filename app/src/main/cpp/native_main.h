// native_main.h - public interface of the gameport native engine core.
//
// The engine core is implemented in native_main.cpp; the JNI layer (jni_bridge.cpp) only uses
// this interface, so new subsystems can be added without touching the JNI glue.

#pragma once

#include <android/asset_manager.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "core/asset_loader.h"
#include "core/game_runtime.h"
#include "core/renderer.h"

namespace gameport {

class Engine {
public:
    static Engine &instance() {
        static Engine engine;
        return engine;
    }

    /**
     * Creates the renderer, the file system and the guest, and queries the EGL
     * implementation. Returns false on failure.
     *
     * @param manager the asset manager of the app, which holds the game files.
     * @param writableRoot the app's own directory, where the files the game
     *        writes are kept.
     */
    bool initialize(AAssetManager *manager, const std::string &writableRoot);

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
    // The file system is created in initialize(), because the asset
    // manager is only available then.
    std::unique_ptr<core::AssetLoader> assets_;
    core::GameRuntime runtime_;
    std::mutex inputMutex_;

    bool initialized_ = false;
    uint64_t frameCount_ = 0;
    uint64_t touchCount_ = 0;
    int lastTouchAction_ = 0;
    float lastTouchX_ = 0.0f;
    float lastTouchY_ = 0.0f;

    // The number of guest instructions that are run per frame. It is
    // adjusted so that the guest uses about half of the frame's time and
    // the screen keeps up.
    uint64_t guestBudget_ = 250000;
};

/** Process-wide engine instance. */
Engine &engine();

} // namespace gameport
