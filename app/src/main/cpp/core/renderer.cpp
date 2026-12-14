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

// The shader that shows the picture the game drew.
constexpr const char *kGuestVertexShader =
    "attribute vec2 aPosition;\n"
    "attribute vec2 aTexCoord;\n"
    "varying vec2 vTexCoord;\n"
    "void main() {\n"
    "    gl_Position = vec4(aPosition, 0.0, 1.0);\n"
    "    vTexCoord = aTexCoord;\n"
    "}\n";

constexpr const char *kGuestFragmentShader =
    "precision mediump float;\n"
    "varying vec2 vTexCoord;\n"
    "uniform sampler2D uTexture;\n"
    "void main() {\n"
    "    gl_FragColor = texture2D(uTexture, vTexCoord);\n"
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

// The corners of the guest's picture, with the texture coordinates that
// go with them. The picture is turned the right way up: the PSP's first
// row is the top one.
constexpr GLfloat kGuestPositions[] = {
    -1.0f, -1.0f,
     1.0f, -1.0f,
    -1.0f,  1.0f,
    -1.0f,  1.0f,
     1.0f, -1.0f,
     1.0f,  1.0f,
};

constexpr GLfloat kGuestTexCoords[] = {
    0.0f, 1.0f,
    1.0f, 1.0f,
    0.0f, 0.0f,
    0.0f, 0.0f,
    1.0f, 1.0f,
    1.0f, 0.0f,
};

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
    if (!createGuestTexture()) {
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
    if (guestPositionBuffer_ != 0) {
        glDeleteBuffers(1, &guestPositionBuffer_);
        guestPositionBuffer_ = 0;
    }
    if (guestTextureBuffer_ != 0) {
        glDeleteBuffers(1, &guestTextureBuffer_);
        guestTextureBuffer_ = 0;
    }
    if (guestTexture_ != 0) {
        glDeleteTextures(1, &guestTexture_);
        guestTexture_ = 0;
    }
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
    if (placeholderProgram_ != 0) {
        glDeleteProgram(placeholderProgram_);
        placeholderProgram_ = 0;
    }
    positionLoc_ = -1;
    colorLoc_ = -1;
    rotationLoc_ = -1;
    scaleLoc_ = -1;
    guestPositionLoc_ = -1;
    guestTextureLoc_ = -1;
}

void Renderer::resize(int width, int height) {
    width_ = width;
    height_ = height;
    if (width_ > 0 && height_ > 0) {
        glViewport(0, 0, width_, height_);
    }
}

void Renderer::setGuestFramebuffer(const std::vector<uint8_t> &pixels, uint32_t width,
                                   uint32_t height) {
    ++guestBlitAttempts_;
    lastGuestWidth_ = width;
    lastGuestHeight_ = height;
    lastPixelBytes_ = pixels.size();
    lastExpectedBytes_ = static_cast<size_t>(width) * height * 4;

    if (width == 0 || height == 0) {
        lastBlitReason_ = BlitRejectReason::kZeroDimension;
        ++guestBlitRejected_;
        return;
    }
    if (guestTexture_ == 0) {
        lastBlitReason_ = BlitRejectReason::kNoTexture;
        ++guestBlitRejected_;
        return;
    }
    const size_t expected = static_cast<size_t>(width) * height * 4;
    if (pixels.size() < expected) {
        lastBlitReason_ = BlitRejectReason::kShortBuffer;
        ++guestBlitRejected_;
        return;
    }

    lastBlitReason_ = BlitRejectReason::kNone;
    ++guestBlitSuccess_;

    guestPixels_ = pixels;
    guestWidth_ = width;
    guestHeight_ = height;

    glBindTexture(GL_TEXTURE_2D, guestTexture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, static_cast<GLsizei>(width),
                 static_cast<GLsizei>(height), 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 guestPixels_.data());
    glBindTexture(GL_TEXTURE_2D, 0);
}

void Renderer::render(float timeSeconds) {
    if (program_ == 0) {
        return;
    }

    timeSeconds_ += timeSeconds;

    glClear(GL_COLOR_BUFFER_BIT);
    if (hasGuestFramebuffer()) {
        renderGuest();
    } else {
        renderPlaceholder(timeSeconds);
    }
}

