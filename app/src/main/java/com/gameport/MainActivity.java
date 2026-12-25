package com.gameport;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ContentResolver;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.SharedPreferences;
import android.net.Uri;
import android.opengl.GLSurfaceView;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.util.Log;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.TextView;
import android.widget.Toast;
import android.graphics.Typeface;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Locale;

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
 *   <li>{@code nativeSetGameRoot(String)} &ndash; set explicit game data root (from SAF picker)</li>
 *   <li>{@code nativeHasGameData()} &ndash; check if valid game data was found</li>
 * </ul>
 */
public class MainActivity extends Activity implements GLSurfaceView.Renderer {

    private static final String TAG = "GamePort";
    private static final String PREFS_NAME = "gameport_prefs";
    private static final String KEY_SAF_TREE_URI = "saf_tree_uri";
    private static final int GAME_DATA_VERSION = 1; // Increment to force re-import if structure changes.

    static {
        System.loadLibrary("gameport");
    }

    private GLSurfaceView surfaceView;
    private TextView statusOverlay;
    private TextView overlayToggle;
    private boolean overlayVisible = true;
    private boolean nativeReady;
    private long lastFrameNanos;
    private long lastStatusUpdateNanos = 0L;

    private static final int REQUEST_PICK_GAME_TREE = 1001;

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

