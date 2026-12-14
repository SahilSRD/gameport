// jni_bridge.cpp - JNI entry points for com.gameport.MainActivity.
//
// The Java activity owns the EGL context (via GLSurfaceView) and forwards lifecycle/input
// events here. This translation unit contains nothing but the glue: every function forwards
// straight into the engine core defined in native_main.cpp.
//
// JNI symbol names must match the Java methods exactly:
//   Java_com_gameport_MainActivity_nativeInit
//   Java_com_gameport_MainActivity_nativeResize
//   Java_com_gameport_MainActivity_nativeRender
//   Java_com_gameport_MainActivity_nativeTouch
//   Java_com_gameport_MainActivity_nativeVersion
//   Java_com_gameport_MainActivity_nativeShutdown
//   Java_com_gameport_MainActivity_nativeSetGameRoot
//   Java_com_gameport_MainActivity_nativeHasGameData
//   Java_com_gameport_MainActivity_nativeGameDataError
//   Java_com_gameport_MainActivity_nativeGameRoot
//   Java_com_gameport_MainActivity_nativeFrameCount
//   Java_com_gameport_MainActivity_nativeBlitAttempts
//   Java_com_gameport_MainActivity_nativeBlitSuccess
//   Java_com_gameport_MainActivity_nativeBlitRejected
//   Java_com_gameport_MainActivity_nativeBlitReason
//   Java_com_gameport_MainActivity_nativeGuestWidth
//   Java_com_gameport_MainActivity_nativeGuestHeight
//   Java_com_gameport_MainActivity_nativePixelBytes
//   Java_com_gameport_MainActivity_nativeDisplayWidth
//   Java_com_gameport_MainActivity_nativeDisplayHeight
//   Java_com_gameport_MainActivity_nativeDisplayStride
//   Java_com_gameport_MainActivity_nativeGeCommands
//   Java_com_gameport_MainActivity_nativeNonBlackPixels
//   Java_com_gameport_MainActivity_nativeTotalPixels
//   Java_com_gameport_MainActivity_nativeDisplaySetFramebufCalls
//   Java_com_gameport_MainActivity_nativeDisplaySetModeCalls

#include <jni.h>

#include <android/asset_manager_jni.h>
#include <android/log.h>

#include "native_main.h"

namespace {
constexpr const char *kLogTag = "gameport-jni";
} // namespace

extern "C" {

JNIEXPORT jboolean JNICALL Java_com_gameport_MainActivity_nativeInit(
    JNIEnv *env, jobject /* thiz */, jobject assetManager, jstring writableDir, jstring externalFilesDir) {
    if (assetManager == nullptr) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "nativeInit: no asset manager");
        return JNI_FALSE;
    }
    AAssetManager *manager = AAssetManager_fromJava(env, assetManager);
    if (manager == nullptr) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "nativeInit: bad asset manager");
        return JNI_FALSE;
    }

    std::string writableRoot;
    if (writableDir != nullptr) {
        const char *text = env->GetStringUTFChars(writableDir, nullptr);
        if (text != nullptr) {
            writableRoot = text;
            env->ReleaseStringUTFChars(writableDir, text);
        }
    }

    std::string externalFilesRoot;
    if (externalFilesDir != nullptr) {
        const char *text = env->GetStringUTFChars(externalFilesDir, nullptr);
        if (text != nullptr) {
            externalFilesRoot = text;
            env->ReleaseStringUTFChars(externalFilesDir, text);
        }
    }

    const bool ok = gameport::engine().initialize(manager, writableRoot, externalFilesRoot);
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "nativeInit -> %s", ok ? "true" : "false");
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_com_gameport_MainActivity_nativeSetGameRoot(
    JNIEnv *env, jobject /* thiz */, jstring gameRootPath) {
    if (gameRootPath == nullptr) {
        __android_log_print(ANDROID_LOG_WARN, kLogTag, "nativeSetGameRoot: null path");
        return;
    }
    const char *text = env->GetStringUTFChars(gameRootPath, nullptr);
    if (text != nullptr) {
        gameport::engine().setExplicitGameRoot(text);
        env->ReleaseStringUTFChars(gameRootPath, text);
    }
}