void Renderer::renderGuest() {
    glUseProgram(program_);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, guestTexture_);
    glUniform1i(glGetUniformLocation(program_, "uTexture"), 0);

    glBindBuffer(GL_ARRAY_BUFFER, guestPositionBuffer_);
    glEnableVertexAttribArray(static_cast<GLuint>(guestPositionLoc_));
    glVertexAttribPointer(static_cast<GLuint>(guestPositionLoc_), 2, GL_FLOAT, GL_FALSE, 0,
                           nullptr);

    glBindBuffer(GL_ARRAY_BUFFER, guestTextureBuffer_);
    glEnableVertexAttribArray(static_cast<GLuint>(guestTextureLoc_));
    glVertexAttribPointer(static_cast<GLuint>(guestTextureLoc_), 2, GL_FLOAT, GL_FALSE, 0,
                           nullptr);

    glDrawArrays(GL_TRIANGLES, 0, kQuadVertexCount);

    glDisableVertexAttribArray(static_cast<GLuint>(guestPositionLoc_));
    glDisableVertexAttribArray(static_cast<GLuint>(guestTextureLoc_));
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void Renderer::renderPlaceholder(float timeSeconds) {
    (void)timeSeconds;
    glUseProgram(placeholderProgram_);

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
    const GLuint vertexShader = compileShader(GL_VERTEX_SHADER, kGuestVertexShader);
    if (vertexShader == 0) {
        return false;
    }
    const GLuint fragmentShader = compileShader(GL_FRAGMENT_SHADER, kGuestFragmentShader);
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

    guestPositionLoc_ = glGetAttribLocation(program_, "aPosition");
    guestTextureLoc_ = glGetAttribLocation(program_, "aTexCoord");

    // The placeholder is drawn with a second program, so that the guest's
    // picture can have its own texture unit.
    const GLuint placeholderVertex = compileShader(GL_VERTEX_SHADER, kVertexShader);
    const GLuint placeholderFragment = compileShader(GL_FRAGMENT_SHADER, kFragmentShader);
    if (placeholderVertex == 0 || placeholderFragment == 0) {
        if (placeholderVertex != 0) {
            glDeleteShader(placeholderVertex);
        }
        if (placeholderFragment != 0) {
            glDeleteShader(placeholderFragment);
        }
        return false;
    }
    const GLuint placeholder = glCreateProgram();
    glAttachShader(placeholder, placeholderVertex);
    glAttachShader(placeholder, placeholderFragment);
    glLinkProgram(placeholder);
    glDeleteShader(placeholderVertex);
    glDeleteShader(placeholderFragment);
    GLint placeholderStatus = GL_FALSE;
    glGetProgramiv(placeholder, GL_LINK_STATUS, &placeholderStatus);
    if (placeholderStatus != GL_TRUE) {
        GLchar log[512] = {0};
        glGetProgramInfoLog(placeholder, sizeof(log) - 1, nullptr, log);
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "placeholder link failed: %s", log);
        glDeleteProgram(placeholder);
        return false;
    }
    positionLoc_ = glGetAttribLocation(placeholder, "aPosition");
    colorLoc_ = glGetAttribLocation(placeholder, "aColor");
    rotationLoc_ = glGetUniformLocation(placeholder, "uRotation");
    scaleLoc_ = glGetUniformLocation(placeholder, "uScale");
    placeholderProgram_ = placeholder;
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

bool Renderer::createGuestTexture() {
    glGenTextures(1, &guestTexture_);
    if (guestTexture_ == 0) {
        return false;
    }
    glBindTexture(GL_TEXTURE_2D, guestTexture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    // A one by one picture, so that the texture is complete before the
    // game has drawn anything.
    const uint32_t empty[4] = {0, 0, 0, 0xFF};
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, empty);
    glBindTexture(GL_TEXTURE_2D, 0);

    glGenBuffers(1, &guestPositionBuffer_);
    glGenBuffers(1, &guestTextureBuffer_);
    if (guestPositionBuffer_ == 0 || guestTextureBuffer_ == 0) {
        return false;
    }
    glBindBuffer(GL_ARRAY_BUFFER, guestPositionBuffer_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kGuestPositions), kGuestPositions, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, guestTextureBuffer_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kGuestTexCoords), kGuestTexCoords, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

} // namespace core
} // namespace gameport
