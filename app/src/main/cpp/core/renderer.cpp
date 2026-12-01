#include "renderer.h"

#include <android/log.h>
#include <GLES2/gl2ext.h>
#include <cmath>

namespace gameport {
namespace core {

namespace {

constexpr const char *kLogTag = "gameport-renderer";

constexpr const char *kVertexShader =
    "attribute vec2 aPosition;\n"
    "attribute vec4 aColor;\n"
    "uniform float uRotation;\n"
    "uniform vec2 uScale;\n"
    "varying vec4 vColor;\n"
    "void main() {\n"
    "    float c = cos(uRotation);\n"
    "    float s = sin(uRotation);\n"
    "    vec2 p = vec2(aPosition.x * c - aPosition.y * s,\n"
    "                  aPosition.x * s + aPosition.y * c);\n"
    "    gl_Position = vec4(p * uScale, 0.0, 1.0);\n"
    "    vColor = aColor;\n"
    "}\n";

constexpr const char *kFragmentShader =
    "precision mediump float;\n"
    "varying vec4 vColor;\n"
    "void main() {\n"
    "    gl_FragColor = vColor;\n"
    "}\n";

// Full-screen quad in clip space, drawn as two triangles (6 vertices).
constexpr GLfloat kQuadPositions[] = {
    -1.0f, -1.0f,
     1.0f, -1.0f,
    -1.0f,  1.0f,
    -1.0f,  1.0f,
     1.0f, -1.0f,
     1.0f,  1.0f,
};

// Gradient corners (bottom-left, bottom-right, top-left, top-left, bottom-right, top-right).
constexpr GLfloat kQuadColors[] = {
    0.05f, 0.07f, 0.16f, 1.0f,
    0.16f, 0.09f, 0.28f, 1.0f,
    0.09f, 0.22f, 0.38f, 1.0f,
    0.09f, 0.22f, 0.38f, 1.0f,
    0.16f, 0.09f, 0.28f, 1.0f,
    0.45f, 0.18f, 0.32f, 1.0f,
};

// Small triangle drawn on top of the gradient. Stored in the same buffers as the quad and
// addressed with a vertex byte offset.
constexpr GLfloat kTrianglePositions[] = {
     0.0f,  0.65f,
    -0.55f, -0.45f,
     0.55f, -0.45f,
};

constexpr GLfloat kTriangleColors[] = {
    0.98f, 0.78f, 0.35f, 1.0f,
    0.91f, 0.35f, 0.32f, 1.0f,
    0.30f, 0.78f, 0.86f, 1.0f,
};

constexpr GLsizei kQuadVertexCount = 6;
constexpr GLsizei kTriangleVertexCount = 3;

// Byte offsets of the triangle data inside the shared vertex buffers.
constexpr GLint kTrianglePositionOffset = static_cast<GLint>(sizeof(kQuadPositions));
constexpr GLint kTriangleColorOffset = static_cast<GLint>(sizeof(kQuadColors));

GLuint compileShader(GLenum type, const char *source) {
    GLuint shader = glCreateShader(type);
    if (shader == 0) {
        return 0;
    }
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);

