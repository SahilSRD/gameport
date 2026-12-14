// audio_mixer.h - PCM mixer for PSP SasCore voices.
// 
// The game's sound streams have been pre-extracted to WAV files. The mixer
// loads those WAVs, maps them by ordinal key, and renders voices with
// pitch, volume, and looping into a stereo s16 output buffer.

#ifndef GAMEPORT_PSP_AUDIO_MIXER_H
#define GAMEPORT_PSP_AUDIO_MIXER_H

#include <array>
#include <cstdint>
#include <vector>
#include <unordered_map>
#include <string>

namespace gameport {
namespace psp {

using u32 = std::uint32_t;
using s16 = std::int16_t;

// Per-voice playback state for the mixer.
struct VoiceState {
    u32 streamId = 0;
    size_t position = 0;        // Position in frames (source stream's sample rate)
    float pitchRatio = 1.0f;    // pitch / 4096.0f, clamped
    float leftGain = 1.0f;      // 0..1
    float rightGain = 1.0f;     // 0..1
    bool active = false;
    bool looping = false;
    u32 envelope = 0x8000;      // 0x8000 = full, 0 = off
    bool keyOnPending = false;  // For envelope attack simulation
};

class AudioMixer {
public:
    struct Stream {
        std::vector<s16> pcm;       // Interleaved if stereo, mono if 1 channel
        u32 sampleRate = 0;
        u32 channels = 0;           // 1 or 2
    };

    AudioMixer() = default;
    ~AudioMixer() = default;

    AudioMixer(const AudioMixer &) = delete;
    AudioMixer &operator=(const AudioMixer &) = delete;

    // Loads a stream from PCM data. Returns true on success.
    // `key` is the numeric stream identifier used by the game.
    bool loadStream(u32 key, const std::vector<s16> &pcm, u32 sampleRate, u32 channels);

    // Starts voice playback.
    // `pitch`: PSP fixed-point where 4096 = 1.0x. Clamped to [0.25, 4.0].
    // `leftVol`/`rightVol`: Q15 (0..0x8000). Converted to 0..1 float.
    void voiceKeyOn(u32 voice, u32 key, u32 pitch, u32 leftVol, u32 rightVol, bool loop);

    // Stops voice playback.
    void voiceKeyOff(u32 voice);

    // Updates voice volume (Q15).
    void voiceSetVolume(u32 voice, u32 leftVol, u32 rightVol);

    // Updates voice pitch (PSP fixed-point, 4096 = 1.0x).
    void voiceSetPitch(u32 voice, u32 pitch);

    // Returns true if the voice has finished playing (reached end and not looping).
    bool voiceEnded(u32 voice) const;

    // Returns the current envelope height (0..0x8000). 0x8000 when playing, decays to 0 when off.
    u32 voiceEnvelope(u32 voice) const;

    // Mixes `frames` stereo frames at `sampleRate` into `out` (interleaved s16 stereo).
    // `out` must be pre-sized to at least `frames * 2` elements.
    void mix(std::vector<s16> &out, u32 frames, u32 sampleRate);

    // Returns the number of streams loaded.
    size_t streamCount() const { return streams_.size(); }

private:
    // Resamples a mono or stereo stream into the output buffer with linear interpolation.
    void mixVoice(VoiceState &voice, std::vector<s16> &out, u32 frames, u32 outSampleRate);

    std::unordered_map<u32, Stream> streams_;
    std::array<VoiceState, 64> voices_;
    bool firstLog_ = true;
};

} // namespace psp
} // namespace gameport

#endif // GAMEPORT_PSP_AUDIO_MIXER_H