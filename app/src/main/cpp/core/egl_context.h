#pragma once

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <android/native_window.h>

namespace gameport {
namespace core {

/**
 * Small helpers around EGL/GLES2 context creation.
 *
 * On Android the EGL context used by the game is normally created by the framework:
 * `GLSurfaceView` (see `MainActivity.java`) owns it and hands the current context to the
 * native renderer. The helpers below exist so that the native side can create an equivalent
 * context itself when needed (off-screen rendering, tooling, tests, or a future port to a
 * custom Surface) without duplicating EGL boilerplate.
 *
 * All functions are thin wrappers around the EGL API and never take ownership of anything
 * they did not create.
 */
namespace egl {

/** Queries the EGL implementation version. Returns false when EGL is unavailable. */
bool queryVersion(EGLint *major, EGLint *minor);

/**
 * Selects a window framebuffer configuration that is compatible with OpenGL ES 2.0.
 * Returns false when no suitable config exists.
 */
bool selectConfig(EGLDisplay display, EGLConfig *outConfig, EGLint width, EGLint height);

/** Creates an OpenGL ES 2.0 rendering context. Returns EGL_NO_CONTEXT on failure. */
EGLContext createContext(EGLDisplay display, EGLConfig config);

/** Creates a window surface for the given native window. Returns EGL_NO_SURFACE on failure. */
EGLSurface createWindowSurface(EGLDisplay display, EGLConfig config, ANativeWindow *window);

/** Makes the context/surface current on the calling thread. */
bool makeCurrent(EGLDisplay display, EGLContext context, EGLSurface surface);

/** Destroys a context/surface pair (no-op for EGL_NO_* handles). */
void destroy(EGLDisplay display, EGLContext context, EGLSurface surface);

} // namespace egl
} // namespace core
} // namespace gameport
