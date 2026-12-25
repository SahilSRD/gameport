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
#include "core/file_asset_loader.h"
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
     * @param externalFilesDir the app's external files directory (from
     *        Context.getExternalFilesDir(null)), or empty if unavailable.
     */
    bool initialize(AAssetManager *manager, const std::string &writableRoot,
                    const std::string &externalFilesDir);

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

    /**
     * Sets an explicit game data root directory (e.g., from a SAF picker
     * import). This must be called before initialize() or after shutdown()
     * before the next initialize(). If called after initialize(), it takes
     * effect on the next initialize().
     */
    void setExplicitGameRoot(const std::string &path);

    /**
     * Returns true if a valid game data root has been found (either explicit
     * or discovered). This can be called from Java to decide whether to show
     * the SAF picker UI.
     */
    bool hasGameData() const;

    /**
     * Returns the last game data validation error message, or an empty string
     * if no error occurred. This can be called from Java to show a precise
     * reason to the user (e.g., "encrypted module", "missing subtree", etc.).
     */
    const std::string &lastGameDataError() const;

    /**
     * Returns the resolved game root path that was actually used (e.g., "assets"
     * or an absolute filesystem path). Empty if no root was resolved.
     */
    const std::string &resolvedGameRoot() const;

    // --- Diagnostics (instrumentation only, no behaviour change) ---
    // Renderer blit counters
    uint64_t guestBlitAttempts() const { return renderer_.guestBlitAttempts(); }
    uint64_t guestBlitSuccess() const { return renderer_.guestBlitSuccess(); }
    uint64_t guestBlitRejected() const { return renderer_.guestBlitRejected(); }
    uint8_t lastBlitReason() const { return static_cast<uint8_t>(renderer_.lastBlitReason()); }
    size_t lastPixelBytes() const { return renderer_.lastPixelBytes(); }
    size_t lastExpectedBytes() const { return renderer_.lastExpectedBytes(); }
    uint32_t lastGuestWidth() const { return renderer_.lastGuestWidth(); }
    uint32_t lastGuestHeight() const { return renderer_.lastGuestHeight(); }

    // GE display parameters (what the guest told the display)
    uint32_t displayWidth() const { return runtime_.geDisplayWidth(); }
    uint32_t displayHeight() const { return runtime_.geDisplayHeight(); }
    uint32_t displayStride() const { return runtime_.geDisplayStride(); }

    // GE command/draw counters
    uint64_t geCommandCount() const { return runtime_.geCommandCount(); }
    uint64_t geDrawCount() const { return runtime_.geDrawCount(); }
    uint64_t geUnknownCount() const { return runtime_.geUnknownCount(); }
    uint32_t geStalledListCount() const { return runtime_.geStalledListCount(); }

    // GE framebuffer readback and display setup counters
    uint32_t displayFramebuffer() const { return runtime_.displayFramebuffer(); }
    uint32_t renderFramebuffer() const { return runtime_.renderFramebuffer(); }
    uint32_t renderFramebufferStride() const { return runtime_.renderFramebufferStride(); }
    uint32_t lastNonBlackPixels() const { return runtime_.lastNonBlackPixels(); }
    uint32_t lastTotalPixels() const { return runtime_.lastTotalPixels(); }
    uint32_t lastDisplayNonBlackPixels() const { return runtime_.lastDisplayNonBlackPixels(); }
    uint32_t lastRenderNonBlackPixels() const { return runtime_.lastRenderNonBlackPixels(); }
    uint32_t lastReadSource() const { return runtime_.lastReadSource(); }
    uint32_t displaySetFrameBufCalls() const { return runtime_.displaySetFrameBufCalls(); }
    uint32_t displaySetModeCalls() const { return runtime_.displaySetModeCalls(); }

    // Guest execution and HLE counters
    uint64_t instructionsExecuted() const { return runtime_.instructionsExecuted(); }
    uint64_t clockMs() const { return runtime_.clockMs(); }
    uint64_t guestBudget() const { return guestBudget_; }
    uint32_t threadCount() const { return static_cast<uint32_t>(runtime_.threadCount()); }
    uint32_t runnableThreadCount() const { return runtime_.runnableThreadCount(); }
    uint32_t sleepingThreadCount() const { return runtime_.sleepingThreadCount(); }
    uint32_t waitingThreadCount() const { return runtime_.waitingThreadCount(); }
    std::string topApiCall() const { return runtime_.topApiCall(); }

    // Loaded module metadata (verifies whether eboot.bin has the 0x347600 patch)
    size_t ebootSize() const { return ebootSize_; }
    const std::string &ebootPatchBytes() const { return ebootPatchBytes_; }

private:
    Engine() = default;

    core::Renderer renderer_;
    // The file system is created in initialize(), because the asset
    // manager is only available then.
    std::unique_ptr<core::AssetLoader> assets_;
    std::unique_ptr<core::FileAssetLoader> fileAssets_;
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

    // Explicit game root set from Java (SAF picker import), if any.
    std::string explicitGameRoot_;
    // The resolved game root that was actually used, for hasGameData().
    std::string resolvedGameRoot_;

    // Last game data validation error, for surfacing to the UI.
    std::string lastGameDataError_;

    // Startup module inspection metadata.
    size_t ebootSize_ = 0;
    std::string ebootPatchBytes_;
};

/** Process-wide engine instance. */
Engine &engine();

} // namespace gameport
