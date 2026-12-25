// native_main.cpp - gameport native engine core.
//
// This file owns the engine state and the frame loop. The native side is initialised from the
// Java activity, receives touch input, runs the PSP game on the emulated processor and draws
// the picture the game produced through the OpenGL ES 2.0 renderer.
//
// Module layout (see README.md next to this file):
//   core/renderer.{h,cpp}    - OpenGL ES 2.0 renderer, shows the game's framebuffer
//   core/egl_context.{h,cpp} - EGL/GLES2 context helpers (the framework's GLSurfaceView owns
//                              the context today; the helpers are available for custom
//                              surfaces / off-screen rendering later)
//   core/asset_loader.{h,cpp}- the PSP's file system, backed by the app's assets
//   core/file_asset_loader.{h,cpp} - the PSP's file system, backed by a plain OS directory
//   core/game_runtime.{h,cpp}- the guest: the module, the processor and the PSP API
//   psp/                     - the PSP itself: memory, the module loader, the processor,
//                              the vector unit, the geometry engine and the API
//   native_main.{h,cpp}      - engine core: state, frame loop, input handling
//   jni_bridge.cpp           - thin JNI layer that forwards Java calls into the engine core

#include "native_main.h"

#include "core/egl_context.h"

#include <android/log.h>

#include <chrono>
#include <cstdio>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace gameport {

namespace {
constexpr const char *kLogTag = "gameport-engine";
constexpr const char *kVersionString = "gameport 0.1.0 (native arm64)";

// The time the guest is allowed to use per frame, and the time it aims
// for. The guest runs as fast as the host allows, but not so fast that
// the screen stops updating.
constexpr double kGuestTargetSeconds = 0.008;
constexpr double kGuestLimitSeconds = 0.020;
constexpr uint64_t kGuestMinimumBudget = 20000;
constexpr uint64_t kGuestMaximumBudget = 4000000;

// The module ELF filename (relative to game data root).
constexpr const char *kModuleAssetName = "eboot.bin";

// The required subtree that must exist for a valid game root.
constexpr const char *kRequiredSubtree = "disc0/PSP_GAME/USRDIR";

// Module container classification.
enum class ModuleKind {
    kMissing,        // No module file found at all.
    kElf,            // Plain ELF (0x7F 'E' 'L' 'F').
    kPspEncrypted,   // ~PSP header (Kirk-encrypted payload).
    kSceEncrypted,   // ~SCE wrapper (contains ~PSP module).
    kUnknown         // Present but unrecognised magic.
};

// Reads the first 8 bytes of a file and classifies the module container.
// Magic values confirmed from tools/decrypt_eboot.sh:
//   ~PSP = 0x7E 0x50 0x53 0x50  (lines 6-8, 163-165, 183-186)
//   ~SCE = 0x7E 0x53 0x43 0x45  (lines 10-12, 160, 167-168)
//   ELF  = 0x7F 0x45 0x4C 0x46  (standard ELF magic)
ModuleKind sniffModule(const std::string &path) {
    FILE *file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return ModuleKind::kMissing;
    }
    uint8_t header[8] = {0};
    const size_t read = std::fread(header, 1, sizeof(header), file);
    std::fclose(file);
    if (read < 4) {
        return ModuleKind::kUnknown;
    }
    // ELF: 0x7F 'E' 'L' 'F'
    if (header[0] == 0x7F && header[1] == 'E' && header[2] == 'L' && header[3] == 'F') {
        return ModuleKind::kElf;
    }
    // ~PSP: 0x7E 'P' 'S' 'P'
    if (header[0] == 0x7E && header[1] == 'P' && header[2] == 'S' && header[3] == 'P') {
        return ModuleKind::kPspEncrypted;
    }
    // ~SCE: 0x7E 'S' 'C' 'E'
    if (header[0] == 0x7E && header[1] == 'S' && header[2] == 'C' && header[3] == 'E') {
        return ModuleKind::kSceEncrypted;
    }
    return ModuleKind::kUnknown;
}

