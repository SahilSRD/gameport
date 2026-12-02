// host_platform.cpp - the PSP's file system, backed by the host's file system.

#include "host_platform.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace gameport {
namespace host {

namespace {

using gameport::psp::IoDateTime;
using gameport::psp::IoDirent;
using gameport::psp::IoStat;
using gameport::psp::s32;
using gameport::psp::s64;
using gameport::psp::s16;
using gameport::psp::u32;
using gameport::psp::u64;

// Fills a PSP timestamp from a host time.
void fillTime(IoDateTime *out, time_t when) {
    struct tm parts;
    if (localtime_r(&when, &parts) == nullptr) {
        return;
    }
    out->year = static_cast<s16>(parts.tm_year + 1900);
    out->month = static_cast<s16>(parts.tm_mon + 1);
    out->day = static_cast<s16>(parts.tm_mday);
    out->hour = static_cast<s16>(parts.tm_hour);
    out->minute = static_cast<s16>(parts.tm_min);
    out->second = static_cast<s16>(parts.tm_sec);
    out->microsecond = 0;
}

} // namespace

HostPlatform::HostPlatform(std::string root) : root_(std::move(root)) {}

std::string HostPlatform::translate(const std::string &path) const {
    std::string result = path;
    // The port mounts the disc image as the root, so the disc devices
    // and the memory stick all point at the same tree.
    static const char *const kPrefixes[] = {
        "ms0:/", "disc0:/", "umd:/", "umd1:/",
    };
    for (const char *prefix : kPrefixes) {
        const size_t length = std::strlen(prefix);
        if (result.compare(0, length, prefix) == 0) {
            result = result.substr(length);
            break;
        }
    }
    if (!result.empty() && result[0] == '/') {
        result = result.substr(1);
    }
    return root_ + "/" + result;
}

void HostPlatform::log(const std::string &text) {
    std::printf("%s\n", text.c_str());
}

int HostPlatform::open(const std::string &path, u32 flags, u32 mode) {
    (void)mode;
    const std::string host = translate(path);
    const char *access = "rb";
    if ((flags & 0x0003) == 0x0002) {
        access = (flags & 0x0200) ? ((flags & 0x0001) ? "r+b" : "wb") : "r+b";
    } else if ((flags & 0x0003) == 0x0003) {
        access = (flags & 0x0200) ? "r+b" : "w+b";
    }
    std::FILE *file = std::fopen(host.c_str(), access);
    if (file == nullptr) {
        std::printf("file: open(\"%s\") failed\n", path.c_str());
        return -1;
    }
    if (flags & 0x0400) {
        std::fclose(file);
        file = std::fopen(host.c_str(), "wb");
        if (file == nullptr) {
            std::printf("file: open(\"%s\") truncate failed\n", path.c_str());
            return -1;
        }
    }
    std::printf("file: open(\"%s\") -> %d\n", path.c_str(),
                static_cast<int>(handles_.size()));
    handles_.push_back(file);
    return static_cast<int>(handles_.size()) - 1;
}

int HostPlatform::close(int fd) {
    if (fd < 0 || fd >= static_cast<int>(handles_.size())) {
        return 0x80020005;
    }
    std::fclose(handles_[fd]);
    handles_[fd] = nullptr;
    return 0;
}

s32 HostPlatform::read(int fd, void *buffer, u32 size) {
    if (fd < 0 || fd >= static_cast<int>(handles_.size()) ||
        handles_[fd] == nullptr) {
        return 0x80020005;
    }
    return static_cast<s32>(std::fread(buffer, 1, size, handles_[fd]));
}

s32 HostPlatform::write(int fd, const void *buffer, u32 size) {
    if (fd < 0 || fd >= static_cast<int>(handles_.size()) ||
        handles_[fd] == nullptr) {
        return 0x80020005;
    }
    return static_cast<s32>(std::fwrite(buffer, 1, size, handles_[fd]));
}

s32 HostPlatform::seek(int fd, s64 offset, u32 whence) {
    if (fd < 0 || fd >= static_cast<int>(handles_.size()) ||
        handles_[fd] == nullptr) {
        return 0x80020005;
    }
    const int origin = whence == 1 ? SEEK_CUR : (whence == 2 ? SEEK_END : SEEK_SET);
    std::fseek(handles_[fd], static_cast<long>(offset), origin);
    return static_cast<s32>(std::ftell(handles_[fd]));
}

bool HostPlatform::fileInfo(int fd, u32 *startSector, u64 *size) {
    if (fd < 0 || fd >= static_cast<int>(handles_.size()) ||
        handles_[fd] == nullptr) {
        return false;
    }
    // The host has no disc image, so every file starts at sector zero.
    // The game only uses the sector to turn the offsets it reads from
    // the sound packages into offsets inside the file, which works out
    // the same way as long as the sector is the same for the file and
    // for the offsets.
    *startSector = 0;
    struct stat info;
    if (::fstat(fileno(handles_[fd]), &info) != 0) {
        return false;
    }
    *size = static_cast<u64>(info.st_size);
    return true;
}

int HostPlatform::stat(const std::string &path, IoStat *out) {
    struct stat info;
    if (::stat(translate(path).c_str(), &info) != 0) {
        static int reported = 0;
        if (reported < 8) {
            ++reported;
            std::printf("file: stat(\"%s\") failed\n", path.c_str());
        }
        return 0x80020001;
    }
    // The PSP reports the kind of the entry and its attributes, not
    // the permissions of the host's file system.
    const bool directory = S_ISDIR(info.st_mode);
    out->mode = directory ? 0x1000u : 0x2000u;
    out->attr = directory ? 0x10u : 0x20u;
    out->size = static_cast<u64>(info.st_size);
    fillTime(&out->cTime, info.st_ctime);
    fillTime(&out->aTime, info.st_atime);
    fillTime(&out->mTime, info.st_mtime);
    static int reported = 0;
    if (reported < 8) {
        ++reported;
        std::printf("file: stat(\"%s\") -> %llu bytes\n", path.c_str(),
                    static_cast<unsigned long long>(out->size));
    }
    return 0;
}

int HostPlatform::mkdir(const std::string &path) {
    return ::mkdir(translate(path).c_str(), 0777) == 0 ? 0 : 0x80020001;
}

int HostPlatform::rmdir(const std::string &path) {
    return ::rmdir(translate(path).c_str()) == 0 ? 0 : 0x80020001;
}

int HostPlatform::remove(const std::string &path) {
    return ::remove(translate(path).c_str()) == 0 ? 0 : 0x80020001;
}

int HostPlatform::rename(const std::string &from, const std::string &to) {
    return ::rename(translate(from).c_str(), translate(to).c_str()) == 0 ? 0 : 0x80020001;
}

int HostPlatform::dopen(const std::string &path) {
    const std::string host = translate(path);
    DIR *directory = opendir(host.c_str());
    if (directory == nullptr) {
        return -1;
    }
    directories_.push_back(directory);
    return static_cast<int>(directories_.size()) - 1;
}

int HostPlatform::dread(int fd, IoDirent *entry) {
    if (fd < 0 || fd >= static_cast<int>(directories_.size())) {
        return 0x80020005;
    }
    struct dirent *item = readdir(static_cast<DIR *>(directories_[fd]));
    if (item == nullptr) {
        return 0x80020003;
    }
    std::memset(entry, 0, sizeof(*entry));
    std::strncpy(entry->name, item->d_name, sizeof(entry->name) - 1);
    return 0;
}

int HostPlatform::dclose(int fd) {
    if (fd < 0 || fd >= static_cast<int>(directories_.size())) {
        return 0x80020005;
    }
    closedir(static_cast<DIR *>(directories_[fd]));
    directories_[fd] = nullptr;
    return 0;
}

s64 HostPlatform::time() {
    return static_cast<s64>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
}

u32 HostPlatform::ticks() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<u32>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

} // namespace host
} // namespace gameport
