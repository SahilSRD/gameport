// asset_loader.h - the PSP's file system, served from the assets in the APK.
//
// The HLE layer reaches the file system through the HlePlatform interface
// (psp/hle.h). On the desktop that interface is implemented by the real
// file system (host/psp_cpu_test.cpp); on Android the game's files are
// packed into the APK and are read through the framework's AssetManager.
//
// The assets are staged by tools/build_assets.py, which copies the
// extracted UMD tree into app/src/main/assets/game/. The PSP's devices all
// show the same tree, so the device prefix only selects the subtree:
//
//   disc0:/PSP_GAME/USRDIR/JADE_PSP.INI
//       -> assets/game/disc0/PSP_GAME/USRDIR/JADE_PSP.INI
//
// An APK cannot be written to, so every call that would change the file
// system fails with the PSP's read-only error. The same is true of the
// host build's device specific behaviour: the sector of a file is always
// zero, because there is no disc image behind the assets.

#ifndef GAMEPORT_CORE_ASSET_LOADER_H
#define GAMEPORT_CORE_ASSET_LOADER_H

#if defined(__ANDROID__)
#include <android/asset_manager.h>
#if __ANDROID_API__ >= 26
#include <aaudio/AAudio.h>
#endif
#endif

#include <string>
#include <vector>

#include "psp/hle.h"
#include "psp/types.h"

namespace gameport {
namespace core {

// The PSP's file system, backed by the Android AssetManager.
//
// The manager is owned by the Java side (it comes from
// AAssetManager_fromJava) and has to outlive the loader.
class AssetLoader : public psp::HlePlatform {
public:
    explicit AssetLoader(AAssetManager *manager, std::string root = "game");
    ~AssetLoader() override;

    AssetLoader(const AssetLoader &) = delete;
    AssetLoader &operator=(const AssetLoader &) = delete;

    // Reads a whole file that lives at the root of the assets, outside the
    // disc tree. This is how the decrypted game module is loaded: it is not
    // a file the game can see, so it does not belong under disc0/.
    bool readAsset(const std::string &assetPath, std::vector<uint8_t> *out);

    // psp::HlePlatform.
    void log(const std::string &text) override;
    int open(const std::string &path, psp::u32 flags, psp::u32 mode) override;
    int close(int fd) override;
    psp::s32 read(int fd, void *buffer, psp::u32 size) override;
    psp::s32 write(int fd, const void *buffer, psp::u32 size) override;
    psp::s32 seek(int fd, psp::s64 offset, psp::u32 whence) override;
    int stat(const std::string &path, psp::IoStat *out) override;
    int mkdir(const std::string &path) override;
    int rmdir(const std::string &path) override;
    int remove(const std::string &path) override;
    int rename(const std::string &from, const std::string &to) override;
    int dopen(const std::string &path) override;
    int dread(int fd, psp::IoDirent *entry) override;
    int dclose(int fd) override;
    psp::s64 time() override;
    psp::u32 ticks() override;
    bool fileInfo(int fd, psp::u32 *startSector, psp::u64 *size) override;
    void submitAudio(const psp::s16 *samples, psp::u32 frames, psp::u32 sampleRate) override;

private:
    // An open directory. The path is kept so that the entries can be
    // stat'ed: the asset manager hands out the names only.
    struct DirHandle {
        AAssetDir *dir = nullptr;
        std::string path;
    };

    // Turns a PSP path into an asset path. Every device prefix points at
    // the same tree, so the prefix only selects the "disc0" subtree.
    std::string translate(const std::string &path) const;

    // Fills the PSP's stat structure from an asset path. False when the
    // asset does not exist.
    bool fillStat(const std::string &assetPath, psp::IoStat *out) const;

    // Fills a PSP timestamp with the current time.
    static void fillTime(psp::IoDateTime *out);

    // Lazily opens the AAudio output stream on the first submitAudio call.
    void ensureAudioStream(psp::u32 sampleRate);

    AAssetManager *manager_;
    std::string root_;
    // The open files and directories. The index in the vector is the file
    // descriptor the guest sees, and a closed handle leaves a hole.
    std::vector<AAsset *> files_;
    std::vector<DirHandle> dirs_;

#if defined(__ANDROID__) && __ANDROID_API__ >= 26
    // AAudio output stream for audio playback.
    AAudioStreamBuilder *audioBuilder_ = nullptr;
    AAudioStream *audioStream_ = nullptr;
    bool audioStarted_ = false;
    bool audioFailed_ = false;
    int32_t audioRate_ = 0;
#else
    // AAudio needs API 26; stub members so the class layout is stable.
    void *audioBuilder_ = nullptr;
    void *audioStream_ = nullptr;
    bool audioStarted_ = false;
    bool audioFailed_ = false;
    int32_t audioRate_ = 0;
#endif
};

} // namespace core
} // namespace gameport

#endif // GAMEPORT_CORE_ASSET_LOADER_H