// Case-insensitive search for the module file in the game root.
// Tries exact matches first, then falls back to a directory scan.
std::string findModuleFile(const std::string &root) {
    // Common case variants (in priority order).
    static constexpr const char *kCandidates[] = {
        "eboot.bin", "EBOOT.BIN", "EbOoT.BiN", "EBOOT.bin", "eboot.BIN"
    };
    for (const char *name : kCandidates) {
        std::string candidate = root + "/" + name;
        if (::access(candidate.c_str(), R_OK) == 0) {
            return candidate;
        }
    }
    // Fallback: scan directory for any entry whose lowercase name == "eboot.bin".
    DIR *dir = opendir(root.c_str());
    if (dir != nullptr) {
        struct dirent *entry;
        while ((entry = readdir(dir)) != nullptr) {
            std::string name = entry->d_name;
            if (name.size() == 9) {  // "eboot.bin" length
                bool match = true;
                for (size_t i = 0; i < 9; ++i) {
                    char c = name[i];
                    if (c >= 'A' && c <= 'Z') c = c - 'A' + 'a';
                    if (c != "eboot.bin"[i]) { match = false; break; }
                }
                if (match) {
                    std::string candidate = root + "/" + name;
                    closedir(dir);
                    return candidate;
                }
            }
        }
        closedir(dir);
    }
    return "";
}

// Checks if a candidate root directory is a valid game data root.
// A valid root must contain disc0/PSP_GAME/USRDIR/ AND a readable module file
// (any case variant of eboot.bin). The module's container type is NOT checked
// here; that happens later in initialize() so we can surface a precise error.
bool isValidGameRoot(const std::string &root) {
    if (root.empty()) {
        return false;
    }
    // Check required subtree exists.
    std::string subtreePath = root + "/" + kRequiredSubtree;
    struct stat st;
    if (::stat(subtreePath.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
        return false;
    }
    // Check module file exists and is readable (case-insensitive).
    if (findModuleFile(root).empty()) {
        return false;
    }
    return true;
}

// Resolves the game data root using the four-source priority order.
// Returns the chosen root path, or empty string if none valid.
// Logs the chosen source and any failures.
std::string resolveGameRoot(AAssetManager *manager, const std::string &explicitRoot,
                            const std::string &externalFilesDir) {
    // Source 1: Explicit SAF tree URI (passed from Java as absolute path after import).
    if (!explicitRoot.empty() && isValidGameRoot(explicitRoot)) {
        __android_log_print(ANDROID_LOG_INFO, kLogTag,
                            "game root: %s (source: saf)", explicitRoot.c_str());
        return explicitRoot;
    }

    // Source 2: <externalFilesDir>/game (i.e., /sdcard/Android/data/<appId>/files/game).
    if (!externalFilesDir.empty()) {
        std::string candidate = externalFilesDir + "/game";
        if (isValidGameRoot(candidate)) {
            __android_log_print(ANDROID_LOG_INFO, kLogTag,
                                "game root: %s (source: externalFiles)", candidate.c_str());
            return candidate;
        }
    }

    // Source 3: APK assets (AssetLoader) - validate that assets have the module.
    // The legacy /sdcard/game fallback has been removed (unreliable on Android 10+).
    if (manager != nullptr) {
        // We can't easily check the asset manager for the subtree, but we can
        // try to read the module. AssetLoader::readAsset reads from the root.
        // Note: AssetLoader translates paths with the "game" prefix, so we need
        // to check if the module exists in assets.
        // For now, we'll let the AssetLoader path be the final fallback and
        // the actual validation happens when we try to read the module.
        __android_log_print(ANDROID_LOG_INFO, kLogTag,
                            "game root: assets (source: assets)");
        return "assets";  // Special marker for APK assets
    }

    // No valid source found.
    __android_log_print(ANDROID_LOG_WARN, kLogTag,
                        "game root: none found; checked: explicit=%s, externalFiles=%s/game, assets",
                        explicitRoot.empty() ? "(empty)" : explicitRoot.c_str(),
                        externalFilesDir.empty() ? "(empty)" : externalFilesDir.c_str());
    return "";
}

} // namespace

void Engine::setExplicitGameRoot(const std::string &path) {
    explicitGameRoot_ = path;
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "explicit game root set: %s", path.c_str());
}

bool Engine::hasGameData() const {
    return initialized_ && !resolvedGameRoot_.empty();
}

const std::string &Engine::lastGameDataError() const {
    return lastGameDataError_;
}

const std::string &Engine::resolvedGameRoot() const {
    return resolvedGameRoot_;
}

