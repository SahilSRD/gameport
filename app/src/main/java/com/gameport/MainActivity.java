package com.gameport;

import android.app.Activity;
import android.opengl.GLSurfaceView;
import android.os.Bundle;
import android.util.Log;
import android.view.MotionEvent;
import android.view.WindowManager;

import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.opengles.GL10;

/**
 * Host activity for the native (C++) game engine.
 *
 * <p>The activity owns a {@link GLSurfaceView} configured for OpenGL ES 2.0. The GLSurfaceView
 * thread owns the EGL context; the Java side only forwards lifecycle and input events to the
 * native layer, which does all actual rendering ({@code libgameport.so}).
 *
 * <p>JNI entry points (implemented in {@code src/main/cpp/jni_bridge.cpp}):
 * <ul>
 *   <li>{@code nativeInit(AssetManager, String)} &ndash; create the native engine, hand it the
 *       game's files and start the guest</li>
 *   <li>{@code nativeResize(int, int)} &ndash; propagate the new surface size</li>
 *   <li>{@code nativeRender(float)} &ndash; render one frame</li>
 *   <li>{@code nativeTouch(int, float, float)} &ndash; forward a touch event</li>
 *   <li>{@code nativeVersion()} &ndash; native version/build string</li>
 *   <li>{@code nativeShutdown()} &ndash; tear the native engine down</li>
 * </ul>
 */
public class MainActivity extends Activity implements GLSurfaceView.Renderer {

    private static final String TAG = "GamePort";

    static {
        System.loadLibrary("gameport");
    }

    private GLSurfaceView surfaceView;
    private boolean nativeReady;
    private long lastFrameNanos;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);

        surfaceView = new GLSurfaceView(this);
        // GLES 2.0 context: safe on API 21+, no GLES 3.x-only entry points are used.
        surfaceView.setEGLContextClientVersion(2);
        surfaceView.setPreserveEGLContextOnPause(true);
        surfaceView.setRenderer(this);
        surfaceView.setRenderMode(GLSurfaceView.RENDERMODE_CONTINUOUSLY);
        setContentView(surfaceView);

        Log.i(TAG, "MainActivity created, native version = " + nativeVersion());
    }

    // ------------------------------------------------------------------ GLSurfaceView.Renderer

    @Override
    public void onSurfaceCreated(GL10 gl, EGLConfig config) {
        // The game files live in the app's assets; the files the game writes
        // go into the app's own directory.
        nativeReady = nativeInit(getAssets(), getFilesDir().getAbsolutePath());
        lastFrameNanos = 0L;
        Log.i(TAG, "EGL surface created (native initialised = " + nativeReady + ")");
    }

    @Override
    public void onSurfaceChanged(GL10 gl, int width, int height) {
        nativeResize(width, height);
    }

    @Override
    public void onDrawFrame(GL10 gl) {
        final long now = System.nanoTime();
        float deltaSeconds = 0.0f;
        if (lastFrameNanos != 0L) {
            deltaSeconds = (now - lastFrameNanos) / 1_000_000_000.0f;
        }
        lastFrameNanos = now;

        if (nativeReady) {
            nativeRender(deltaSeconds);
        }
    }

    // ------------------------------------------------------------------ Lifecycle

    @Override
    protected void onPause() {
        super.onPause();
        if (surfaceView != null) {
            surfaceView.onPause();
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (surfaceView != null) {
            surfaceView.onResume();
        }
    }

    @Override
    protected void onDestroy() {
        nativeShutdown();
        super.onDestroy();
    }

    // ------------------------------------------------------------------ Input

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        if (nativeReady) {
            nativeTouch(event.getAction(), event.getX(), event.getY());
        }
        return true;
    }

    // ------------------------------------------------------------------ JNI

    private native boolean nativeInit(android.content.res.AssetManager assetManager,
                                      String writableDir);

    private native void nativeResize(int width, int height);

    private native void nativeRender(float deltaSeconds);

    private native void nativeTouch(int action, float x, float y);

    private native String nativeVersion();

    private native void nativeShutdown();
}