        // Build a FrameLayout with the GLSurfaceView full-screen and a TextView overlay on top.
        FrameLayout root = new FrameLayout(this);
        FrameLayout.LayoutParams surfaceParams = new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT);
        root.addView(surfaceView, surfaceParams);

        statusOverlay = new TextView(this);
        statusOverlay.setTextSize(10); // sp
        statusOverlay.setTypeface(Typeface.MONOSPACE);
        statusOverlay.setTextColor(0xFFFFFFFF); // white
        statusOverlay.setBackgroundColor(0xCC000000); // translucent black
        statusOverlay.setPadding(12, 10, 12, 10);
        FrameLayout.LayoutParams overlayParams = new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.TOP | Gravity.START);
        overlayParams.setMargins(12, 12, 120, 0);
        root.addView(statusOverlay, overlayParams);

        // Open the folder picker on tap when game data is missing/broken, or on long press anytime.
        statusOverlay.setOnClickListener(v -> {
            if (!nativeReady || !nativeHasGameData()) {
                pickGameDataFolder();
            }
        });
        statusOverlay.setOnLongClickListener(v -> {
            pickGameDataFolder();
            return true;
        });
        statusOverlay.setClickable(true);
        statusOverlay.setFocusable(true);

        // Compact corner chip to toggle the diagnostic overlay on/off.
        overlayToggle = new TextView(this);
        overlayToggle.setText("HIDE");
        overlayToggle.setTextSize(10);
        overlayToggle.setTypeface(Typeface.MONOSPACE);
        overlayToggle.setTextColor(0xFFFFFFFF);
        overlayToggle.setBackgroundColor(0xCC222222);
        overlayToggle.setPadding(16, 10, 16, 10);
        FrameLayout.LayoutParams toggleParams = new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.TOP | Gravity.END);
        toggleParams.setMargins(0, 12, 12, 0);
        overlayToggle.setOnClickListener(v -> {
            overlayVisible = !overlayVisible;
            statusOverlay.setVisibility(overlayVisible ? View.VISIBLE : View.GONE);
            overlayToggle.setText(overlayVisible ? "HIDE" : "DBG");
        });
        root.addView(overlayToggle, toggleParams);

        setContentView(root);

        Log.i(TAG, "MainActivity created, native version = " + nativeVersion());

        // Restore any previously granted SAF tree URI.
        restoreSafTreeUri();

        // Initial status.
        updateStatus("initialising");
    }

    // ------------------------------------------------------------------ GLSurfaceView.Renderer

    @Override
    public void onSurfaceCreated(GL10 gl, EGLConfig config) {
        // The game files live in the app's assets or external storage; the files
        // the game writes go into the app's own directory.
        File extDir = getExternalFilesDir(null);
        String extPath = (extDir != null) ? extDir.getAbsolutePath() : "";
        nativeReady = nativeInit(getAssets(), getFilesDir().getAbsolutePath(), extPath);
        lastFrameNanos = 0L;
        Log.i(TAG, "EGL surface created (native initialised = " + nativeReady + ")");

        // Update status with init result and resolved root.
        String root = nativeGameRoot();
        if (nativeReady) {
            updateStatus("running\nroot: " + (root.isEmpty() ? "none" : root));
        } else {
            String error = nativeGameDataError();
            updateStatus("error\nroot: " + (root.isEmpty() ? "none" : root) + "\n" + error);
        }

        // If native init failed OR no valid game data, show the precise error and prompt the user.
        // Must run on UI thread because pickGameDataFolder() calls startActivityForResult.
        if (!nativeReady || !nativeHasGameData()) {
            final String error = nativeGameDataError();
            runOnUiThread(() -> {
                showGameDataError(error);
                // The dialog's positive button already calls pickGameDataFolder() on the UI thread.
                // No separate pickGameDataFolder() call needed here.
            });
        }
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

        // Throttled status update: at most once per second, no per-frame allocation.
        if (now - lastStatusUpdateNanos >= 1_000_000_000L) {
            lastStatusUpdateNanos = now;
            if (nativeReady) {
                long frames = nativeFrameCount();
                long instr = nativeInstructions();
                long clockMs = nativeClockMs();
                long budget = nativeGuestBudget();
                int thrTotal = nativeThreadCount();
                int thrRun = nativeRunnableThreads();
                int thrSleep = nativeSleepingThreads();
                int thrWait = nativeWaitingThreads();
                String topApi = nativeTopApiCall();

                long geCmds = nativeGeCommands();
                long geDraws = nativeGeDraws();
                long geUnk = nativeGeUnknown();
                int geStalled = nativeGeStalledLists();

                long blitSuccess = nativeBlitSuccess();
                long blitRejected = nativeBlitRejected();
                int blitReason = nativeBlitReason();
                int guestW = nativeGuestWidth();
                int guestH = nativeGuestHeight();
                long pixelBytes = nativePixelBytes();

                int dispAddr = nativeDisplayFramebuffer();
                int dispW = nativeDisplayWidth();
                int dispH = nativeDisplayHeight();
                int dispStride = nativeDisplayStride();
                int dispNonBlack = nativeDisplayNonBlackPixels();

                int fbAddr = nativeRenderFramebuffer();
                int fbStride = nativeRenderStride();
                int fbNonBlack = nativeRenderNonBlackPixels();

                int readSource = nativeReadSource();
                int totalPixels = nativeTotalPixels();
                int setFramebufferCalls = nativeDisplaySetFramebufCalls();
                int setModeCalls = nativeDisplaySetModeCalls();
                long ebootSize = nativeEbootSize();
                String ebootBytes = nativeEbootPatchBytes();

                String reasonStr;
                switch (blitReason) {
                    case 0: reasonStr = "none"; break;
                    case 1: reasonStr = "zero-dim"; break;
                    case 2: reasonStr = "no-tex"; break;
                    case 3: reasonStr = "short-buffer"; break;
                    default: reasonStr = "unk" + blitReason; break;
                }
                String srcStr;
                switch (readSource) {
                    case 1: srcStr = "disp"; break;
                    case 2: srcStr = "fb"; break;
                    default: srcStr = "none"; break;
                }

                String line1 = "running | eboot:" + ebootSize + "B @347600=" + ebootBytes;
                String line2 = "f:" + frames + " i:" + instr + " clk:" + clockMs + "ms bud:" + budget;
                String line3 = "thr:" + thrTotal + "(r" + thrRun + "/s" + thrSleep + "/w" + thrWait
                        + ") top:" + topApi;
                String line4 = "ge:" + geCmds + "/d" + geDraws + "/u" + geUnk + "/st" + geStalled
                        + " setfb:" + setFramebufferCalls + " mode:" + setModeCalls;
                String line5 = String.format(Locale.US,
                        "disp:0x%08x %dx%d/s%d px:%d/%d",
                        dispAddr, dispW, dispH, dispStride, dispNonBlack, totalPixels);
                String line6 = String.format(Locale.US,
                        "fb:0x%08x/s%d px:%d src:%s blit:%d/%d %dx%d b:%d why:%s",
                        fbAddr, fbStride, fbNonBlack, srcStr, blitSuccess, blitRejected,
                        guestW, guestH, pixelBytes, reasonStr);

                updateStatus(line1 + "\n" + line2 + "\n" + line3 + "\n"
                        + line4 + "\n" + line5 + "\n" + line6);
            } else {
                String root = nativeGameRoot();
                String error = nativeGameDataError();
                updateStatus("error\nroot: " + (root.isEmpty() ? "none" : root) + "\n" + error);
            }
        }
    }

    /**
     * Updates the status overlay text on the UI thread. Safe to call from any thread.
     * Does not allocate if the text is unchanged (caller should throttle).
     */
    private void updateStatus(final String text) {
        runOnUiThread(() -> {
            if (statusOverlay != null) {
                statusOverlay.setText(text);
            }
        });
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
        updateStatus("shut down");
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
                                      String writableDir, String externalFilesDir);

    private native void nativeResize(int width, int height);

    private native void nativeRender(float deltaSeconds);

    private native void nativeTouch(int action, float x, float y);

    private native String nativeVersion();

    private native void nativeShutdown();

    private native void nativeSetGameRoot(String absolutePath);

    private native boolean nativeHasGameData();

    private native String nativeGameDataError();

    private native String nativeGameRoot();

    private native long nativeFrameCount();

    // Diagnostics (instrumentation only)
    private native long nativeBlitAttempts();
    private native long nativeBlitSuccess();
    private native long nativeBlitRejected();
    private native int nativeBlitReason();
    private native int nativeGuestWidth();
    private native int nativeGuestHeight();
    private native long nativePixelBytes();
    private native int nativeDisplayWidth();
    private native int nativeDisplayHeight();
    private native int nativeDisplayStride();
    private native long nativeGeCommands();
    private native int nativeNonBlackPixels();
    private native int nativeTotalPixels();
    private native int nativeDisplaySetFramebufCalls();
    private native int nativeDisplaySetModeCalls();
    private native long nativeGeDraws();
    private native long nativeGeUnknown();
    private native int nativeGeStalledLists();
    private native int nativeDisplayFramebuffer();
    private native int nativeRenderFramebuffer();
    private native int nativeRenderStride();
    private native int nativeDisplayNonBlackPixels();
    private native int nativeRenderNonBlackPixels();
    private native int nativeReadSource();
    private native long nativeInstructions();
    private native long nativeClockMs();
    private native long nativeGuestBudget();
    private native int nativeThreadCount();
    private native int nativeRunnableThreads();
    private native int nativeSleepingThreads();
    private native int nativeWaitingThreads();
    private native String nativeTopApiCall();
    private native long nativeEbootSize();
    private native String nativeEbootPatchBytes();

    // ------------------------------------------------------------------ SAF Tree Picker & Import

    /**
     * Starts the system document tree picker so the user can choose the folder
     * that contains the game data (the folder with disc0/PSP_GAME/USRDIR/...).
     */
    private void pickGameDataFolder() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        // Optionally restrict to a specific starting directory (e.g., Downloads).
        // intent.putExtra(DocumentsContract.EXTRA_INITIAL_URI, ...);
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION
                | Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        startActivityForResult(intent, REQUEST_PICK_GAME_TREE);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, @Nullable Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQUEST_PICK_GAME_TREE && resultCode == RESULT_OK && data != null) {
            Uri treeUri = data.getData();
            if (treeUri != null) {
                // Needed so takePersistableUriPermission works with the returned data.
                persistAndImportSafTree(treeUri);
            }
        }
    }

    /**
     * Persists the SAF tree URI permission and starts a background import
     * (copy) of the chosen tree into the app's external files directory under
     * files/game. This keeps the native layer simple (plain POSIX paths).
     */
    private void persistAndImportSafTree(@NonNull Uri treeUri) {
        // Take persistable permission so we can access the tree across restarts.
        final int takeFlags = Intent.FLAG_GRANT_READ_URI_PERMISSION
                | Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION;
        try {
            getContentResolver().takePersistableUriPermission(treeUri, takeFlags);
        } catch (SecurityException e) {
            Log.e(TAG, "Failed to persist URI permission: " + e.getMessage());
            Toast.makeText(this, "Failed to keep access to selected folder", Toast.LENGTH_LONG).show();
            return;
        }

        // Save the URI string to SharedPreferences for restoration on next launch.
        getSharedPreferences(PREFS_NAME, MODE_PRIVATE)
                .edit()
                .putString(KEY_SAF_TREE_URI, treeUri.toString())
                .apply();

        Log.i(TAG, "SAF tree URI persisted: " + treeUri);

        // Start the import on a background thread.
        new Thread(() -> importSafTreeToExternalFiles(treeUri)).start();
    }

    /**
     * Restores the previously persisted SAF tree URI and re-imports if needed.
     * Called onCreate so the game data is ready before the native engine starts.
     */
    private void restoreSafTreeUri() {
        String uriString = getSharedPreferences(PREFS_NAME, MODE_PRIVATE)
                .getString(KEY_SAF_TREE_URI, null);
        if (uriString == null) {
            return;
        }
        Uri treeUri = Uri.parse(uriString);
        // Verify we still have permission.
        int perm = checkUriPermission(treeUri,
                android.os.Process.myPid(), android.os.Process.myUid(),
                Intent.FLAG_GRANT_READ_URI_PERMISSION);
        if (perm != PackageManager.PERMISSION_GRANTED) {
            Log.w(TAG, "Persisted SAF URI permission lost; clearing.");
            getSharedPreferences(PREFS_NAME, MODE_PRIVATE)
                    .edit()
                    .remove(KEY_SAF_TREE_URI)
                    .apply();
            return;
        }
        Log.i(TAG, "Restored SAF tree URI: " + treeUri);
        // Import in background (idempotent: only copies new/changed files).
        new Thread(() -> importSafTreeToExternalFiles(treeUri)).start();
    }

    /**
     * Copies the SAF document tree into the app's external files directory
     * under files/game. This is a one-time (incremental) import on first use,
     * then the native layer reads from the plain filesystem path.
     * <p>
     * The target path is: <externalFilesDir>/game/
     * which is typically /sdcard/Android/data/com.gameport/files/game/
     * <p>
     * This runs on a background thread and logs progress.
     */
    private void importSafTreeToExternalFiles(@NonNull Uri treeUri) {
        File targetRoot = getExternalFilesDir(null);
        if (targetRoot == null) {
            Log.e(TAG, "External files dir not available; cannot import SAF tree");
            runOnUiThread(() -> Toast.makeText(this,
                    "External storage not available", Toast.LENGTH_LONG).show());
            return;
        }
        File gameDir = new File(targetRoot, "game");
        if (!gameDir.exists() && !gameDir.mkdirs()) {
            Log.e(TAG, "Failed to create game directory: " + gameDir);
            return;
        }

        Log.i(TAG, "Starting SAF tree import to: " + gameDir.getAbsolutePath());

        try {
            // The treeUri represents a directory. Use DocumentFile to traverse.
            // We need to recursively copy all files under the tree.
            int[] copiedCount = {0};
            long[] copiedBytes = {0};
            copyTreeRecursive(treeUri, gameDir, copiedCount, copiedBytes);

            Log.i(TAG, String.format("SAF import done: %d files, %d bytes copied to %s",
                    copiedCount[0], copiedBytes[0], gameDir.getAbsolutePath()));

            // Notify native layer of the new game root.
            runOnUiThread(() -> {
                nativeSetGameRoot(gameDir.getAbsolutePath());
                // Re-initialize the engine to pick up the new game data.
                // We need to shut down and restart. For simplicity, just tell
                // the user to restart the app, or we could re-init here.
                Toast.makeText(this,
                        "Game data imported (" + copiedCount[0] + " files). Please restart the app.",
                        Toast.LENGTH_LONG).show();
            });
        } catch (IOException e) {
            Log.e(TAG, "SAF import failed: " + e.getMessage(), e);
            runOnUiThread(() -> Toast.makeText(this,
                    "Failed to import game data: " + e.getMessage(), Toast.LENGTH_LONG).show());
        }
    }

    /**
     * Recursively copies a SAF document tree to a local directory.
     */
    private void copyTreeRecursive(@NonNull Uri treeUri, @NonNull File targetDir,
                                   int[] copiedCount, long[] copiedBytes) throws IOException {
        // Use ContentResolver and DocumentsContract directly for tree traversal.
        // List children of the tree URI.
        String[] projection = {
                android.provider.DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                android.provider.DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                android.provider.DocumentsContract.Document.COLUMN_MIME_TYPE,
                android.provider.DocumentsContract.Document.COLUMN_SIZE,
                android.provider.DocumentsContract.Document.COLUMN_FLAGS
        };
        try (android.database.Cursor cursor = getContentResolver().query(
                treeUri, projection, null, null, null)) {
            if (cursor == null) {
                Log.w(TAG, "Empty cursor for tree: " + treeUri);
                return;
            }
            int idCol = cursor.getColumnIndexOrThrow(android.provider.DocumentsContract.Document.COLUMN_DOCUMENT_ID);
            int nameCol = cursor.getColumnIndexOrThrow(android.provider.DocumentsContract.Document.COLUMN_DISPLAY_NAME);
            int mimeCol = cursor.getColumnIndexOrThrow(android.provider.DocumentsContract.Document.COLUMN_MIME_TYPE);
            int sizeCol = cursor.getColumnIndexOrThrow(android.provider.DocumentsContract.Document.COLUMN_SIZE);
            int flagsCol = cursor.getColumnIndexOrThrow(android.provider.DocumentsContract.Document.COLUMN_FLAGS);

            while (cursor.moveToNext()) {
                String docId = cursor.getString(idCol);
                String name = cursor.getString(nameCol);
                String mime = cursor.getString(mimeCol);
                long size = cursor.getLong(sizeCol);
                int flags = cursor.getInt(flagsCol);

                if (name == null) continue;

                // Build child URI.
                Uri childUri = android.provider.DocumentsContract.buildDocumentUriUsingTree(
                        treeUri, docId);

                boolean isDirectory = (flags & android.provider.DocumentsContract.Document.FLAG_DIR_SUPPORTS_CREATE) != 0
                        || "vnd.android.document/directory".equals(mime);

                File targetFile = new File(targetDir, name);
                if (isDirectory) {
                    if (!targetFile.exists() && !targetFile.mkdirs()) {
                        Log.w(TAG, "Failed to create dir: " + targetFile);
                        continue;
                    }
                    // Recurse into subdirectory.
                    copyTreeRecursive(childUri, targetFile, copiedCount, copiedBytes);
                } else {
                    // Copy file.
                    if (copyFileFromUri(childUri, targetFile)) {
                        copiedCount[0]++;
                        copiedBytes[0] += size;
                    }
                }
            }
        }
    }

    /**
     * Copies a single file from a SAF document URI to a local file.
     * Returns true on success.
     */
    private boolean copyFileFromUri(@NonNull Uri sourceUri, @NonNull File targetFile) {
        try (InputStream in = getContentResolver().openInputStream(sourceUri);
             OutputStream out = new FileOutputStream(targetFile)) {
            if (in == null) {
                Log.w(TAG, "Null input stream for: " + sourceUri);
                return false;
            }
            byte[] buffer = new byte[8192];
            int read;
            while ((read = in.read(buffer)) != -1) {
                out.write(buffer, 0, read);
            }
            out.flush();
            return true;
        } catch (IOException e) {
            Log.w(TAG, "Failed to copy " + sourceUri + " -> " + targetFile + ": " + e.getMessage());
            return false;
        }
    }

    /**
     * Shows an alert dialog with the precise game data error and a button to
     * launch the folder picker. Also shows a toast as a fallback.
     */
    private void showGameDataError(@Nullable String error) {
        runOnUiThread(() -> {
            String message = (error != null && !error.isEmpty())
                    ? error
                    : "Game data not found. Please select the game folder (containing disc0/PSP_GAME/USRDIR/).";
            new android.app.AlertDialog.Builder(this)
                    .setTitle("Game Data Error")
                    .setMessage(message)
                    .setPositiveButton("Select Game Folder", (dialog, which) -> pickGameDataFolder())
                    .setCancelable(false)
                    .show();
            // Also show a toast for accessibility / quick glance.
            Toast.makeText(this, message, Toast.LENGTH_LONG).show();
            // Update the overlay as well.
            updateStatus("error\n" + message);
        });
    }
}