bool Engine::initialize(AAssetManager *manager, const std::string &writableRoot,
                        const std::string &externalFilesDir) {
    if (initialized_) {
        return true;
    }

    EGLint eglMajor = 0;
    EGLint eglMinor = 0;
    core::egl::queryVersion(&eglMajor, &eglMinor);
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "%s starting (EGL %d.%d)", kVersionString,
                        eglMajor, eglMinor);

    if (!renderer_.initialize()) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "renderer initialisation failed");
        return false;
    }

    // Resolve the game data root using the priority order.
    // externalFilesDir is passed explicitly from Java (Context.getExternalFilesDir(null)).
    resolvedGameRoot_ = resolveGameRoot(manager, explicitGameRoot_, externalFilesDir);

    // Clear any previous error and module metadata.
    lastGameDataError_.clear();
    ebootSize_ = 0;
    ebootPatchBytes_.clear();

    // Create the appropriate file system backend.
    psp::HlePlatform *platform = nullptr;
    bool useFileAssets = false;
    (void)writableRoot;

    if (resolvedGameRoot_ == "assets") {
        // Fallback to APK assets under assets/game/.
        assets_ = std::make_unique<core::AssetLoader>(manager, "game");
        platform = assets_.get();
    } else if (!resolvedGameRoot_.empty()) {
        // Use filesystem-backed loader.
        fileAssets_ = std::make_unique<core::FileAssetLoader>(resolvedGameRoot_);
        platform = fileAssets_.get();
        useFileAssets = true;
    } else {
        // No valid game root found.
        lastGameDataError_ =
            "Game data not found. Place the game's files so that <root>/disc0/PSP_GAME/USRDIR/ "
            "exists and the decrypted module is at <root>/eboot.bin (or EBOOT.BIN, any case).";
        __android_log_print(ANDROID_LOG_WARN, kLogTag, "%s", lastGameDataError_.c_str());
        // Still create AssetLoader so the app doesn't crash; hasGameData() will be false.
        assets_ = std::make_unique<core::AssetLoader>(manager, "game");
        platform = assets_.get();
    }

    // The main module is the decrypted executable.
    std::vector<uint8_t> moduleImage;
    if (useFileAssets) {
        // Find the actual module file (case-insensitive).
        std::string modulePath = findModuleFile(resolvedGameRoot_);
        if (modulePath.empty()) {
            lastGameDataError_ =
                "Module file not found in " + resolvedGameRoot_ + ". Expected eboot.bin (any case).";
            __android_log_print(ANDROID_LOG_ERROR, kLogTag, "%s", lastGameDataError_.c_str());
            return false;
        }
        const size_t slash = modulePath.find_last_of('/');
        const std::string moduleFileName =
            slash == std::string::npos ? modulePath : modulePath.substr(slash + 1);

        // Sniff the module container type.
        ModuleKind kind = sniffModule(modulePath);
        switch (kind) {
            case ModuleKind::kElf: {
                // Valid decrypted ELF - proceed to load using matched case.
                if (!fileAssets_->readAsset(moduleFileName, &moduleImage)) {
                    lastGameDataError_ = "Failed to read module from " + modulePath;
                    __android_log_print(ANDROID_LOG_ERROR, kLogTag, "%s", lastGameDataError_.c_str());
                    return false;
                }
                break;
            }
            case ModuleKind::kPspEncrypted: {
                lastGameDataError_ =
                    "eboot.bin is still encrypted (~PSP container). Decrypt it first: "
                    "tools/decrypt_eboot.sh EBOOT.BIN " + resolvedGameRoot_ + "/eboot.bin";
                __android_log_print(ANDROID_LOG_ERROR, kLogTag, "%s", lastGameDataError_.c_str());
                return false;
            }
            case ModuleKind::kSceEncrypted: {
                lastGameDataError_ =
                    "eboot.bin is still encrypted (~SCE container). Decrypt it first: "
                    "tools/decrypt_eboot.sh EBOOT.BIN " + resolvedGameRoot_ + "/eboot.bin";
                __android_log_print(ANDROID_LOG_ERROR, kLogTag, "%s", lastGameDataError_.c_str());
                return false;
            }
            case ModuleKind::kMissing: {
                lastGameDataError_ = "Module file not found at " + modulePath;
                __android_log_print(ANDROID_LOG_ERROR, kLogTag, "%s", lastGameDataError_.c_str());
                return false;
            }
            case ModuleKind::kUnknown: {
                lastGameDataError_ =
                    "Module at " + modulePath + " has an unrecognised format (not ELF, ~PSP, or ~SCE).";
                __android_log_print(ANDROID_LOG_ERROR, kLogTag, "%s", lastGameDataError_.c_str());
                return false;
            }
        }
    } else {
        // Assets path: we can't easily sniff, but we can try to read.
        // Note: AssetLoader prefixes with "game/", so we use the standard name.
        if (!assets_->readAsset(kModuleAssetName, &moduleImage)) {
            lastGameDataError_ =
                "The game executable (game/" + std::string(kModuleAssetName) + ") is missing from APK assets.";
            __android_log_print(ANDROID_LOG_ERROR, kLogTag, "%s", lastGameDataError_.c_str());
            return false;
        }
        // We could sniff the loaded bytes here too, but for assets we assume
        // the bundled module is a valid decrypted ELF. If it's not, the runtime
        // will fail with its own error.
    }

    ebootSize_ = moduleImage.size();
    constexpr size_t kWorldStartPatchOffset = 0x347600;
    if (moduleImage.size() >= kWorldStartPatchOffset + 4) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%02x%02x%02x%02x",
                      moduleImage[kWorldStartPatchOffset + 0],
                      moduleImage[kWorldStartPatchOffset + 1],
                      moduleImage[kWorldStartPatchOffset + 2],
                      moduleImage[kWorldStartPatchOffset + 3]);
        ebootPatchBytes_ = buf;
    } else {
        ebootPatchBytes_ = "short";
    }
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "eboot size=%zu bytes@0x347600=%s",
                        ebootSize_, ebootPatchBytes_.c_str());

    if (!runtime_.initialize(platform, moduleImage)) {
        lastGameDataError_ = "The game could not be started: " + runtime_.lastError();
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "%s", lastGameDataError_.c_str());
        return false;
    }

    initialized_ = true;
    frameCount_ = 0;
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "engine initialised");
    return true;
}

