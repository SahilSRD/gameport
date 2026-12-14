// file_asset_loader.cpp - the PSP's file system, backed by a plain OS directory.
//
// This mirrors host/host_platform.cpp's behaviour closely, using standard
// POSIX file calls. It implements the same device-prefix -> subtree mapping
// as AssetLoader, read-only semantics for mutating operations, and
// fileInfo() returning startSector=0 and the real file size.

#include "file_asset_loader.h"

#include <android/log.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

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
// they all resolve to the "disc0" subtree of the game data.
constexpr const char *kDevicePrefixes[] = {"disc0:", "ms0:", "umd:", "umd1:"};

// True when the directory has at least one entry.
bool hasEntries(DIR *dir) {
    if (dir == nullptr) {
        return false;
    }
    struct dirent *first = readdir(dir);
    if (first == nullptr) {
        return false;
    }
    rewinddir(dir);
    return true;
}

} // namespace

FileAssetLoader::FileAssetLoader(std::string rootDirectory)
    : root_(std::move(rootDirectory)) {
    // The root is the folder of the game data on the filesystem. A trailing
    // slash would show up in every path the loader builds.
    while (!root_.empty() && root_.back() == '/') {
        root_.pop_back();
    }
    __android_log_print(ANDROID_LOG_INFO, kLogTag,
                        "FileAssetLoader root: %s", root_.c_str());
}

FileAssetLoader::~FileAssetLoader() {
    // The guest may leave files open when it stops, so the handles that are
    // still open are closed here.
    for (FILE *file : files_) {
        if (file != nullptr) {
            std::fclose(file);
        }
    }
    files_.clear();
    for (DirHandle &handle : dirs_) {
        if (handle.dir != nullptr) {
            closedir(handle.dir);
        }
    }
    dirs_.clear();
}

std::string FileAssetLoader::translate(const std::string &path) const {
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
    return root_ + "/disc0/" + relative;
}

bool FileAssetLoader::readAsset(const std::string &assetPath,
                                std::vector<uint8_t> *out) {
    // The path is relative to the game data root, so "eboot.bin" means
    // "<root>/eboot.bin". The disc tree is not involved: this is how the
    // decrypted module is read, which is not a file the game sees.
    std::string full = root_ + "/" + assetPath;
    FILE *file = std::fopen(full.c_str(), "rb");
    if (file == nullptr) {
        return false;
    }
    // Get file size.
    std::fseek(file, 0, SEEK_END);
    const long length = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    if (length < 0) {
        std::fclose(file);
        return false;
    }
    out->resize(static_cast<size_t>(length));
    size_t done = 0;
    while (done < out->size()) {
        const size_t got = std::fread(out->data() + done, 1,
                                      out->size() - done, file);
        if (got == 0) {
            break;
        }
        done += got;
    }
    std::fclose(file);
    return done == out->size();
}

