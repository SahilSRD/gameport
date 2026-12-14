// asset_loader.cpp - the PSP's file system, served from the assets in the APK.
//
// The game reaches its files through the PSP's IoFileMgr APIs, which the HLE
// layer forwards to this class. The files themselves are the extracted UMD
// tree, staged by tools/build_assets.py into app/src/main/assets/game/ and
// read back through the framework's AssetManager.
//
// The device prefixes all point at the same tree:
//
//   disc0:/PSP_GAME/USRDIR/JADE_PSP.INI
//       -> assets/game/disc0/PSP_GAME/USRDIR/JADE_PSP.INI
//
// An APK is read only, so the calls that would change the file system fail
// with the PSP's read-only error, and every file starts at sector zero
// because there is no disc image behind the assets.

#include "asset_loader.h"

#include <android/log.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>

#if defined(__ANDROID__) && __ANDROID_API__ >= 26
#include <aaudio/AAudio.h>
#include <android/api-level.h>
#endif

namespace gameport {
namespace core {

namespace {

constexpr const char *kLogTag = "gameport-hle";

// The PSP's seek origins. They are the same values as the C library's, but
// the guest passes them as plain numbers, so they are mapped explicitly.
constexpr int kSeekSet = 0;
constexpr int kSeekCur = 1;
constexpr int kSeekEnd = 2;

// The device prefixes the game uses. All of them show the same tree, so
// they all resolve to the "disc0" subtree of the assets.
constexpr const char *kDevicePrefixes[] = {"disc0:", "ms0:", "umd:", "umd1:"};

// True when the directory has at least one entry.
//
// The asset manager always hands out a handle for a directory, even when
// the path is not in the APK: a package stores files, and the manager
// infers the directories from them, so a directory exists when it holds
// an entry. The iteration is rewound, so the caller still sees the
// entries from the first one.
bool hasEntries(AAssetDir *dir) {
    if (dir == nullptr) {
        return false;
    }
    const char *first = AAssetDir_getNextFileName(dir);
    if (first == nullptr) {
        return false;
    }
    AAssetDir_rewind(dir);
    return true;
}

} // namespace

AssetLoader::AssetLoader(AAssetManager *manager, std::string root)
    : manager_(manager), root_(std::move(root)) {
    // The root is the folder of the assets inside the APK ("game"). A
    // trailing slash would show up in every path the loader builds.
    while (!root_.empty() && root_.back() == '/') {
        root_.pop_back();
    }
}

AssetLoader::~AssetLoader() {
    // The guest may leave files open when it stops, so the handles that are
    // still open are closed here.
    for (AAsset *asset : files_) {
        if (asset != nullptr) {
            AAsset_close(asset);
        }
    }
    files_.clear();
    for (DirHandle &handle : dirs_) {
        if (handle.dir != nullptr) {
            AAssetDir_close(handle.dir);
        }
    }
    dirs_.clear();

#if defined(__ANDROID__) && __ANDROID_API__ >= 26
    // Clean up AAudio stream and builder.
    if (audioStream_ != nullptr) {
        AAudioStream_requestStop(audioStream_);
        AAudioStream_close(audioStream_);
        audioStream_ = nullptr;
    }
    if (audioBuilder_ != nullptr) {
        AAudioStreamBuilder_delete(audioBuilder_);
        audioBuilder_ = nullptr;
    }
#endif
}

std::string AssetLoader::translate(const std::string &path) const {
    // The prefix selects the device; the tree behind every device is the
    // same, so the prefix only decides which subtree is used.
    std::string relative = path;
    for (const char *prefix : kDevicePrefixes) {
        const size_t length = std::strlen(prefix);
        if (relative.compare(0, length, prefix) == 0) {
            relative = relative.substr(length);
            break;
        }
    }
    while (!relative.empty() && relative[0] == '/') {
        relative.erase(0, 1);
    }
    if (root_.empty()) {
        return "disc0/" + relative;
    }
    return root_ + "/disc0/" + relative;
}

bool AssetLoader::readAsset(const std::string &assetPath,
                            std::vector<uint8_t> *out) {
    // The path is relative to the assets root, so "eboot.bin" means
    // "game/eboot.bin" in the APK. The disc tree is not involved: this is
    // how the decrypted module is read, which is not a file the game sees.
    std::string full = root_.empty() ? assetPath : root_ + "/" + assetPath;
    AAsset *asset = AAssetManager_open(manager_, full.c_str(), AASSET_MODE_BUFFER);
    if (asset == nullptr) {
        return false;
    }
    const off_t length = AAsset_getLength(asset);
    out->resize(static_cast<size_t>(length));
    size_t done = 0;
    while (done < out->size()) {
        const int got = AAsset_read(asset, out->data() + done,
                                    out->size() - done);
        if (got <= 0) {
            break;
        }
        done += static_cast<size_t>(got);
    }
    AAsset_close(asset);
    return done == out->size();
}

void AssetLoader::fillTime(psp::IoDateTime *out) {
    // An APK carries no timestamps per file, and the PSP's timestamps are
    // only used to decide whether a cached copy is stale. The current time
    // is the safest stand-in: it makes every file look freshly written, so
    // nothing is ever served from a stale cache.
    const std::time_t now = std::time(nullptr);
    struct tm parts;
    if (localtime_r(&now, &parts) == nullptr) {
        return;
    }
    out->year = static_cast<psp::s16>(parts.tm_year + 1900);
    out->month = static_cast<psp::s16>(parts.tm_mon + 1);
    out->day = static_cast<psp::s16>(parts.tm_mday);
    out->hour = static_cast<psp::s16>(parts.tm_hour);
    out->minute = static_cast<psp::s16>(parts.tm_min);
    out->second = static_cast<psp::s16>(parts.tm_sec);
    out->microsecond = 0;
}

bool AssetLoader::fillStat(const std::string &assetPath, psp::IoStat *out) const {
    // The asset manager has no stat call: a path is a file when it can be
    // opened and a directory when it has entries in the asset tree.
    AAsset *asset = AAssetManager_open(manager_, assetPath.c_str(), AASSET_MODE_UNKNOWN);
    if (asset != nullptr) {
        const off_t length = AAsset_getLength(asset);
        AAsset_close(asset);
        out->mode = 0x2000u;
        out->attr = 0x20u;
        out->size = length > 0 ? static_cast<psp::u64>(length) : 0;
        fillTime(&out->cTime);
        fillTime(&out->aTime);
        fillTime(&out->mTime);
        return true;
    }

    AAssetDir *dir = AAssetManager_openDir(manager_, assetPath.c_str());
    if (dir == nullptr) {
        return false;
    }
    const bool exists = hasEntries(dir);
    AAssetDir_close(dir);
    if (!exists) {
        // The path is not in the APK at all.
        return false;
    }
    out->mode = 0x1000u;
    out->attr = 0x10u;
    // A directory has no length of its own.
    out->size = 0;
    fillTime(&out->cTime);
    fillTime(&out->aTime);
    fillTime(&out->mTime);
    return true;
}

void AssetLoader::log(const std::string &text) {
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "%s", text.c_str());
}

int AssetLoader::open(const std::string &path, psp::u32 flags, psp::u32 mode) {
    (void)mode;
    const std::string assetPath = translate(path);
    // The assets are read only, so the write flags cannot be honoured. The
    // file is still opened, and the write itself reports the read-only
    // error, which tells the guest what went wrong.
    AAsset *asset = AAssetManager_open(manager_, assetPath.c_str(), AASSET_MODE_RANDOM);
    if (asset == nullptr) {
        log("file: open(\"" + path + "\") failed");
        // The guest expects a PSP error code here, not the host test's
        // plain -1: the file is simply not in the APK.
        return static_cast<int>(psp::kPspErrorNoSuchFile);
    }
    // The access mode sits in the two lowest bits of the flags: 1 for
    // reading, 2 for writing and 3 for both.
    const psp::u32 access = flags & 0x0003u;
    if (access == psp::kIoWrite || access == psp::kIoReadWrite) {
        log("file: open(\"" + path + "\") asked for write access on a read-only asset");
    }
    files_.push_back(asset);
    const int handle = static_cast<int>(files_.size()) - 1;
    log("file: open(\"" + path + "\") -> " + std::to_string(handle));
    return handle;
}

int AssetLoader::close(int fd) {
    if (fd < 0 || fd >= static_cast<int>(files_.size()) || files_[fd] == nullptr) {
        return static_cast<int>(psp::kPspErrorInvalidHandle);
    }
    AAsset_close(files_[fd]);
    files_[fd] = nullptr;
    return 0;
}

psp::s32 AssetLoader::read(int fd, void *buffer, psp::u32 size) {
    if (fd < 0 || fd >= static_cast<int>(files_.size()) || files_[fd] == nullptr) {
        return static_cast<psp::s32>(psp::kPspErrorInvalidHandle);
    }
    const int count = AAsset_read(files_[fd], buffer, size);
    return count < 0 ? static_cast<psp::s32>(psp::kPspErrorInvalidArgument)
                     : static_cast<psp::s32>(count);
}

psp::s32 AssetLoader::write(int fd, const void *buffer, psp::u32 size) {
    (void)buffer;
    (void)size;
    if (fd < 0 || fd >= static_cast<int>(files_.size()) || files_[fd] == nullptr) {
        return static_cast<psp::s32>(psp::kPspErrorInvalidHandle);
    }
    // The assets live inside the APK and cannot be changed.
    return static_cast<psp::s32>(psp::kPspErrorReadOnly);
}

psp::s32 AssetLoader::seek(int fd, psp::s64 offset, psp::u32 whence) {
    if (fd < 0 || fd >= static_cast<int>(files_.size()) || files_[fd] == nullptr) {
        return static_cast<psp::s32>(psp::kPspErrorInvalidHandle);
    }
    int origin = SEEK_SET;
    if (whence == kSeekCur) {
        origin = SEEK_CUR;
    } else if (whence == kSeekEnd) {
        origin = SEEK_END;
    } else if (whence != kSeekSet) {
        // The guest only uses the three standard origins; anything else is
        // treated as the start of the file.
        origin = SEEK_SET;
    }
    const off_t position = AAsset_seek(files_[fd], static_cast<off_t>(offset), origin);
    return position < 0 ? static_cast<psp::s32>(psp::kPspErrorInvalidArgument)
                        : static_cast<psp::s32>(position);
}

int AssetLoader::stat(const std::string &path, psp::IoStat *out) {
    const std::string assetPath = translate(path);
    if (!fillStat(assetPath, out)) {
        log("file: stat(\"" + path + "\") failed");
        return static_cast<int>(psp::kPspErrorNoSuchFile);
    }
    return 0;
}

int AssetLoader::mkdir(const std::string &path) {
    log("file: mkdir(\"" + path + "\") refused: the assets are read-only");
    return static_cast<int>(psp::kPspErrorReadOnly);
}

int AssetLoader::rmdir(const std::string &path) {
    log("file: rmdir(\"" + path + "\") refused: the assets are read-only");
    return static_cast<int>(psp::kPspErrorReadOnly);
}

int AssetLoader::remove(const std::string &path) {
    log("file: remove(\"" + path + "\") refused: the assets are read-only");
    return static_cast<int>(psp::kPspErrorReadOnly);
}

int AssetLoader::rename(const std::string &from, const std::string &to) {
    log("file: rename(\"" + from + "\" -> \"" + to + "\") refused: the assets are read-only");
    return static_cast<int>(psp::kPspErrorReadOnly);
}

int AssetLoader::dopen(const std::string &path) {
    const std::string assetPath = translate(path);
    AAssetDir *dir = AAssetManager_openDir(manager_, assetPath.c_str());
    if (dir == nullptr) {
        log("file: dopen(\"" + path + "\") failed");
        return static_cast<int>(psp::kPspErrorNoSuchFile);
    }
    // The asset manager hands out a handle even for a path that is not in
    // the APK, so the entries decide whether the directory is there.
    if (!hasEntries(dir)) {
        AAssetDir_close(dir);
        log("file: dopen(\"" + path + "\") failed: the path is not in the assets");
        return static_cast<int>(psp::kPspErrorNoSuchFile);
    }
    dirs_.push_back(DirHandle{dir, assetPath});
    const int handle = static_cast<int>(dirs_.size()) - 1;
    log("file: dopen(\"" + path + "\") -> " + std::to_string(handle));
    return handle;
}

int AssetLoader::dread(int fd, psp::IoDirent *entry) {
    if (fd < 0 || fd >= static_cast<int>(dirs_.size()) || dirs_[fd].dir == nullptr) {
        return static_cast<int>(psp::kPspErrorInvalidHandle);
    }
    // The asset manager hands out the names of the directory's entries; a
    // file is named by its own name and a subdirectory by its name in the
    // directory that was opened.
    const char *name = AAssetDir_getNextFileName(dirs_[fd].dir);
    if (name == nullptr) {
        return static_cast<int>(psp::kPspErrorNotFound);
    }
    std::memset(entry, 0, sizeof(*entry));
    // The PSP's name field is 256 bytes and has to stay NUL terminated.
    const size_t length = std::strlen(name);
    if (length >= sizeof(entry->name)) {
        std::memcpy(entry->name, name, sizeof(entry->name) - 1);
    } else {
        std::memcpy(entry->name, name, length);
    }
    entry->name[sizeof(entry->name) - 1] = '\0';

    // The entry is described like a stat of the file it names. A name
    // that cannot be opened is a subdirectory, because the asset manager
    // infers the directories from the files.
    const std::string childPath = dirs_[fd].path + "/" + entry->name;
    if (!fillStat(childPath, &entry->stat)) {
        // The name came out of the directory, so the entry exists; if it
        // cannot be described it is still reported as a plain file.
        entry->stat.mode = 0x2000u;
        entry->stat.attr = 0x20u;
        fillTime(&entry->stat.cTime);
        fillTime(&entry->stat.aTime);
        fillTime(&entry->stat.mTime);
    }
    return 0;
}

int AssetLoader::dclose(int fd) {
    if (fd < 0 || fd >= static_cast<int>(dirs_.size()) || dirs_[fd].dir == nullptr) {
        return static_cast<int>(psp::kPspErrorInvalidHandle);
    }
    AAssetDir_close(dirs_[fd].dir);
    dirs_[fd].dir = nullptr;
    return 0;
}

psp::s64 AssetLoader::time() {
    return static_cast<psp::s64>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
}

psp::u32 AssetLoader::ticks() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<psp::u32>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

bool AssetLoader::fileInfo(int fd, psp::u32 *startSector, psp::u64 *size) {
    if (fd < 0 || fd >= static_cast<int>(files_.size()) || files_[fd] == nullptr) {
        return false;
    }
    // There is no disc image behind the assets, so every file starts at
    // sector zero. The guest only uses the sector as the base of the
    // offsets it reads from the sound packages, which works out the same
    // way as long as the sector is the same for the file and the offsets.
    *startSector = 0;
    const off_t length = AAsset_getLength(files_[fd]);
    *size = length > 0 ? static_cast<psp::u64>(length) : 0;
    return true;
}

void AssetLoader::ensureAudioStream(psp::u32 sampleRate) {
#if defined(__ANDROID__) && __ANDROID_API__ >= 26
    if (audioStarted_ || audioFailed_) {
        return;
    }
    // Runtime guard: device may be older than the compile-time API level.
    if (android_get_device_api_level() < 26) {
        if (!audioFailed_) {
            __android_log_print(ANDROID_LOG_WARN, kLogTag,
                                "audio: AAudio requires API 26 (device is %d); output disabled",
                                android_get_device_api_level());
        }
        audioFailed_ = true;
        return;
    }

    aaudio_result_t result = AAudio_createStreamBuilder(&audioBuilder_);
    if (result != AAUDIO_OK) {
        __android_log_print(ANDROID_LOG_WARN, kLogTag,
                            "audio: AAudio_createStreamBuilder failed: %s",
                            AAudio_convertResultToText(result));
        audioFailed_ = true;
        return;
    }
    AAudioStreamBuilder_setFormat(audioBuilder_, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setChannelCount(audioBuilder_, 2); // stereo
    AAudioStreamBuilder_setSampleRate(audioBuilder_, static_cast<int32_t>(sampleRate));
    AAudioStreamBuilder_setDirection(audioBuilder_, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setPerformanceMode(audioBuilder_, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setSharingMode(audioBuilder_, AAUDIO_SHARING_MODE_SHARED);
    // Set buffer capacity to ~4x a typical block (e.g., 4096 frames) to reduce
    // underruns. The guest thread may block briefly on write; this is acceptable
    // because the write timeout is bounded by the buffer's own duration.
    AAudioStreamBuilder_setBufferCapacityInFrames(audioBuilder_, 16384);

    result = AAudioStreamBuilder_openStream(audioBuilder_, &audioStream_);
    if (result != AAUDIO_OK) {
        __android_log_print(ANDROID_LOG_WARN, kLogTag,
                            "audio: AAudioStreamBuilder_openStream failed: %s",
                            AAudio_convertResultToText(result));
        AAudioStreamBuilder_delete(audioBuilder_);
        audioBuilder_ = nullptr;
        audioFailed_ = true;
        return;
    }

    result = AAudioStream_requestStart(audioStream_);
    if (result != AAUDIO_OK) {
        __android_log_print(ANDROID_LOG_WARN, kLogTag,
                            "audio: AAudioStream_requestStart failed: %s",
                            AAudio_convertResultToText(result));
        AAudioStream_close(audioStream_);
        audioStream_ = nullptr;
        AAudioStreamBuilder_delete(audioBuilder_);
        audioBuilder_ = nullptr;
        audioFailed_ = true;
        return;
    }

    audioRate_ = static_cast<int32_t>(sampleRate);
    audioStarted_ = true;
#else
    // AAudio needs API 26; below that there is no output path.
    (void)sampleRate;
#endif
}

void AssetLoader::submitAudio(const psp::s16 *samples, psp::u32 frames, psp::u32 sampleRate) {
#if defined(__ANDROID__) && __ANDROID_API__ >= 26
    if (samples == nullptr || frames == 0) {
        return;
    }
    ensureAudioStream(sampleRate);
    if (audioFailed_ || audioStream_ == nullptr) {
        return;
    }
    // Sample rate mismatch after stream is open: log once and drop.
    if (static_cast<int32_t>(sampleRate) != audioRate_) {
        static bool rateWarned = false;
        if (!rateWarned) {
            __android_log_print(ANDROID_LOG_WARN, kLogTag,
                                "audio: sample rate mismatch (stream=%d, submit=%u)",
                                audioRate_, sampleRate);
            rateWarned = true;
        }
        return;
    }

    aaudio_result_t result = AAudioStream_write(audioStream_, samples,
                                                static_cast<int32_t>(frames), 0);
    if (result > 0) {
        // Partial write is normal; do not loop.
        return;
    }
    if (result == AAUDIO_ERROR_WOULD_BLOCK || result == -AAUDIO_ERROR_WOULD_BLOCK) {
        // Buffer full; skip this block. Never spin.
        return;
    }
    // Any other negative result: log once and mark failed.
    static bool writeWarned = false;
    if (!writeWarned) {
        __android_log_print(ANDROID_LOG_WARN, kLogTag,
                            "audio: AAudioStream_write failed: %s",
                            AAudio_convertResultToText(result));
        writeWarned = true;
    }
    audioFailed_ = true;
#else
    // AAudio needs API 26; below that there is no output path.
    // Host build: no-op (host platform writes to WAV file).
    (void)samples;
    (void)frames;
    (void)sampleRate;
#endif
}

} // namespace core
} // namespace gameport