void Engine::shutdown() {
    if (!initialized_) {
        return;
    }
    renderer_.shutdown();
    assets_.reset();
    fileAssets_.reset();
    initialized_ = false;
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "engine shut down after %llu frames",
                        static_cast<unsigned long long>(frameCount_));
}

void Engine::resize(int width, int height) {
    renderer_.resize(width, height);
}

void Engine::render(float deltaSeconds) {
    if (!initialized_) {
        return;
    }

    // Let the guest run for a while and then show what it drew.
    if (runtime_.ready()) {
        const auto start = std::chrono::steady_clock::now();
        runtime_.runSlice(guestBudget_);
        const auto end = std::chrono::steady_clock::now();
        const double seconds =
            std::chrono::duration_cast<std::chrono::duration<double>>(end - start).count();

        // Keep the guest inside its share of the frame: it gets more time
        // when it uses less, and less when it uses more.
        if (seconds > kGuestLimitSeconds) {
            guestBudget_ = guestBudget_ * 3 / 4;
        } else if (seconds < kGuestTargetSeconds) {
            guestBudget_ = guestBudget_ * 11 / 10;
        }
        if (guestBudget_ < kGuestMinimumBudget) {
            guestBudget_ = kGuestMinimumBudget;
        }
        if (guestBudget_ > kGuestMaximumBudget) {
            guestBudget_ = kGuestMaximumBudget;
        }

        std::vector<uint8_t> pixels;
        runtime_.readFramebuffer(&pixels);
        renderer_.setGuestFramebuffer(pixels, runtime_.displayWidth(),
                                      runtime_.displayHeight());
    }

    renderer_.render(deltaSeconds);
    ++frameCount_;

    if (frameCount_ % 120 == 0) {
        __android_log_print(ANDROID_LOG_INFO, kLogTag, "%s", runtime_.status().c_str());
    }
}

void Engine::onTouch(int action, float x, float y) {
    {
        std::lock_guard<std::mutex> lock(inputMutex_);
        lastTouchAction_ = action;
        lastTouchX_ = x;
        lastTouchY_ = y;
        ++touchCount_;
    }

    __android_log_print(ANDROID_LOG_INFO, kLogTag, "touch action=%d x=%.1f y=%.1f", action, x, y);
}

const char *Engine::version() {
    return kVersionString;
}

Engine &engine() {
    return Engine::instance();
}

} // namespace gameport