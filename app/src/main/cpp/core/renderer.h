#pragma once

#include <GLES2/gl2.h>

#include <cstdint>
#include <vector>

namespace gameport {
namespace core {

/**
 * The OpenGL ES 2.0 renderer.
 *
 * The renderer shows the picture the PSP game drew. The game hands its
 * framebuffer over as a block of RGBA pixels, which the renderer uploads
 * into a texture and draws over the whole surface.
 *
 * While the game is still starting up there is no picture to show, so a
 * plain gradient is drawn instead; that makes it obvious that the
 * pipeline works even when the guest has not produced anything yet.
 *
 * The EGL context itself is owned by the Android framework (GLSurfaceView); this class only
 * consumes the current context and therefore must only be called from the GL thread.
 */
class Renderer {
public:
    Renderer() = default;
    ~Renderer();

    Renderer(const Renderer &) = delete;
    Renderer &operator=(const Renderer &) = delete;

    /** Compiles the shaders and creates the vertex buffers. Returns true on success. */
    bool initialize();

    /** Releases all GL objects owned by the renderer. */
    void shutdown();

    /** Updates the viewport (called when the surface size changes). */
    void resize(int width, int height);

    /** Draws one frame. `timeSeconds` is the time since the renderer was initialised. */
    void render(float timeSeconds);

    bool initialized() const { return program_ != 0; }

    /**
     * Hands the picture the game drew to the renderer.
     *
     * The pixels are RGBA, four bytes each, one row after the other.
     * The renderer keeps the texture and draws it on the next frame.
     */
    void setGuestFramebuffer(const std::vector<uint8_t> &pixels, uint32_t width,
                             uint32_t height);

    /** True once the game has handed a picture to the renderer. */
    bool hasGuestFramebuffer() const { return guestTexture_ != 0 && guestWidth_ > 0; }

    /** Logs the GL vendor / renderer / version of the active context. */
    void logContextInfo() const;

    // --- Diagnostics (instrumentation only, no behaviour change) ---
    enum class BlitRejectReason : uint8_t {
        kNone = 0,
        kZeroDimension = 1,
        kNoTexture = 2,
        kShortBuffer = 3,
    };

    uint64_t guestBlitAttempts() const { return guestBlitAttempts_; }
    uint64_t guestBlitSuccess() const { return guestBlitSuccess_; }
    uint64_t guestBlitRejected() const { return guestBlitRejected_; }
    BlitRejectReason lastBlitReason() const { return lastBlitReason_; }
    size_t lastPixelBytes() const { return lastPixelBytes_; }
    size_t lastExpectedBytes() const { return lastExpectedBytes_; }
    uint32_t lastGuestWidth() const { return lastGuestWidth_; }
    uint32_t lastGuestHeight() const { return lastGuestHeight_; }

private:
    bool createProgram();
    bool createBuffers();
    bool createGuestTexture();
    void bindAttributes(GLuint positionBuffer, GLuint colorBuffer, GLint positionOffset,
                        GLint colorOffset);
    void renderGuest();
    void renderPlaceholder(float timeSeconds);

    GLuint program_ = 0;
    GLuint placeholderProgram_ = 0;
    GLuint positionBuffer_ = 0;
    GLuint colorBuffer_ = 0;

    GLint positionLoc_ = -1;
    GLint colorLoc_ = -1;
    GLint rotationLoc_ = -1;
    GLint scaleLoc_ = -1;

    // The texture that holds the picture the game drew.
    GLuint guestTexture_ = 0;
    GLuint guestPositionBuffer_ = 0;
    GLuint guestTextureBuffer_ = 0;
    GLint guestPositionLoc_ = -1;
    GLint guestTextureLoc_ = -1;
    GLuint guestWidth_ = 0;
    GLuint guestHeight_ = 0;
    std::vector<uint8_t> guestPixels_;

    int width_ = 0;
    int height_ = 0;
    float timeSeconds_ = 0.0f;

    // Diagnostics
    uint64_t guestBlitAttempts_ = 0;
    uint64_t guestBlitSuccess_ = 0;
    uint64_t guestBlitRejected_ = 0;
    BlitRejectReason lastBlitReason_ = BlitRejectReason::kNone;
    size_t lastPixelBytes_ = 0;
    size_t lastExpectedBytes_ = 0;
    uint32_t lastGuestWidth_ = 0;
    uint32_t lastGuestHeight_ = 0;
};

} // namespace core
} // namespace gameport
