// audio_mixer.cpp - PCM mixer for PSP SasCore voices.

#include "psp/audio_mixer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gameport {
namespace psp {

bool AudioMixer::loadStream(u32 key, const std::vector<s16> &pcm, u32 sampleRate, u32 channels) {
    if (pcm.empty() || sampleRate == 0 || (channels != 1 && channels != 2)) {
        return false;
    }
    Stream &stream = streams_[key];
    stream.pcm = pcm;
    stream.sampleRate = sampleRate;
    stream.channels = channels;
    return true;
}

void AudioMixer::voiceKeyOn(u32 voice, u32 key, u32 pitch, u32 leftVol, u32 rightVol, bool loop) {
    if (voice >= 64) voice = 0;
    VoiceState &v = voices_[voice];

    // Check if stream exists
    auto it = streams_.find(key);
    if (it == streams_.end()) {
        // Stream not found - voice stays silent but reports sensible envelope
        v.streamId = key;
        v.position = 0;
        v.pitchRatio = 1.0f;
        v.leftGain = 0.0f;
        v.rightGain = 0.0f;
        v.active = true;
        v.looping = loop;
        v.envelope = 0x8000;
        v.keyOnPending = true;
        if (firstLog_) {
            std::printf("audio: voice %u keyOn with missing stream key=%u\n", voice, key);
        }
        return;
    }

    // Convert pitch: PSP 4096 = 1.0x, clamp to [0.25, 4.0]
    float pitchRatio = static_cast<float>(pitch) / 4096.0f;
    pitchRatio = std::clamp(pitchRatio, 0.25f, 4.0f);

    // Convert volume: Q15 (0..0x8000) to 0..1
    float leftGain = static_cast<float>(leftVol) / 32768.0f;
    float rightGain = static_cast<float>(rightVol) / 32768.0f;
    leftGain = std::clamp(leftGain, 0.0f, 1.0f);
    rightGain = std::clamp(rightGain, 0.0f, 1.0f);

    v.streamId = key;
    v.position = 0;
    v.pitchRatio = pitchRatio;
    v.leftGain = leftGain;
    v.rightGain = rightGain;
    v.active = true;
    v.looping = loop;
    v.envelope = 0x8000;
    v.keyOnPending = true;
}

void AudioMixer::voiceKeyOff(u32 voice) {
    if (voice >= 64) voice = 0;
    VoiceState &v = voices_[voice];
    v.active = false;
    v.envelope = 0;
    v.keyOnPending = false;
}

void AudioMixer::voiceSetVolume(u32 voice, u32 leftVol, u32 rightVol) {
    if (voice >= 64) voice = 0;
    VoiceState &v = voices_[voice];
    v.leftGain = std::clamp(static_cast<float>(leftVol) / 32768.0f, 0.0f, 1.0f);
    v.rightGain = std::clamp(static_cast<float>(rightVol) / 32768.0f, 0.0f, 1.0f);
}

void AudioMixer::voiceSetPitch(u32 voice, u32 pitch) {
    if (voice >= 64) voice = 0;
    VoiceState &v = voices_[voice];
    v.pitchRatio = std::clamp(static_cast<float>(pitch) / 4096.0f, 0.25f, 4.0f);
}

bool AudioMixer::voiceEnded(u32 voice) const {
    if (voice >= 64) voice = 0;
    const VoiceState &v = voices_[voice];
    if (!v.active) return true;
    auto it = streams_.find(v.streamId);
    if (it == streams_.end()) return true; // Missing stream = ended
    const Stream &stream = it->second;
    // Calculate position in stream frames
    const size_t streamFrames = stream.channels == 1 ? stream.pcm.size() : stream.pcm.size() / 2;
    return v.position >= streamFrames && !v.looping;
}

u32 AudioMixer::voiceEnvelope(u32 voice) const {
    if (voice >= 64) voice = 0;
    return voices_[voice].envelope;
}

void AudioMixer::mix(std::vector<s16> &out, u32 frames, u32 sampleRate) {
    // Ensure output buffer is large enough (stereo = 2 samples per frame)
    if (out.size() < frames * 2) {
        out.resize(frames * 2);
    }
    // Clear output
    std::fill(out.begin(), out.begin() + frames * 2, 0);

    // Mix each active voice
    for (u32 i = 0; i < 64; ++i) {
        VoiceState &v = voices_[i];
        if (!v.active) continue;

        auto it = streams_.find(v.streamId);
        if (it == streams_.end()) {
            // Missing stream - envelope decays to 0
            if (v.envelope > 0) {
                // Simple linear decay
                if (v.envelope > 256) v.envelope -= 256;
                else v.envelope = 0;
            }
            continue;
        }

        mixVoice(v, out, frames, sampleRate);
    }

    // Log once
    if (firstLog_) {
        size_t activeCount = 0;
        for (const auto &v : voices_) if (v.active) ++activeCount;
        if (activeCount > 0) {
            std::printf("audio: mixer active with %zu voices, %zu streams loaded\n",
                        activeCount, streams_.size());
            firstLog_ = false;
        }
    }
}

void AudioMixer::mixVoice(VoiceState &v, std::vector<s16> &out, u32 frames, u32 outSampleRate) {
    auto it = streams_.find(v.streamId);
    if (it == streams_.end()) return;
    const Stream &stream = it->second;

    const size_t streamFrames = (stream.channels == 1) ? stream.pcm.size() : stream.pcm.size() / 2;
    if (streamFrames == 0) return;

    // Calculate resampling ratio: how many source frames per output frame
    // pitchRatio = source_speed (1.0 = normal). So we advance source position by pitchRatio * (streamSampleRate / outSampleRate) per output frame.
    const float rateRatio = static_cast<float>(stream.sampleRate) / static_cast<float>(outSampleRate);
    const float advancePerFrame = v.pitchRatio * rateRatio;

    // For linear interpolation, we need to read at fractional positions
    float srcPos = static_cast<float>(v.position);

    for (u32 frame = 0; frame < frames; ++frame) {
        // Check if we've reached the end
        if (srcPos >= static_cast<float>(streamFrames)) {
            if (v.looping) {
                srcPos = 0.0f;
            } else {
                v.active = false;
                v.envelope = 0;
                v.position = static_cast<size_t>(srcPos);
                return;
            }
        }

        // Linear interpolation
        size_t idx0 = static_cast<size_t>(srcPos);
        size_t idx1 = (idx0 + 1 < streamFrames) ? idx0 + 1 : (v.looping ? 0 : idx0);
        float frac = srcPos - static_cast<float>(idx0);

        s16 leftSample, rightSample;

        if (stream.channels == 1) {
            // Mono: duplicate to both channels
            float s0 = static_cast<float>(stream.pcm[idx0]);
            float s1 = static_cast<float>(stream.pcm[idx1]);
            float interp = s0 + frac * (s1 - s0);
            leftSample = rightSample = static_cast<s16>(std::clamp(interp, -32768.0f, 32767.0f));
        } else {
            // Stereo: interleaved
            float l0 = static_cast<float>(stream.pcm[idx0 * 2]);
            float r0 = static_cast<float>(stream.pcm[idx0 * 2 + 1]);
            float l1 = static_cast<float>(stream.pcm[idx1 * 2]);
            float r1 = static_cast<float>(stream.pcm[idx1 * 2 + 1]);
            float lInterp = l0 + frac * (l1 - l0);
            float rInterp = r0 + frac * (r1 - r0);
            leftSample = static_cast<s16>(std::clamp(lInterp, -32768.0f, 32767.0f));
            rightSample = static_cast<s16>(std::clamp(rInterp, -32768.0f, 32767.0f));
        }

        // Apply volume and accumulate into output (int32 accumulation)
        const size_t outIdx = frame * 2;
        int32_t leftAcc = static_cast<int32_t>(out[outIdx]) + static_cast<int32_t>(leftSample * v.leftGain);
        int32_t rightAcc = static_cast<int32_t>(out[outIdx + 1]) + static_cast<int32_t>(rightSample * v.rightGain);

        // Clamp to s16 range
        out[outIdx] = static_cast<s16>(std::clamp(leftAcc, -32768, 32767));
        out[outIdx + 1] = static_cast<s16>(std::clamp(rightAcc, -32768, 32767));

        srcPos += advancePerFrame;
    }

    v.position = static_cast<size_t>(srcPos);

    // Simple envelope: stays at 0x8000 while active, drops to 0 when keyOff
    // A more realistic ADSR could be added here if needed.
    if (!v.active) {
        v.envelope = 0;
    } else {
        v.envelope = 0x8000;
    }
}

} // namespace psp
} // namespace gameport