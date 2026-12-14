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
using gameport::psp::u8;
using gameport::psp::u16;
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

void HostPlatform::writeWavHeader() {
    if (!wavFile_) return;
    // RIFF header: 44 bytes
    // ChunkSize = 36 + dataBytesWritten_
    // ByteRate = sampleRate * numChannels * bitsPerSample / 8
    u32 chunkSize = 36 + static_cast<u32>(dataBytesWritten_);
    u32 byteRate = wavSampleRate_ * 2 * 16 / 8; // stereo, 16-bit

    std::fseek(wavFile_, 0, SEEK_SET);
    // ChunkID
    std::fwrite("RIFF", 1, 4, wavFile_);
    // ChunkSize (little-endian)
    u8 chunkSizeBytes[4] = {
        static_cast<u8>(chunkSize & 0xFF),
        static_cast<u8>((chunkSize >> 8) & 0xFF),
        static_cast<u8>((chunkSize >> 16) & 0xFF),
        static_cast<u8>((chunkSize >> 24) & 0xFF)
    };
    std::fwrite(chunkSizeBytes, 1, 4, wavFile_);
    // Format
    std::fwrite("WAVE", 1, 4, wavFile_);
    // Subchunk1ID
    std::fwrite("fmt ", 1, 4, wavFile_);
    // Subchunk1Size (16)
    u8 subchunk1Size[4] = {16, 0, 0, 0};
    std::fwrite(subchunk1Size, 1, 4, wavFile_);
    // AudioFormat (1 = PCM)
    u8 audioFormat[2] = {1, 0};
    std::fwrite(audioFormat, 1, 2, wavFile_);
    // NumChannels (2 = stereo)
    u8 numChannels[2] = {2, 0};
    std::fwrite(numChannels, 1, 2, wavFile_);
    // SampleRate
    u8 sampleRateBytes[4] = {
        static_cast<u8>(wavSampleRate_ & 0xFF),
        static_cast<u8>((wavSampleRate_ >> 8) & 0xFF),
        static_cast<u8>((wavSampleRate_ >> 16) & 0xFF),
        static_cast<u8>((wavSampleRate_ >> 24) & 0xFF)
    };
    std::fwrite(sampleRateBytes, 1, 4, wavFile_);
    // ByteRate
    u8 byteRateBytes[4] = {
        static_cast<u8>(byteRate & 0xFF),
        static_cast<u8>((byteRate >> 8) & 0xFF),
        static_cast<u8>((byteRate >> 16) & 0xFF),
        static_cast<u8>((byteRate >> 24) & 0xFF)
    };
    std::fwrite(byteRateBytes, 1, 4, wavFile_);
    // BlockAlign (4 = 2 channels * 16 bits / 8)
    u8 blockAlign[2] = {4, 0};
    std::fwrite(blockAlign, 1, 2, wavFile_);
    // BitsPerSample (16)
    u8 bitsPerSample[2] = {16, 0};
    std::fwrite(bitsPerSample, 1, 2, wavFile_);
    // Subchunk2ID
    std::fwrite("data", 1, 4, wavFile_);
    // Subchunk2Size (dataBytesWritten_)
    u8 dataSizeBytes[4] = {
        static_cast<u8>(dataBytesWritten_ & 0xFF),
        static_cast<u8>((dataBytesWritten_ >> 8) & 0xFF),
        static_cast<u8>((dataBytesWritten_ >> 16) & 0xFF),
        static_cast<u8>((dataBytesWritten_ >> 24) & 0xFF)
    };
    std::fwrite(dataSizeBytes, 1, 4, wavFile_);
    std::fflush(wavFile_);
}

void HostPlatform::closeAudio() {
    if (wavFile_) {
        writeWavHeader();
        std::fclose(wavFile_);
        wavFile_ = nullptr;
        char buf[128];
        std::snprintf(buf, sizeof(buf),
                      "audio: wrote work/audio_out.wav (%llu bytes, %u Hz stereo)",
                      static_cast<unsigned long long>(44 + dataBytesWritten_), wavSampleRate_);
        log(buf);
    }
}

HostPlatform::~HostPlatform() {
    closeAudio();
    // Close any remaining file handles.
    for (std::FILE *f : handles_) {
        if (f) std::fclose(f);
    }
    for (void *d : directories_) {
        if (d) closedir(static_cast<DIR *>(d));
    }
}

void HostPlatform::submitAudio(const psp::s16 *samples, psp::u32 frames, psp::u32 sampleRate) {
    if (wavFile_ == nullptr) {
        // Lazy open on first submit.
        wavFile_ = std::fopen("work/audio_out.wav", "wb");
        if (wavFile_ == nullptr) {
            log("audio: failed to open work/audio_out.wav for writing");
            return;
        }
        wavSampleRate_ = sampleRate;
        dataBytesWritten_ = 0;
        // Write a placeholder RIFF header (44 bytes). We'll patch the sizes on close.
        const char riffHeader[44] = {
            'R', 'I', 'F', 'F', // ChunkID
            0, 0, 0, 0,         // ChunkSize (placeholder)
            'W', 'A', 'V', 'E', // Format
            'f', 'm', 't', ' ', // Subchunk1ID
            16, 0, 0, 0,        // Subchunk1Size (16 for PCM)
            1, 0,               // AudioFormat (1 = PCM)
            2, 0,               // NumChannels (stereo)
            0, 0, 0, 0,         // SampleRate (placeholder)
            0, 0, 0, 0,         // ByteRate (placeholder)
            4, 0,               // BlockAlign (2 channels * 16 bits / 8)
            16, 0,              // BitsPerSample
            'd', 'a', 't', 'a', // Subchunk2ID
            0, 0, 0, 0          // Subchunk2Size (placeholder)
        };
        std::fwrite(riffHeader, 1, 44, wavFile_);
        headerWritten_ = true;
    }

    if (sampleRate != wavSampleRate_) {
        if (!sampleRateWarned_) {
            char buf[128];
            std::snprintf(buf, sizeof(buf),
                          "audio: sample rate mismatch (first=%u, now=%u), keeping first",
                          wavSampleRate_, sampleRate);
            log(buf);
            sampleRateWarned_ = true;
        }
    }

    if (samples && frames > 0) {
        const size_t bytes = static_cast<size_t>(frames) * 4; // stereo s16 = 4 bytes/frame
        std::fwrite(samples, 1, bytes, wavFile_);
        dataBytesWritten_ += bytes;
    }
}

} // namespace host
} // namespace gameport
