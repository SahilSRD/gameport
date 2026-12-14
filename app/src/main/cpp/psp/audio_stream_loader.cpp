// audio_stream_loader.cpp - loads pre-extracted WAV streams for the mixer.

#include "psp/audio_stream_loader.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <vector>
#include <string>
#include <unordered_map>

namespace gameport {
namespace psp {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using s16 = std::int16_t;

#pragma pack(push, 1)
struct WavHeader {
    char chunkId[4];       // "RIFF"
    u32 chunkSize;
    char format[4];        // "WAVE"
    char subchunk1Id[4];   // "fmt "
    u32 subchunk1Size;
    u16 audioFormat;
    u16 numChannels;
    u32 sampleRate;
    u32 byteRate;
    u16 blockAlign;
    u16 bitsPerSample;
    // May have extra bytes if subchunk1Size > 16
};
#pragma pack(pop)

static bool readFully(FILE *f, void *buf, size_t size) {
    return std::fread(buf, 1, size, f) == size;
}

static u16 readU16(FILE *f) {
    u8 b0, b1;
    if (!readFully(f, &b0, 1) || !readFully(f, &b1, 1)) return 0;
    return static_cast<u16>(b0) | (static_cast<u16>(b1) << 8);
}

static u32 readU32(FILE *f) {
    u8 b[4];
    if (!readFully(f, b, 4)) return 0;
    return static_cast<u32>(b[0]) | (static_cast<u32>(b[1]) << 8) |
           (static_cast<u32>(b[2]) << 16) | (static_cast<u32>(b[3]) << 24);
}

bool loadWavFile(const std::string &filePath,
                 std::vector<s16> &outPcm,
                 u32 &outSampleRate,
                 u32 &outChannels) {
    FILE *f = std::fopen(filePath.c_str(), "rb");
    if (!f) return false;

    // Read RIFF header
    char riffId[4];
    if (!readFully(f, riffId, 4) || std::memcmp(riffId, "RIFF", 4) != 0) {
        std::fclose(f);
        return false;
    }
    u32 chunkSize = readU32(f);
    (void)chunkSize;

    char waveId[4];
    if (!readFully(f, waveId, 4) || std::memcmp(waveId, "WAVE", 4) != 0) {
        std::fclose(f);
        return false;
    }

    // Find fmt chunk
    u16 audioFormat = 0;
    u16 numChannels = 0;
    u32 sampleRate = 0;
    u16 bitsPerSample = 0;

    while (true) {
        char subchunkId[4];
        if (!readFully(f, subchunkId, 4)) break;
        u32 subchunkSize = readU32(f);

        if (std::memcmp(subchunkId, "fmt ", 4) == 0) {
            if (subchunkSize < 16) {
                std::fclose(f);
                return false;
            }
            audioFormat = readU16(f);
            numChannels = readU16(f);
            sampleRate = readU32(f);
            u32 byteRate = readU32(f);
            (void)byteRate;
            u16 blockAlign = readU16(f);
            (void)blockAlign;
            bitsPerSample = readU16(f);

            // Skip any extra fmt data
            if (subchunkSize > 16) {
                std::fseek(f, subchunkSize - 16, SEEK_CUR);
            }
        } else if (std::memcmp(subchunkId, "data", 4) == 0) {
            // Found data chunk
            if (audioFormat != 1) { // Only PCM
                std::fclose(f);
                return false;
            }
            if (numChannels != 1 && numChannels != 2) {
                std::fclose(f);
                return false;
            }
            if (bitsPerSample != 16) {
                std::fclose(f);
                return false;
            }

            // Read all PCM data
            const size_t dataBytes = subchunkSize;
            const size_t sampleCount = dataBytes / 2; // 16-bit = 2 bytes/sample
            outPcm.resize(sampleCount);
            if (!readFully(f, outPcm.data(), dataBytes)) {
                std::fclose(f);
                return false;
            }

            outSampleRate = sampleRate;
            outChannels = numChannels;
            std::fclose(f);
            return true;
        } else {
            // Skip unknown chunk
            std::fseek(f, subchunkSize, SEEK_CUR);
        }
    }

    std::fclose(f);
    return false;
}

size_t loadAudioStreams(const std::string &dirPath,
                        std::unordered_map<u32, std::vector<s16>> &outPcm,
                        std::unordered_map<u32, u32> &outSampleRate,
                        std::unordered_map<u32, u32> &outChannels) {
    // Open directory and collect .wav files
    DIR *dir = opendir(dirPath.c_str());
    if (!dir) {
        std::printf("audio: failed to open directory '%s'\n", dirPath.c_str());
        return 0;
    }

    std::vector<std::string> wavFiles;
    struct dirent *entry;
    while ((entry = readdir(dir)) != nullptr) {
        std::string name = entry->d_name;
        if (name.size() >= 4 &&
            (name.compare(name.size() - 4, 4, ".wav") == 0 ||
             name.compare(name.size() - 4, 4, ".WAV") == 0)) {
            wavFiles.push_back(name);
        }
    }
    closedir(dir);

    // Sort for deterministic ordering
    std::sort(wavFiles.begin(), wavFiles.end());

    size_t loaded = 0;
    for (size_t i = 0; i < wavFiles.size(); ++i) {
        std::string fullPath = dirPath + "/" + wavFiles[i];
        std::vector<s16> pcm;
        u32 sampleRate = 0;
        u32 channels = 0;

        if (loadWavFile(fullPath, pcm, sampleRate, channels)) {
            u32 key = static_cast<u32>(i); // Ordinal key
            outPcm[key] = std::move(pcm);
            outSampleRate[key] = sampleRate;
            outChannels[key] = channels;
            ++loaded;

            // Log first few mappings
            if (loaded <= 10) {
                std::printf("audio: stream key %u -> %s (%u Hz, %u ch, %zu samples)\n",
                            key, wavFiles[i].c_str(), sampleRate, channels,
                            outPcm[key].size() / channels);
            }
        } else {
            std::printf("audio: failed to load %s\n", wavFiles[i].c_str());
        }
    }

    std::printf("audio: loaded %zu streams from %zu WAV files in '%s'\n",
                loaded, wavFiles.size(), dirPath.c_str());
    return loaded;
}

} // namespace psp
} // namespace gameport