#pragma once

#include <GLES2/gl2.h>

namespace gameport {
namespace core {

/**
 * Minimal OpenGL ES 2.0 renderer.
 *
 * The renderer draws a full-screen vertex-coloured gradient and an animated triangle on top of
 * it. It is intentionally small: its only job is to prove that the native pipeline (JNI ->
 * engine -> GLES2) is wired up correctly and to provide a stable place where the real
 * Prince of Persia renderer will be plugged in later.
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

    /** Logs the GL vendor / renderer / version of the active context. */
    void logContextInfo() const;

private:
    bool createProgram();
    bool createBuffers();
    void bindAttributes(GLuint positionBuffer, GLuint colorBuffer, GLint positionOffset,
                        GLint colorOffset);

    GLuint program_ = 0;
    GLuint positionBuffer_ = 0;
    GLuint colorBuffer_ = 0;

    GLint positionLoc_ = -1;
    GLint colorLoc_ = -1;
    GLint rotationLoc_ = -1;
    GLint scaleLoc_ = -1;

    int width_ = 0;
    int height_ = 0;
    float timeSeconds_ = 0.0f;
};

} // namespace core
} // namespace gameport