JNIEXPORT jboolean JNICALL Java_com_gameport_MainActivity_nativeHasGameData(
    JNIEnv *env, jobject /* thiz */) {
    (void)env;
    return gameport::engine().hasGameData() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_com_gameport_MainActivity_nativeResize(JNIEnv *env, jobject /* thiz */,
                                                                     jint width, jint height) {
    (void)env;
    gameport::engine().resize(static_cast<int>(width), static_cast<int>(height));
}

JNIEXPORT void JNICALL Java_com_gameport_MainActivity_nativeRender(JNIEnv *env,
                                                                     jobject /* thiz */,
                                                                     jfloat deltaSeconds) {
    (void)env;
    gameport::engine().render(static_cast<float>(deltaSeconds));
}

JNIEXPORT void JNICALL Java_com_gameport_MainActivity_nativeTouch(JNIEnv *env, jobject /* thiz */,
                                                                    jint action, jfloat x,
                                                                    jfloat y) {
    (void)env;
    gameport::engine().onTouch(static_cast<int>(action), static_cast<float>(x),
                                static_cast<float>(y));
}

JNIEXPORT jstring JNICALL Java_com_gameport_MainActivity_nativeVersion(JNIEnv *env,
                                                                        jobject /* thiz */) {
    const char *version = gameport::engine().version();
    return env->NewStringUTF(version != nullptr ? version : "gameport (unknown)");
}

JNIEXPORT void JNICALL Java_com_gameport_MainActivity_nativeShutdown(JNIEnv *env,
                                                                       jobject /* thiz */) {
    (void)env;
    gameport::engine().shutdown();
}

JNIEXPORT jstring JNICALL Java_com_gameport_MainActivity_nativeGameDataError(JNIEnv *env,
                                                                              jobject /* thiz */) {
    const std::string &error = gameport::engine().lastGameDataError();
    return env->NewStringUTF(error.empty() ? "" : error.c_str());
}

JNIEXPORT jstring JNICALL Java_com_gameport_MainActivity_nativeGameRoot(JNIEnv *env,
                                                                         jobject /* thiz */) {
    const std::string &root = gameport::engine().resolvedGameRoot();
    return env->NewStringUTF(root.empty() ? "" : root.c_str());
}

JNIEXPORT jlong JNICALL Java_com_gameport_MainActivity_nativeFrameCount(JNIEnv *env,
                                                                         jobject /* thiz */) {
    (void)env;
    return static_cast<jlong>(gameport::engine().frameCount());
}

// --- Diagnostics getters (instrumentation only) ---
JNIEXPORT jlong JNICALL Java_com_gameport_MainActivity_nativeBlitAttempts(JNIEnv *env,
                                                                           jobject /* thiz */) {
    (void)env;
    return static_cast<jlong>(gameport::engine().guestBlitAttempts());
}

JNIEXPORT jlong JNICALL Java_com_gameport_MainActivity_nativeBlitSuccess(JNIEnv *env,
                                                                          jobject /* thiz */) {
    (void)env;
    return static_cast<jlong>(gameport::engine().guestBlitSuccess());
}

JNIEXPORT jlong JNICALL Java_com_gameport_MainActivity_nativeBlitRejected(JNIEnv *env,
                                                                           jobject /* thiz */) {
    (void)env;
    return static_cast<jlong>(gameport::engine().guestBlitRejected());
}

JNIEXPORT jint JNICALL Java_com_gameport_MainActivity_nativeBlitReason(JNIEnv *env,
                                                                        jobject /* thiz */) {
    (void)env;
    return static_cast<jint>(gameport::engine().lastBlitReason());
}

JNIEXPORT jint JNICALL Java_com_gameport_MainActivity_nativeGuestWidth(JNIEnv *env,
                                                                        jobject /* thiz */) {
    (void)env;
    return static_cast<jint>(gameport::engine().lastGuestWidth());
}

JNIEXPORT jint JNICALL Java_com_gameport_MainActivity_nativeGuestHeight(JNIEnv *env,
                                                                         jobject /* thiz */) {
    (void)env;
    return static_cast<jint>(gameport::engine().lastGuestHeight());
}

JNIEXPORT jlong JNICALL Java_com_gameport_MainActivity_nativePixelBytes(JNIEnv *env,
                                                                         jobject /* thiz */) {
    (void)env;
    return static_cast<jlong>(gameport::engine().lastPixelBytes());
}

JNIEXPORT jint JNICALL Java_com_gameport_MainActivity_nativeDisplayWidth(JNIEnv *env,
                                                                          jobject /* thiz */) {
    (void)env;
    return static_cast<jint>(gameport::engine().displayWidth());
}

JNIEXPORT jint JNICALL Java_com_gameport_MainActivity_nativeDisplayHeight(JNIEnv *env,
                                                                           jobject /* thiz */) {
    (void)env;
    return static_cast<jint>(gameport::engine().displayHeight());
}

JNIEXPORT jint JNICALL Java_com_gameport_MainActivity_nativeDisplayStride(JNIEnv *env,
                                                                           jobject /* thiz */) {
    (void)env;
    return static_cast<jint>(gameport::engine().displayStride());
}

JNIEXPORT jlong JNICALL Java_com_gameport_MainActivity_nativeGeCommands(JNIEnv *env,
                                                                         jobject /* thiz */) {
    (void)env;
    return static_cast<jlong>(gameport::engine().geCommandCount());
}

JNIEXPORT jint JNICALL Java_com_gameport_MainActivity_nativeNonBlackPixels(JNIEnv *env,
                                                                            jobject /* thiz */) {
    (void)env;
    return static_cast<jint>(gameport::engine().lastNonBlackPixels());
}

JNIEXPORT jint JNICALL Java_com_gameport_MainActivity_nativeTotalPixels(JNIEnv *env,
                                                                         jobject /* thiz */) {
    (void)env;
    return static_cast<jint>(gameport::engine().lastTotalPixels());
}

JNIEXPORT jint JNICALL Java_com_gameport_MainActivity_nativeDisplaySetFramebufCalls(
    JNIEnv *env, jobject /* thiz */) {
    (void)env;
    return static_cast<jint>(gameport::engine().displaySetFrameBufCalls());
}

JNIEXPORT jint JNICALL Java_com_gameport_MainActivity_nativeDisplaySetModeCalls(
    JNIEnv *env, jobject /* thiz */) {
    (void)env;
    return static_cast<jint>(gameport::engine().displaySetModeCalls());
}

} // extern "C"