    GLint status = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
    if (status != GL_TRUE) {
        GLchar log[512] = {0};
        glGetShaderInfoLog(shader, sizeof(log) - 1, nullptr, log);
        __android_log_print(ANDROID_LOG_ERROR, kLogTag,
                            "shader compilation failed: %s", log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

} // namespace

Renderer::~Renderer() {
    shutdown();
}

bool Renderer::initialize() {
    if (program_ != 0) {
        return true;
    }
    glGetError(); // clear any pre-existing error

    if (!createProgram()) {
        return false;
    }
    if (!createBuffers()) {
        shutdown();
        return false;
    }

    glDisable(GL_DEPTH_TEST);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    logContextInfo();
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "renderer initialised");
    return true;
}

void Renderer::shutdown() {
    if (colorBuffer_ != 0) {
        glDeleteBuffers(1, &colorBuffer_);
        colorBuffer_ = 0;
    }
    if (positionBuffer_ != 0) {
        glDeleteBuffers(1, &positionBuffer_);
        positionBuffer_ = 0;
    }
    if (program_ != 0) {
        glDeleteProgram(program_);
        program_ = 0;
    }
    positionLoc_ = -1;
    colorLoc_ = -1;
    rotationLoc_ = -1;
    scaleLoc_ = -1;
}

void Renderer::resize(int width, int height) {
    width_ = width;
    height_ = height;
    if (width_ > 0 && height_ > 0) {
        glViewport(0, 0, width_, height_);
    }
}

void Renderer::render(float timeSeconds) {
    if (program_ == 0) {
        return;
    }

    timeSeconds_ += timeSeconds;

    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(program_);

    // 1. Background gradient: full-screen quad, static vertices.
    glUniform1f(rotationLoc_, 0.0f);
    glUniform2f(scaleLoc_, 1.0f, 1.0f);
    bindAttributes(positionBuffer_, colorBuffer_, 0, 0);
    glDrawArrays(GL_TRIANGLES, 0, kQuadVertexCount);

    // 2. Animated triangle in the middle of the screen.
    glUniform1f(rotationLoc_, timeSeconds_ * 0.75f);
    glUniform2f(scaleLoc_, 0.7f, 0.7f);
    bindAttributes(positionBuffer_, colorBuffer_, kTrianglePositionOffset, kTriangleColorOffset);
    glDrawArrays(GL_TRIANGLES, 0, kTriangleVertexCount);

    glDisableVertexAttribArray(static_cast<GLuint>(positionLoc_));
    glDisableVertexAttribArray(static_cast<GLuint>(colorLoc_));
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void Renderer::logContextInfo() const {
    const GLubyte *vendor = glGetString(GL_VENDOR);
    const GLubyte *renderer = glGetString(GL_RENDERER);
    const GLubyte *version = glGetString(GL_VERSION);
    __android_log_print(ANDROID_LOG_INFO, kLogTag,
                        "GL_VENDOR=%s GL_RENDERER=%s GL_VERSION=%s",
                        vendor ? reinterpret_cast<const char *>(vendor) : "?",
                        renderer ? reinterpret_cast<const char *>(renderer) : "?",
                        version ? reinterpret_cast<const char *>(version) : "?");
}

void Renderer::bindAttributes(GLuint positionBuffer, GLuint colorBuffer, GLint positionOffset,
                              GLint colorOffset) {
    glBindBuffer(GL_ARRAY_BUFFER, positionBuffer);
    glEnableVertexAttribArray(static_cast<GLuint>(positionLoc_));
    glVertexAttribPointer(static_cast<GLuint>(positionLoc_), 2, GL_FLOAT, GL_FALSE, 0,
                           reinterpret_cast<const void *>(static_cast<GLintptr>(positionOffset)));

    glBindBuffer(GL_ARRAY_BUFFER, colorBuffer);
    glEnableVertexAttribArray(static_cast<GLuint>(colorLoc_));
    glVertexAttribPointer(static_cast<GLuint>(colorLoc_), 4, GL_FLOAT, GL_FALSE, 0,
                           reinterpret_cast<const void *>(static_cast<GLintptr>(colorOffset)));
}

bool Renderer::createProgram() {
    const GLuint vertexShader = compileShader(GL_VERTEX_SHADER, kVertexShader);
    if (vertexShader == 0) {
        return false;
    }
    const GLuint fragmentShader = compileShader(GL_FRAGMENT_SHADER, kFragmentShader);
    if (fragmentShader == 0) {
        glDeleteShader(vertexShader);
        return false;
    }

    program_ = glCreateProgram();
    if (program_ == 0) {
        glDeleteShader(vertexShader);
        glDeleteShader(fragmentShader);
        return false;
    }
    glAttachShader(program_, vertexShader);
    glAttachShader(program_, fragmentShader);
    glLinkProgram(program_);

    // The shaders are no longer needed once they are linked into the program.
    glDeleteShader(vertexShader);
    glDeleteShader(fragmentShader);

    GLint status = GL_FALSE;
    glGetProgramiv(program_, GL_LINK_STATUS, &status);
    if (status != GL_TRUE) {
        GLchar log[512] = {0};
        glGetProgramInfoLog(program_, sizeof(log) - 1, nullptr, log);
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "program link failed: %s", log);
        glDeleteProgram(program_);
        program_ = 0;
        return false;
    }

    positionLoc_ = glGetAttribLocation(program_, "aPosition");
    colorLoc_ = glGetAttribLocation(program_, "aColor");
    rotationLoc_ = glGetUniformLocation(program_, "uRotation");
    scaleLoc_ = glGetUniformLocation(program_, "uScale");
    return true;
}

bool Renderer::createBuffers() {
    glGenBuffers(1, &positionBuffer_);
    glGenBuffers(1, &colorBuffer_);
    if (positionBuffer_ == 0 || colorBuffer_ == 0) {
        return false;
    }

    // One buffer holds the quad data followed by the triangle data; the two draw calls use
    // byte offsets into the same buffers.
    glBindBuffer(GL_ARRAY_BUFFER, positionBuffer_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kQuadPositions) + sizeof(kTrianglePositions), nullptr,
                 GL_STATIC_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(kQuadPositions), kQuadPositions);
    glBufferSubData(GL_ARRAY_BUFFER, sizeof(kQuadPositions), sizeof(kTrianglePositions),
                    kTrianglePositions);

    glBindBuffer(GL_ARRAY_BUFFER, colorBuffer_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kQuadColors) + sizeof(kTriangleColors), nullptr,
                 GL_STATIC_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(kQuadColors), kQuadColors);
    glBufferSubData(GL_ARRAY_BUFFER, sizeof(kQuadColors), sizeof(kTriangleColors), kTriangleColors);

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

} // namespace core
} // namespace gameport
