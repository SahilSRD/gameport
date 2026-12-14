// file_asset_loader.h - the PSP's file system, backed by a plain OS directory.
//
// This mirrors the host/host_platform.cpp implementation but is built for
// Android's NDK environment. It uses standard POSIX file calls (fopen, fread,
// fseek, stat, opendir, readdir) against a directory tree that matches the
// same layout as the APK assets: disc0:/PSP_GAME/USRDIR/... maps to
// <root>/disc0/PSP_GAME/USRDIR/... and readAsset() reads from the root
// outside the disc tree (e.g. eboot.bin).
//
// The constructor takes the absolute path to the game data root directory.
// The directory must contain disc0/PSP_GAME/USRDIR/ and the module ELF
// (eboot.bin) at the root for validation.

#ifndef GAMEPORT_CORE_FILE_ASSET_LOADER_H
#define GAMEPORT_CORE_FILE_ASSET_LOADER_H

#include <string>
#include <vector>
#include <dirent.h>

#include "psp/hle.h"
#include "psp/types.h"

namespace gameport {
namespace core {

// The PSP's file system, backed by a plain OS directory.
class FileAssetLoader : public psp::HlePlatform {
public:
    explicit FileAssetLoader(std::string rootDirectory);
    ~FileAssetLoader() override;

    FileAssetLoader(const FileAssetLoader &) = delete;
    FileAssetLoader &operator=(const FileAssetLoader &) = delete;

    // Reads a whole file that lives at the root of the game data, outside the
    // disc tree. This is how the decrypted game module is loaded: it is not a
    // file the game can see, so it does not belong under disc0/.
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

private:
    // An open directory. The path is kept so that the entries can be stat'ed.
    struct DirHandle {
        DIR *dir = nullptr;
        std::string path;
    };

    // Turns a PSP path into a host filesystem path. Every device prefix
    // points at the same tree, so the prefix only selects the "disc0" subtree.
    std::string translate(const std::string &path) const;

    // Fills the PSP's stat structure from a host filesystem path.
    bool fillStat(const std::string &hostPath, psp::IoStat *out) const;

    // Fills a PSP timestamp with the current time.
    static void fillTime(psp::IoDateTime *out, time_t when);

    std::string root_;
    // The open files and directories. The index in the vector is the file
    // descriptor the guest sees, and a closed handle leaves a hole.
    std::vector<FILE *> files_;
    std::vector<DirHandle> dirs_;
};

} // namespace core
} // namespace gameport

#endif // GAMEPORT_CORE_FILE_ASSET_LOADER_H