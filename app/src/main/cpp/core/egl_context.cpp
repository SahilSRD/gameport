#include "egl_context.h"

#include <android/log.h>

namespace gameport {
namespace core {
namespace egl {

namespace {
constexpr const char *kLogTag = "gameport-egl";
} // namespace

bool queryVersion(EGLint *major, EGLint *minor) {
    if (major != nullptr) {
        *major = 0;
    }
    if (minor != nullptr) {
        *minor = 0;
    }

    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display == EGL_NO_DISPLAY) {
        __android_log_print(ANDROID_LOG_WARN, kLogTag, "eglGetDisplay failed");
        return false;
    }

    EGLint implMajor = 0;
    EGLint implMinor = 0;
    if (eglInitialize(display, &implMajor, &implMinor) != EGL_TRUE) {
        __android_log_print(ANDROID_LOG_WARN, kLogTag, "eglInitialize failed (0x%x)",
                            eglGetError());
        return false;
    }

    if (major != nullptr) {
        *major = implMajor;
    }
    if (minor != nullptr) {
        *minor = implMinor;
    }
    return true;
}

bool selectConfig(EGLDisplay display, EGLConfig *outConfig, EGLint width, EGLint height) {
    if (outConfig == nullptr) {
        return false;
    }
    *outConfig = nullptr;

    const EGLint configAttribs[] = {
        EGL_SURFACE_TYPE,    EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE,        8,
        EGL_GREEN_SIZE,      8,
        EGL_BLUE_SIZE,       8,
        EGL_ALPHA_SIZE,      8,
        EGL_DEPTH_SIZE,      0,
        EGL_NONE,
    };

    EGLint numConfigs = 0;
    if (eglChooseConfig(display, configAttribs, outConfig, 1, &numConfigs) != EGL_TRUE ||
        numConfigs <= 0) {
        __android_log_print(ANDROID_LOG_WARN, kLogTag, "no EGL config for GLES2");
        return false;
    }
    (void)width;
    (void)height;
    return true;
}

EGLContext createContext(EGLDisplay display, EGLConfig config) {
    const EGLint contextAttribs[] = {
        EGL_CONTEXT_CLIENT_VERSION, 2,
        EGL_NONE,
    };

    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttribs);
    if (context == EGL_NO_CONTEXT) {
        __android_log_print(ANDROID_LOG_WARN, kLogTag, "eglCreateContext failed (0x%x)",
                            eglGetError());
    }
    return context;
}

EGLSurface createWindowSurface(EGLDisplay display, EGLConfig config, ANativeWindow *window) {
    if (window == nullptr) {
        return EGL_NO_SURFACE;
    }
    EGLSurface surface =
        eglCreateWindowSurface(display, config, window, nullptr);
    if (surface == EGL_NO_SURFACE) {
        __android_log_print(ANDROID_LOG_WARN, kLogTag, "eglCreateWindowSurface failed (0x%x)",
                            eglGetError());
    }
    return surface;
}

bool makeCurrent(EGLDisplay display, EGLContext context, EGLSurface surface) {
    if (eglMakeCurrent(display, surface, surface, context) != EGL_TRUE) {
        __android_log_print(ANDROID_LOG_WARN, kLogTag, "eglMakeCurrent failed (0x%x)",
                            eglGetError());
        return false;
    }
    return true;
}

void destroy(EGLDisplay display, EGLContext context, EGLSurface surface) {
    if (surface != EGL_NO_SURFACE) {
        eglDestroySurface(display, surface);
    }
    if (context != EGL_NO_CONTEXT) {
        eglDestroyContext(display, context);
    }
}

} // namespace egl
} // namespace core
} // namespace gameport
