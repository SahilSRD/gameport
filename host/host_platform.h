// host_platform.h - the PSP's file system, backed by the host's file system.
//
// The host test uses it in place of the Android asset loader, so that the
// game sees the same files and the same errors in both places.

#pragma once

#include <cstdio>
#include <string>
#include <vector>

#include "psp/hle.h"

namespace gameport {
namespace host {

using gameport::psp::s32;
using gameport::psp::s64;
using gameport::psp::u32;
using gameport::psp::u64;

/** The PSP's file system, backed by a directory of the host's file system. */
class HostPlatform : public psp::HlePlatform {
  public:
    explicit HostPlatform(std::string root);
    ~HostPlatform() override;

    void log(const std::string &text) override;

    int open(const std::string &path, u32 flags, u32 mode) override;
    int close(int fd) override;
    s32 read(int fd, void *buffer, u32 size) override;
    s32 write(int fd, const void *buffer, u32 size) override;
    s32 seek(int fd, s64 offset, u32 whence) override;
    int stat(const std::string &path, psp::IoStat *out) override;
    int mkdir(const std::string &path) override;
    int rmdir(const std::string &path) override;
    int remove(const std::string &path) override;
    int rename(const std::string &from, const std::string &to) override;
    int dopen(const std::string &path) override;
    int dread(int fd, psp::IoDirent *entry) override;
    int dclose(int fd) override;

    s64 time() override;
    u32 ticks() override;

    bool fileInfo(int fd, u32 *startSector, u64 *size) override;

    // Audio sink: writes interleaved stereo s16 PCM to a WAV file.
    void submitAudio(const psp::s16 *samples, psp::u32 frames, psp::u32 sampleRate) override;

    /** The number of files the guest has opened. */
    size_t openCount() const { return handles_.size(); }

  private:
    // Turns a PSP path into a host path.
    std::string translate(const std::string &path) const;

    void writeWavHeader();
    void closeAudio();

    std::string root_;
    std::vector<std::FILE *> handles_;
    std::vector<void *> directories_;

    // Audio output WAV file state.
    std::FILE *wavFile_ = nullptr;
    u32 wavSampleRate_ = 0;
    u64 dataBytesWritten_ = 0;
    bool headerWritten_ = false;
    bool sampleRateWarned_ = false;
};

} // namespace host
} // namespace gameport