void FileAssetLoader::fillTime(psp::IoDateTime *out, time_t when) {
    struct tm parts;
    if (localtime_r(&when, &parts) == nullptr) {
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

bool FileAssetLoader::fillStat(const std::string &hostPath,
                               psp::IoStat *out) const {
    struct stat info;
    if (::stat(hostPath.c_str(), &info) != 0) {
        return false;
    }
    const bool directory = S_ISDIR(info.st_mode);
    out->mode = directory ? 0x1000u : 0x2000u;
    out->attr = directory ? 0x10u : 0x20u;
    out->size = static_cast<psp::u64>(info.st_size);
    fillTime(&out->cTime, info.st_ctime);
    fillTime(&out->aTime, info.st_atime);
    fillTime(&out->mTime, info.st_mtime);
    return true;
}

void FileAssetLoader::log(const std::string &text) {
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "%s", text.c_str());
}

int FileAssetLoader::open(const std::string &path, psp::u32 flags, psp::u32 mode) {
    (void)mode;
    const std::string hostPath = translate(path);
    // The filesystem is treated as read-only for the game data, matching
    // AssetLoader's behaviour. Write flags are accepted for opening but
    // writes will fail with the PSP read-only error.
    const char *access = "rb";
    const psp::u32 accessMode = flags & 0x0003u;
    if (accessMode == psp::kIoWrite || accessMode == psp::kIoReadWrite) {
        // Open as read-only; writes will report read-only error.
        access = "rb";
        log("file: open(\"" + path + "\") asked for write access on read-only game data");
    }
    FILE *file = std::fopen(hostPath.c_str(), access);
    if (file == nullptr) {
        log("file: open(\"" + path + "\") failed");
        return static_cast<int>(psp::kPspErrorNoSuchFile);
    }
    files_.push_back(file);
    const int handle = static_cast<int>(files_.size()) - 1;
    log("file: open(\"" + path + "\") -> " + std::to_string(handle));
    return handle;
}

int FileAssetLoader::close(int fd) {
    if (fd < 0 || fd >= static_cast<int>(files_.size()) || files_[fd] == nullptr) {
        return static_cast<int>(psp::kPspErrorInvalidHandle);
    }
    std::fclose(files_[fd]);
    files_[fd] = nullptr;
    return 0;
}

psp::s32 FileAssetLoader::read(int fd, void *buffer, psp::u32 size) {
    if (fd < 0 || fd >= static_cast<int>(files_.size()) || files_[fd] == nullptr) {
        return static_cast<psp::s32>(psp::kPspErrorInvalidHandle);
    }
    const size_t count = std::fread(buffer, 1, size, files_[fd]);
    return static_cast<psp::s32>(count);
}

psp::s32 FileAssetLoader::write(int fd, const void *buffer, psp::u32 size) {
    (void)buffer;
    (void)size;
    if (fd < 0 || fd >= static_cast<int>(files_.size()) || files_[fd] == nullptr) {
        return static_cast<psp::s32>(psp::kPspErrorInvalidHandle);
    }
    // The game data is read-only.
    return static_cast<psp::s32>(psp::kPspErrorReadOnly);
}

psp::s32 FileAssetLoader::seek(int fd, psp::s64 offset, psp::u32 whence) {
    if (fd < 0 || fd >= static_cast<int>(files_.size()) || files_[fd] == nullptr) {
        return static_cast<psp::s32>(psp::kPspErrorInvalidHandle);
    }
    int origin = SEEK_SET;
    if (whence == kSeekCur) {
        origin = SEEK_CUR;
    } else if (whence == kSeekEnd) {
        origin = SEEK_END;
    } else if (whence != kSeekSet) {
        origin = SEEK_SET;
    }
    const long position = std::fseek(files_[fd], static_cast<long>(offset), origin);
    if (position != 0) {
        return static_cast<psp::s32>(psp::kPspErrorInvalidArgument);
    }
    return static_cast<psp::s32>(std::ftell(files_[fd]));
}

int FileAssetLoader::stat(const std::string &path, psp::IoStat *out) {
    const std::string hostPath = translate(path);
    if (!fillStat(hostPath, out)) {
        log("file: stat(\"" + path + "\") failed");
        return static_cast<int>(psp::kPspErrorNoSuchFile);
    }
    return 0;
}

int FileAssetLoader::mkdir(const std::string &path) {
    log("file: mkdir(\"" + path + "\") refused: the game data is read-only");
    return static_cast<int>(psp::kPspErrorReadOnly);
}

int FileAssetLoader::rmdir(const std::string &path) {
    log("file: rmdir(\"" + path + "\") refused: the game data is read-only");
    return static_cast<int>(psp::kPspErrorReadOnly);
}

int FileAssetLoader::remove(const std::string &path) {
    log("file: remove(\"" + path + "\") refused: the game data is read-only");
    return static_cast<int>(psp::kPspErrorReadOnly);
}

int FileAssetLoader::rename(const std::string &from, const std::string &to) {
    log("file: rename(\"" + from + "\" -> \"" + to + "\") refused: the game data is read-only");
    return static_cast<int>(psp::kPspErrorReadOnly);
}

int FileAssetLoader::dopen(const std::string &path) {
    const std::string hostPath = translate(path);
    DIR *dir = opendir(hostPath.c_str());
    if (dir == nullptr) {
        log("file: dopen(\"" + path + "\") failed");
        return static_cast<int>(psp::kPspErrorNoSuchFile);
    }
    // The directory exists but may be empty; we still accept it.
    // Note: unlike AssetManager, opendir only succeeds for real directories.
    dirs_.push_back(DirHandle{dir, hostPath});
    const int handle = static_cast<int>(dirs_.size()) - 1;
    log("file: dopen(\"" + path + "\") -> " + std::to_string(handle));
    return handle;
}

int FileAssetLoader::dread(int fd, psp::IoDirent *entry) {
    if (fd < 0 || fd >= static_cast<int>(dirs_.size()) || dirs_[fd].dir == nullptr) {
        return static_cast<int>(psp::kPspErrorInvalidHandle);
    }
    struct dirent *item = readdir(dirs_[fd].dir);
    if (item == nullptr) {
        return static_cast<int>(psp::kPspErrorNotFound);
    }
    std::memset(entry, 0, sizeof(*entry));
    // The PSP's name field is 256 bytes and has to stay NUL terminated.
    const size_t length = std::strlen(item->d_name);
    if (length >= sizeof(entry->name)) {
        std::memcpy(entry->name, item->d_name, sizeof(entry->name) - 1);
    } else {
        std::memcpy(entry->name, item->d_name, length);
    }
    entry->name[sizeof(entry->name) - 1] = '\0';

    // The entry is described like a stat of the file it names.
    const std::string childPath = dirs_[fd].path + "/" + entry->name;
    if (!fillStat(childPath, &entry->stat)) {
        // The name came out of the directory, so the entry exists; if it
        // cannot be described it is still reported as a plain file.
        entry->stat.mode = 0x2000u;
        entry->stat.attr = 0x20u;
        fillTime(&entry->stat.cTime, std::time(nullptr));
        fillTime(&entry->stat.aTime, std::time(nullptr));
        fillTime(&entry->stat.mTime, std::time(nullptr));
    }
    return 0;
}

int FileAssetLoader::dclose(int fd) {
    if (fd < 0 || fd >= static_cast<int>(dirs_.size()) || dirs_[fd].dir == nullptr) {
        return static_cast<int>(psp::kPspErrorInvalidHandle);
    }
    closedir(dirs_[fd].dir);
    dirs_[fd].dir = nullptr;
    return 0;
}

psp::s64 FileAssetLoader::time() {
    return static_cast<psp::s64>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
}

psp::u32 FileAssetLoader::ticks() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<psp::u32>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

bool FileAssetLoader::fileInfo(int fd, psp::u32 *startSector, psp::u64 *size) {
    if (fd < 0 || fd >= static_cast<int>(files_.size()) || files_[fd] == nullptr) {
        return false;
    }
    // There is no disc image behind the filesystem, so every file starts at
    // sector zero. The guest only uses the sector as the base of the offsets
    // it reads from the sound packages, which works out the same way as long
    // as the sector is the same for the file and the offsets.
    *startSector = 0;
    struct stat info;
    if (::fstat(fileno(files_[fd]), &info) != 0) {
        return false;
    }
    *size = static_cast<psp::u64>(info.st_size);
    return true;
}

} // namespace core
} // namespace gameport