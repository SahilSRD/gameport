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

#include <jni.h>

#include <android/asset_manager_jni.h>
#include <android/log.h>

#include "native_main.h"

namespace {
constexpr const char *kLogTag = "gameport-jni";
} // namespace

extern "C" {

JNIEXPORT jboolean JNICALL Java_com_gameport_MainActivity_nativeInit(
    JNIEnv *env, jobject /* thiz */, jobject assetManager, jstring writableDir) {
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

    const bool ok = gameport::engine().initialize(manager, writableRoot);
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "nativeInit -> %s", ok ? "true" : "false");
    return ok ? JNI_TRUE : JNI_FALSE;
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

} // extern "C"
