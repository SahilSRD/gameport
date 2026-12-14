// audio_stream_loader.h - loads pre-extracted WAV streams for the mixer.

#ifndef GAMEPORT_PSP_AUDIO_STREAM_LOADER_H
#define GAMEPORT_PSP_AUDIO_STREAM_LOADER_H

#include <cstdint>
#include <vector>
#include <string>
#include <unordered_map>

namespace gameport {
namespace psp {

using u32 = std::uint32_t;
using s16 = std::int16_t;

// Loads all WAV files from the given directory and returns a mapping from
// ordinal key (0, 1, 2...) to stream data.
// Returns the number of streams loaded.
size_t loadAudioStreams(const std::string &dirPath,
                        std::unordered_map<u32, std::vector<s16>> &outPcm,
                        std::unordered_map<u32, u32> &outSampleRate,
                        std::unordered_map<u32, u32> &outChannels);

// Loads a single WAV file. Returns true on success.
// Expects PCM s16 (16-bit), stereo or mono. Resamples not performed here.
bool loadWavFile(const std::string &filePath,
                 std::vector<s16> &outPcm,
                 u32 &outSampleRate,
                 u32 &outChannels);

} // namespace psp
} // namespace gameport

#endif // GAMEPORT_PSP_AUDIO_STREAM_LOADER_H