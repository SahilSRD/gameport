// api_audio.cpp - the PSP's audio APIs.
//
// The game's sound is ATRAC3 in RIFF wrappers, which the sound tool
// extracts into plain WAV files. The port feeds those to the host's audio
// back end, so the PSP's own audio channels are stubbed out: the calls
// succeed, but no samples are mixed here.

#include "psp/api_common.h"
#include "psp/audio_stream_loader.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

namespace gameport {
namespace psp {

namespace {

// Loads audio streams from the extracted WAV directory.
// Guarded by GAMEPORT_AUDIO_DIR env var (defaults to work/sound_out/wav on host).
void ensureAudioStreamsLoaded(HleContext &context) {
    if (context.audioStreamsLoaded) return;

    const char *envDir = std::getenv("GAMEPORT_AUDIO_DIR");
    std::string dirPath = envDir ? envDir : "work/sound_out/wav";

    std::unordered_map<u32, std::vector<s16>> pcmMap;
    std::unordered_map<u32, u32> sampleRateMap;
    std::unordered_map<u32, u32> channelsMap;

    size_t loaded = loadAudioStreams(dirPath, pcmMap, sampleRateMap, channelsMap);

    for (const auto &entry : pcmMap) {
        u32 key = entry.first;
        context.audioMixer.loadStream(key, entry.second, sampleRateMap[key], channelsMap[key]);
    }

    context.audioStreamsLoaded = true;

    char buf[256];
    std::snprintf(buf, sizeof(buf),
                  "audio: %zu streams loaded into mixer from '%s'",
                  loaded, dirPath.c_str());
    if (context.platform) context.platform->log(buf);
}

// Temporary instrumentation for apiAtracSetData to understand stream IDs.
static void debugAtracSetData(Cpu &cpu, HleContext &context, u32 id, u32 data, u32 bytes) {
    if (context.memory && data != 0) {
        // Read first 16 bytes from guest memory
        u8 header[16];
        for (int i = 0; i < 16; ++i) {
            header[i] = context.memory->read8(data + i);
        }
        char hex[48];
        for (int i = 0; i < 16; ++i) {
            std::snprintf(hex + i * 3, 4, "%02X ", header[i]);
        }
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "atrac: id=%u data=0x%08X bytes=%u header=%s",
                      id, data, bytes, hex);
        if (context.platform) context.platform->log(buf);
    } else {
        char buf[128];
        std::snprintf(buf, sizeof(buf),
                      "atrac: id=%u data=0x%08X bytes=%u (no memory)",
                      id, data, bytes);
        if (context.platform) context.platform->log(buf);
    }
}

void apiAudioOutput2Reserve(Cpu &cpu, HleContext &context) {
    // sceAudioOutput2Reserve(sampleCount). The count is the number of
    // stereo frames in each buffer the game hands over afterwards.
    const u32 sampleCount = argument(cpu, 0) & 0x7FFFFFFFu;
    if (sampleCount < 17 || sampleCount > 4111) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }
    if (context.audio.reserved) {
        returnValue(cpu, kPspErrorAlready);
        return;
    }
    context.audio.sampleCount = sampleCount;
    context.audio.playing.clear();
    context.audio.reserved = true;
    returnValue(cpu, kPspOk);
}

void apiAudioOutput2Release(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiAudioOutput2OutputBlocking(Cpu &cpu, HleContext &context) {
    // sceAudioOutput2OutputBlocking(volume, buffer).
    const u32 volume = argument(cpu, 0);
    const u32 buffer = argument(cpu, 1);
    if (volume > 0xFFFFFu) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }
    if (!context.audio.reserved) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }

    // Read guest buffer (interleaved stereo s16) and submit to platform.
    if (context.memory && buffer != 0) {
        const u32 frames = context.audio.sampleCount;
        std::vector<s16> mixBuffer(frames * 2);
        for (u32 i = 0; i < frames * 2; ++i) {
            mixBuffer[i] = context.memory->read16(buffer + i * 2);
        }
        if (context.platform) {
            context.platform->submitAudio(mixBuffer.data(), frames, context.audio.sampleRate);
        }
    }

    // The hardware plays the samples at the sample rate and holds two
    // buffers. Once both are in flight the call has to wait until the
    // older one has been played. This is what keeps the game's sound
    // thread from spinning through the whole frame budget.
    const u64 duration =
        (static_cast<u64>(context.audio.sampleCount) * 1000ull) /
        context.audio.sampleRate;
    if (context.audio.playing.size() >= 2) {
        const u64 readyAt = context.audio.playing.front();
        context.audio.playing.pop_front();
        if (readyAt > context.clock) {
            context.sleepCurrent(readyAt - context.clock);
        }
    }
    context.audio.playing.push_back(context.clock + duration);
    returnValue(cpu, kPspOk);
}

void apiAudioOutput2GetRestSample(Cpu &cpu, HleContext &context) {
    // The number of sample slots the hardware still has free.
    if (!context.audio.reserved) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }
    const u32 free = context.audio.sampleCount *
                     (2u - static_cast<u32>(context.audio.playing.size()));
    returnValue(cpu, static_cast<s32>(free));
}

void apiAudioChReserve(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 channel = argument(cpu, 0);
    const u32 sampleRate = argument(cpu, 1);
    const u32 bits = argument(cpu, 2);
    (void)sampleRate;
    (void)bits;
    returnValue(cpu, channel == 0 ? 0 : kPspErrorInvalidArgument);
}

void apiAudioChRelease(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 channel = argument(cpu, 0);
    (void)channel;
    returnValue(cpu, kPspOk);
}

void apiAudioSetChannelDataLen(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 channel = argument(cpu, 0);
    const u32 length = argument(cpu, 1);
    (void)channel;
    (void)length;
    returnValue(cpu, kPspOk);
}

void apiAudioGetChannelRestLength(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 address = argument(cpu, 0);
    if (context.memory != nullptr && address != 0) {
        context.memory->write32(address, 0);
    }
    returnValue(cpu, kPspOk);
}

void apiAudioChangeChannelConfig(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 channel = argument(cpu, 0);
    const u32 format = argument(cpu, 1);
    (void)channel;
    (void)format;
    returnValue(cpu, kPspOk);
}

void apiAudioChangeChannelVolume(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 channel = argument(cpu, 0);
    const u32 left = argument(cpu, 1);
    const u32 right = argument(cpu, 2);
    (void)channel;
    (void)left;
    (void)right;
    returnValue(cpu, kPspOk);
}

// Forward declaration.
static void registerAtracStream(u32 atracId, u32 dataAddr);

void apiAtracSetData(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    const u32 data = argument(cpu, 1);
    const u32 bytes = argument(cpu, 2);

    // Debug: log what the game passes for stream identification.
    debugAtracSetData(cpu, context, id, data, bytes);

    // Register the ATRAC stream: map data address to ATRAC ID, assign stream key.
    registerAtracStream(id, data);

    returnValue(cpu, kPspOk);
}

void apiAtracGetMaxSample(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 address = argument(cpu, 0);
    if (context.memory != nullptr && address != 0) {
        context.memory->write32(address, 0);
    }
    returnValue(cpu, kPspOk);
}

void apiAtracGetRemainingSamples(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 address = argument(cpu, 0);
    if (context.memory != nullptr && address != 0) {
        context.memory->write32(address, 0);
    }
    returnValue(cpu, kPspOk);
}

// ---------------------------------------------------------------------------
// The sound core
//
// The PSP mixes its sounds on a "sound core" with a handful of voices. The
// game drives that core directly instead of going through the high level
// audio library, so the port has to answer the calls even though it mixes
// the samples itself. Only the state the game reads back matters: the
// output mode and whether the calls succeeded.
// ---------------------------------------------------------------------------

void apiSasInit(Cpu &cpu, HleContext &context) {
    // __sceSasInit(core, grainSize, maxVoices, outputMode, sampleRate).
    const u32 core = argument(cpu, 0);
    const u32 grainSize = argument(cpu, 1);
    const u32 maxVoices = argument(cpu, 2);
    const u32 outputMode = argument(cpu, 3);
    const u32 sampleRate = argument(cpu, 4);

    if (core == 0 || (core & 0x3F) != 0) {
        returnValue(cpu, kSasErrorBadAddress);
        return;
    }
    if (maxVoices == 0 || maxVoices > 64) {
        returnValue(cpu, kSasErrorInvalidMaxVoices);
        return;
    }
    if (grainSize < 0x40 || grainSize > 0x800 || (grainSize & 0x1F) != 0) {
        returnValue(cpu, kSasErrorInvalidGrain);
        return;
    }
    if (outputMode > 1) {
        returnValue(cpu, kSasErrorInvalidOutputMode);
        return;
    }
    if (sampleRate != 44100) {
        returnValue(cpu, kSasErrorInvalidSampleRate);
        return;
    }

    context.sasOutputMode = outputMode;
    context.sasGrainSize = grainSize;

    // Load audio streams on first SasCore init.
    ensureAudioStreamsLoaded(context);

    returnValue(cpu, kPspOk);
}

void apiSasGetOutputMode(Cpu &cpu, HleContext &context) {
    (void)cpu;
    returnValue(cpu, static_cast<s32>(context.sasOutputMode));
}

void apiSasSetOutputMode(Cpu &cpu, HleContext &context) {
    const u32 outputMode = argument(cpu, 1);
    if (outputMode > 1) {
        returnValue(cpu, kSasErrorInvalidOutputMode);
        return;
    }
    context.sasOutputMode = outputMode;
    returnValue(cpu, kPspOk);
}

void apiSasRevType(Cpu &cpu, HleContext &context) {
    (void)context;
    // The effect types run from -1 (the effect is off) to 8.
    const s32 type = static_cast<s32>(argument(cpu, 1));
    if (type < -1 || type > 8) {
        returnValue(cpu, kSasErrorRevInvalidType);
        return;
    }
    returnValue(cpu, kPspOk);
}

void apiSasRevParam(Cpu &cpu, HleContext &context) {
    (void)context;
    const s32 delay = static_cast<s32>(argument(cpu, 1));
    const s32 feedback = static_cast<s32>(argument(cpu, 2));
    if (delay < 0 || delay >= 128) {
        returnValue(cpu, kSasErrorRevInvalidDelay);
        return;
    }
    if (feedback < 0 || feedback >= 128) {
        returnValue(cpu, kSasErrorRevInvalidFeedback);
        return;
    }
    returnValue(cpu, kPspOk);
}

void apiSasRevEVOL(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 left = argument(cpu, 1);
    const u32 right = argument(cpu, 2);
    if (left > 0x1000 || right > 0x1000) {
        returnValue(cpu, kSasErrorRevInvalidVolume);
        return;
    }
    returnValue(cpu, kPspOk);
}

void apiSasRevVON(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

// ---------------------------------------------------------------------------
// SasCore voice state tracking
// ---------------------------------------------------------------------------
// The PSP sound core has up to 64 voices. We track a minimal state per
// voice so that the game's mixer thread sees coherent values when it
// queries key on/off, envelope heights, etc. No actual mixing is done.

struct SasVoiceState {
    bool keyOn = false;
    u32 pitch = 0x1000;       // 0x1000 = 1.0 (normal pitch)
    u32 volume = 0x8000;      // 0x8000 = full volume
    u32 adsr1 = 0;            // attack
    u32 adsr2 = 0;            // decay/sustain
    u32 adsrMode = 0;         // ADSR mode
    u32 simpleADSR = 0;       // simple ADSR value
    u32 grain = 0;            // grain address (waveAddr from SetVoice)
    u32 noise = 0;            // noise enable
    u32 sl = 0;               // sustain level
    u32 voicePCM = 0;         // PCM voice data (from SetVoicePCM)
    u32 pause = 0;            // pause flag
    u32 endFlag = 0;          // end flag
    u32 envelopeHeight = 0;   // current envelope height (0=off, max when on)
    u32 streamKey = 0;        // mapped stream key for mixer
    bool streamKeyResolved = false;
};

static std::array<SasVoiceState, 64> &sasVoices() {
    static std::array<SasVoiceState, 64> voices;
    return voices;
}

static SasVoiceState &getVoice(u32 voice) {
    if (voice >= 64) voice = 0;
    return sasVoices()[voice];
}

// Mapping from ATRAC ID -> stream key (ordinal 0..N-1)
static std::unordered_map<u32, u32> gAtracIdToStreamKey;
static u32 gNextStreamKey = 0;

// Mapping from grain address (waveAddr) -> ATRAC ID
static std::unordered_map<u32, u32> gGrainAddrToAtracId;

// Resolves the stream key for a voice based on its grain/voicePCM address.
// Returns the stream key, or UINT32_MAX if not resolved.
static u32 resolveStreamKeyForVoice(u32 voice) {
    SasVoiceState &v = getVoice(voice);
    if (v.streamKeyResolved) return v.streamKey;

    // Try grain address first (from SetVoice)
    if (v.grain != 0) {
        auto it = gGrainAddrToAtracId.find(v.grain);
        if (it != gGrainAddrToAtracId.end()) {
            u32 atracId = it->second;
            auto it2 = gAtracIdToStreamKey.find(atracId);
            if (it2 != gAtracIdToStreamKey.end()) {
                v.streamKey = it2->second;
                v.streamKeyResolved = true;
                return v.streamKey;
            }
        }
    }

    // Try voicePCM address (from SetVoicePCM)
    if (v.voicePCM != 0) {
        auto it = gGrainAddrToAtracId.find(v.voicePCM);
        if (it != gGrainAddrToAtracId.end()) {
            u32 atracId = it->second;
            auto it2 = gAtracIdToStreamKey.find(atracId);
            if (it2 != gAtracIdToStreamKey.end()) {
                v.streamKey = it2->second;
                v.streamKeyResolved = true;
                return v.streamKey;
            }
        }
    }

    // Not resolved yet
    return UINT32_MAX;
}

// Called from apiAtracSetData to register the ATRAC stream.
// Maps the data pointer to the ATRAC ID, and assigns a stream key to the ATRAC ID.
static void registerAtracStream(u32 atracId, u32 dataAddr) {
    if (gGrainAddrToAtracId.find(dataAddr) == gGrainAddrToAtracId.end()) {
        gGrainAddrToAtracId[dataAddr] = atracId;
    }
    if (gAtracIdToStreamKey.find(atracId) == gAtracIdToStreamKey.end()) {
        gAtracIdToStreamKey[atracId] = gNextStreamKey++;
    }
}

// ---------------------------------------------------------------------------
// Legacy audio output (sceAudioOutput*)
// ---------------------------------------------------------------------------

void apiAudioOutputBlocking(Cpu &cpu, HleContext &context) {
    // sceAudioOutputBlocking(volume, buffer). Legacy mono output.
    const u32 volume = argument(cpu, 0);
    const u32 buffer = argument(cpu, 1);
    if (volume > 0xFFFFFu) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }

    // Read guest buffer (mono s16) and convert to stereo for platform.
    if (context.memory && buffer != 0) {
        const u32 sampleCount = 441; // typical legacy buffer size
        std::vector<s16> mixBuffer(sampleCount * 2);
        for (u32 i = 0; i < sampleCount; ++i) {
            s16 monoSample = context.memory->read16(buffer + i * 2);
            mixBuffer[i * 2] = monoSample;
            mixBuffer[i * 2 + 1] = monoSample;
        }
        if (context.platform) {
            context.platform->submitAudio(mixBuffer.data(), sampleCount, 44100);
        }
    }

    // Mirror the sceAudioOutput2OutputBlocking timing model so the
    // audio thread blocks properly instead of spinning.
    const u32 sampleCount = 441; // typical legacy buffer size
    const u64 duration = (static_cast<u64>(sampleCount) * 1000ull) / 44100;
    if (context.audio.playing.size() >= 2) {
        const u64 readyAt = context.audio.playing.front();
        context.audio.playing.pop_front();
        if (readyAt > context.clock) {
            context.sleepCurrent(readyAt - context.clock);
        }
    }
    context.audio.playing.push_back(context.clock + duration);
    returnValue(cpu, kPspOk);
}

void apiAudioOutputPanned(Cpu &cpu, HleContext &context) {
    // sceAudioOutputPanned(volumeLeft, volumeRight, buffer). Non-blocking.
    const u32 volL = argument(cpu, 0);
    const u32 volR = argument(cpu, 1);
    const u32 buffer = argument(cpu, 2);
    if (volL > 0xFFFFFu || volR > 0xFFFFFu) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }

    // Read guest buffer (interleaved stereo s16) and submit to platform.
    if (context.memory && buffer != 0) {
        const u32 sampleCount = 441;
        std::vector<s16> mixBuffer(sampleCount * 2);
        for (u32 i = 0; i < sampleCount * 2; ++i) {
            mixBuffer[i] = context.memory->read16(buffer + i * 2);
        }
        if (context.platform) {
            context.platform->submitAudio(mixBuffer.data(), sampleCount, 44100);
        }
    }

    // Non-blocking: just return immediately with success.
    returnValue(cpu, kPspOk);
}

void apiAudioOutputPannedBlocking(Cpu &cpu, HleContext &context) {
    // sceAudioOutputPannedBlocking(volumeLeft, volumeRight, buffer).
    const u32 volL = argument(cpu, 0);
    const u32 volR = argument(cpu, 1);
    const u32 buffer = argument(cpu, 2);
    if (volL > 0xFFFFFu || volR > 0xFFFFFu) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }

    // Read guest buffer (interleaved stereo s16) and submit to platform.
    if (context.memory && buffer != 0) {
        const u32 sampleCount = 441;
        std::vector<s16> mixBuffer(sampleCount * 2);
        for (u32 i = 0; i < sampleCount * 2; ++i) {
            mixBuffer[i] = context.memory->read16(buffer + i * 2);
        }
        // Apply volume scaling (volL/volR are 0..0xFFFFF, but we'll just pass through)
        if (context.platform) {
            context.platform->submitAudio(mixBuffer.data(), sampleCount, 44100);
        }
    }

    // Blocking version: wait like OutputBlocking.
    const u32 sampleCount = 441;
    const u64 duration = (static_cast<u64>(sampleCount) * 1000ull) / 44100;
    if (context.audio.playing.size() >= 2) {
        const u64 readyAt = context.audio.playing.front();
        context.audio.playing.pop_front();
        if (readyAt > context.clock) {
            context.sleepCurrent(readyAt - context.clock);
        }
    }
    context.audio.playing.push_back(context.clock + duration);
    returnValue(cpu, kPspOk);
}

// ---------------------------------------------------------------------------
// ATRAC3+ decoder stubs (signature-correct, defer actual decoding)
// ---------------------------------------------------------------------------

void apiAtracReinit(Cpu &cpu, HleContext &context) {
    // sceAtracReinit(id). Reinitialize decoder state.
    (void)context;
    (void)argument(cpu, 0);
    returnValue(cpu, kPspOk);
}

void apiAtracSetMOutHalfwayBuffer(Cpu &cpu, HleContext &context) {
    // sceAtracSetMOutHalfwayBuffer(id, buffer).
    (void)context;
    (void)argument(cpu, 0);
    (void)argument(cpu, 1);
    returnValue(cpu, kPspOk);
}

void apiAtracGetStreamDataInfo(Cpu &cpu, HleContext &context) {
    // sceAtracGetStreamDataInfo(id, info). Report end-of-stream.
    const u32 id = argument(cpu, 0);
    const u32 infoAddress = argument(cpu, 1);
    (void)id;
    if (context.memory != nullptr && infoAddress != 0) {
        // Write zeros: no data remaining, end of stream.
        context.memory->fill(infoAddress, 0, 32);
    }
    returnValue(cpu, kPspOk);
    // decode deferred: reports end-of-stream
}

void apiAtracReleaseAtracID(Cpu &cpu, HleContext &context) {
    // sceAtracReleaseAtracID(id).
    (void)context;
    (void)argument(cpu, 0);
    returnValue(cpu, kPspOk);
}

void apiAtracDecodeData(Cpu &cpu, HleContext &context) {
    // sceAtracDecodeData(id, outBuffer, outSize). Report zero samples.
    const u32 id = argument(cpu, 0);
    const u32 outBuffer = argument(cpu, 1);
    const u32 outSize = argument(cpu, 2);
    (void)id;
    (void)outSize;
    if (context.memory != nullptr && outBuffer != 0) {
        // Write silence (zeros) to output buffer.
        context.memory->fill(outBuffer, 0, outSize);
    }
    returnValue(cpu, 0); // zero samples produced
    // decode deferred: reports end-of-stream (zero samples)
}

void apiAtracGetAtracID(Cpu &cpu, HleContext &context) {
    // sceAtracGetAtracID(chan). Returns a dummy ID.
    (void)context;
    (void)argument(cpu, 0);
    returnValue(cpu, 1); // dummy ATRAC ID
}

void apiAtracAddStreamData(Cpu &cpu, HleContext &context) {
    // sceAtracAddStreamData(id, data, size).
    (void)context;
    (void)argument(cpu, 0);
    (void)argument(cpu, 1);
    (void)argument(cpu, 2);
    returnValue(cpu, kPspOk);
}

void apiAtracSetLoopNum(Cpu &cpu, HleContext &context) {
    // sceAtracSetLoopNum(id, count).
    (void)context;
    (void)argument(cpu, 0);
    (void)argument(cpu, 1);
    returnValue(cpu, kPspOk);
}

void apiAtracGetRemainFrame(Cpu &cpu, HleContext &context) {
    // sceAtracGetRemainFrame(id, frames). Report 0 remaining frames.
    const u32 id = argument(cpu, 0);
    const u32 framesAddress = argument(cpu, 1);
    (void)id;
    if (context.memory != nullptr && framesAddress != 0) {
        context.memory->write32(framesAddress, 0);
    }
    returnValue(cpu, kPspOk);
    // decode deferred: reports end-of-stream (0 frames remain)
}

void apiAtracGetSoundSample(Cpu &cpu, HleContext &context) {
    // sceAtracGetSoundSample(id, samples). Report 0 samples.
    const u32 id = argument(cpu, 0);
    const u32 samplesAddress = argument(cpu, 1);
    (void)id;
    if (context.memory != nullptr && samplesAddress != 0) {
        context.memory->write32(samplesAddress, 0);
    }
    returnValue(cpu, kPspOk);
    // decode deferred: reports end-of-stream (0 samples)
}

void apiAtracGetNextDecodePosition(Cpu &cpu, HleContext &context) {
    // sceAtracGetNextDecodePosition(id, pos). Report end position.
    const u32 id = argument(cpu, 0);
    const u32 posAddress = argument(cpu, 1);
    (void)id;
    if (context.memory != nullptr && posAddress != 0) {
        context.memory->write32(posAddress, 0xFFFFFFFF);
    }
    returnValue(cpu, kPspOk);
    // decode deferred: reports end-of-stream
}

// ---------------------------------------------------------------------------
// SasCore voice/mixing calls
// ---------------------------------------------------------------------------

void apiSasSetADSR(Cpu &cpu, HleContext &context) {
    // __sceSasSetADSR(voice, adsr1, adsr2).
    const u32 voice = argument(cpu, 0);
    const u32 adsr1 = argument(cpu, 1);
    const u32 adsr2 = argument(cpu, 2);
    (void)context;
    SasVoiceState &v = getVoice(voice);
    v.adsr1 = adsr1;
    v.adsr2 = adsr2;
    returnValue(cpu, kPspOk);
}

void apiSasGetAllEnvelopeHeights(Cpu &cpu, HleContext &context) {
    // __sceSasGetAllEnvelopeHeights(buffer). Write envelope heights for all voices.
    const u32 buffer = argument(cpu, 0);
    if (context.memory != nullptr && buffer != 0) {
        for (u32 i = 0; i < 64; ++i) {
            u32 env = context.audioMixer.voiceEnvelope(i);
            context.memory->write32(buffer + i * 4, env);
            // Also update local state for consistency
            sasVoices()[i].envelopeHeight = env;
        }
    }
    returnValue(cpu, kPspOk);
}

void apiSasGetPauseFlag(Cpu &cpu, HleContext &context) {
    // __sceSasGetPauseFlag(voice).
    const u32 voice = argument(cpu, 0);
    (void)context;
    returnValue(cpu, static_cast<s32>(getVoice(voice).pause));
}

void apiSasSetVolume(Cpu &cpu, HleContext &context) {
    // __sceSasSetVolume(voice, volume).
    const u32 voice = argument(cpu, 0);
    const u32 volume = argument(cpu, 1);
    SasVoiceState &v = getVoice(voice);
    v.volume = volume;
    context.audioMixer.voiceSetVolume(voice, volume, volume);
    returnValue(cpu, kPspOk);
}

void apiSasCoreWithMix(Cpu &cpu, HleContext &context) {
    // __sceSasCoreWithMix(core, mix). Process audio grain and write to buffer.
    const u32 core = argument(cpu, 0);
    const u32 mixAddr = argument(cpu, 1);
    (void)core;

    u32 grainSize = context.sasGrainSize;
    if (grainSize == 0) grainSize = 256;

    // Mix one grain of audio.
    std::vector<s16> mixBuffer;
    context.audioMixer.mix(mixBuffer, grainSize, 44100);

    // Write to guest memory at mixAddr (interleaved stereo s16).
    if (context.memory && mixAddr != 0) {
        const size_t bytes = static_cast<size_t>(grainSize) * 4; // stereo s16
        for (size_t i = 0; i < mixBuffer.size(); ++i) {
            context.memory->write16(mixAddr + i * 2, mixBuffer[i]);
        }
    }

    // Also submit to platform audio sink.
    if (context.platform) {
        context.platform->submitAudio(mixBuffer.data(), grainSize, 44100);
    }

    returnValue(cpu, kPspOk);
}

void apiSasSetSL(Cpu &cpu, HleContext &context) {
    // __sceSasSetSL(voice, sl).
    const u32 voice = argument(cpu, 0);
    const u32 sl = argument(cpu, 1);
    (void)context;
    getVoice(voice).sl = sl;
    returnValue(cpu, kPspOk);
}

void apiSasGetEndFlag(Cpu &cpu, HleContext &context) {
    // __sceSasGetEndFlag(voice). Returns end flag (1 if voice finished).
    const u32 voice = argument(cpu, 0);
    // Read from mixer for accurate state.
    bool ended = context.audioMixer.voiceEnded(voice);
    getVoice(voice).endFlag = ended ? 1 : 0;
    returnValue(cpu, static_cast<s32>(getVoice(voice).endFlag));
}

void apiSasGetEnvelopeHeight(Cpu &cpu, HleContext &context) {
    // __sceSasGetEnvelopeHeight(voice). Returns current envelope height.
    const u32 voice = argument(cpu, 0);
    // Read from mixer for accurate state.
    u32 env = context.audioMixer.voiceEnvelope(voice);
    getVoice(voice).envelopeHeight = env;
    returnValue(cpu, static_cast<s32>(env));
}

void apiSasSetKeyOn(Cpu &cpu, HleContext &context) {
    // __sceSasSetKeyOn(voice). Starts voice playback.
    const u32 voice = argument(cpu, 0);
    SasVoiceState &v = getVoice(voice);
    v.keyOn = true;
    v.envelopeHeight = 0x8000; // max envelope when on

    // Resolve stream key for this voice.
    u32 streamKey = resolveStreamKeyForVoice(voice);
    if (streamKey != UINT32_MAX) {
        // Get pitch and volume from voice state (Q15 volume, 4096=1.0 pitch)
        u32 leftVol = v.volume;
        u32 rightVol = v.volume;
        u32 pitch = v.pitch;
        bool loop = false; // TODO: determine from voice state or format
        context.audioMixer.voiceKeyOn(voice, streamKey, pitch, leftVol, rightVol, loop);
        v.streamKey = streamKey;
    } else {
        // Stream not resolved yet - voice stays silent but reports envelope
        context.audioMixer.voiceKeyOn(voice, 0, v.pitch, v.volume, v.volume, false);
    }

    returnValue(cpu, kPspOk);
}

void apiSasSetPause(Cpu &cpu, HleContext &context) {
    // __sceSasSetPause(voice, pause).
    const u32 voice = argument(cpu, 0);
    const u32 pause = argument(cpu, 1);
    (void)context;
    getVoice(voice).pause = pause;
    returnValue(cpu, kPspOk);
}

void apiSasSetVoice(Cpu &cpu, HleContext &context) {
    // __sceSasSetVoice(voice, waveAddr, loopStart, format).
    const u32 voice = argument(cpu, 0);
    const u32 waveAddr = argument(cpu, 1);
    const u32 loopStart = argument(cpu, 2);
    const u32 format = argument(cpu, 3);
    (void)context;
    SasVoiceState &v = getVoice(voice);
    v.grain = waveAddr;
    // loopStart and format ignored for now
    (void)loopStart;
    (void)format;
    returnValue(cpu, kPspOk);
}

void apiSasSetADSRmode(Cpu &cpu, HleContext &context) {
    // __sceSasSetADSRmode(voice, mode).
    const u32 voice = argument(cpu, 0);
    const u32 mode = argument(cpu, 1);
    (void)context;
    getVoice(voice).adsrMode = mode;
    returnValue(cpu, kPspOk);
}

void apiSasSetKeyOff(Cpu &cpu, HleContext &context) {
    // __sceSasSetKeyOff(voice). Stops voice playback.
    const u32 voice = argument(cpu, 0);
    SasVoiceState &v = getVoice(voice);
    v.keyOn = false;
    v.envelopeHeight = 0; // envelope drops to 0 when off
    v.endFlag = 1;        // signal end

    context.audioMixer.voiceKeyOff(voice);

    returnValue(cpu, kPspOk);
}

void apiSasCore(Cpu &cpu, HleContext &context) {
    // __sceSasCore(core). Process audio grain.
    const u32 core = argument(cpu, 0);
    (void)core;

    u32 grainSize = context.sasGrainSize;
    if (grainSize == 0) grainSize = 256; // default fallback

    // Mix one grain of audio (stereo frames).
    std::vector<s16> mixBuffer;
    context.audioMixer.mix(mixBuffer, grainSize, 44100);

    // Submit to platform audio sink.
    if (context.platform) {
        context.platform->submitAudio(mixBuffer.data(), grainSize, 44100);
    }

    // Also write to guest memory if a grain address is set for any voice?
    // The original PSP SasCore writes to an internal buffer. The game can
    // read it via __sceSasGetGrain or similar. For now we just submit.

    returnValue(cpu, kPspOk);
}

void apiSasSetPitch(Cpu &cpu, HleContext &context) {
    // __sceSasSetPitch(voice, pitch).
    const u32 voice = argument(cpu, 0);
    const u32 pitch = argument(cpu, 1);
    SasVoiceState &v = getVoice(voice);
    v.pitch = pitch;
    context.audioMixer.voiceSetPitch(voice, pitch);
    returnValue(cpu, kPspOk);
}

void apiSasSetNoise(Cpu &cpu, HleContext &context) {
    // __sceSasSetNoise(voice, noise).
    const u32 voice = argument(cpu, 0);
    const u32 noise = argument(cpu, 1);
    (void)context;
    getVoice(voice).noise = noise;
    returnValue(cpu, kPspOk);
}

void apiSasGetGrain(Cpu &cpu, HleContext &context) {
    // __sceSasGetGrain(voice). Returns current grain address.
    const u32 voice = argument(cpu, 0);
    (void)context;
    returnValue(cpu, static_cast<s32>(getVoice(voice).grain));
}

void apiSasSetSimpleADSR(Cpu &cpu, HleContext &context) {
    // __sceSasSetSimpleADSR(voice, adsr).
    const u32 voice = argument(cpu, 0);
    const u32 adsr = argument(cpu, 1);
    (void)context;
    getVoice(voice).simpleADSR = adsr;
    returnValue(cpu, kPspOk);
}

void apiSasSetGrain(Cpu &cpu, HleContext &context) {
    // __sceSasSetGrain(voice, grain).
    const u32 voice = argument(cpu, 0);
    const u32 grain = argument(cpu, 1);
    (void)context;
    getVoice(voice).grain = grain;
    returnValue(cpu, kPspOk);
}

void apiSasSetVoicePCM(Cpu &cpu, HleContext &context) {
    // __sceSasSetVoicePCM(voice, addr, size, freq, loop).
    const u32 voice = argument(cpu, 0);
    const u32 addr = argument(cpu, 1);
    const u32 size = argument(cpu, 2);
    const u32 freq = argument(cpu, 3);
    const u32 loop = argument(cpu, 4);
    (void)context;
    SasVoiceState &v = getVoice(voice);
    v.voicePCM = addr;
    (void)size;
    (void)freq;
    (void)loop;
    returnValue(cpu, kPspOk);
}

} // namespace

void registerAudioApis(HleRegistry &registry) {
    registry.registerFunction("sceAudioOutput2Reserve", &apiAudioOutput2Reserve);
    registry.registerFunction("sceAudioOutput2Release", &apiAudioOutput2Release);
    registry.registerFunction("sceAudioOutput2OutputBlocking",
                              &apiAudioOutput2OutputBlocking);
    registry.registerFunction("sceAudioOutput2GetRestSample",
                              &apiAudioOutput2GetRestSample);
    registry.registerFunction("sceAudioChReserve", &apiAudioChReserve);
    registry.registerFunction("sceAudioChRelease", &apiAudioChRelease);
    registry.registerFunction("sceAudioSetChannelDataLen", &apiAudioSetChannelDataLen);
    registry.registerFunction("sceAudioGetChannelRestLength",
                              &apiAudioGetChannelRestLength);
    registry.registerFunction("sceAudioChangeChannelConfig",
                              &apiAudioChangeChannelConfig);
    registry.registerFunction("sceAudioChangeChannelVolume",
                              &apiAudioChangeChannelVolume);
    registry.registerFunction("sceAtracSetData", &apiAtracSetData);
    registry.registerFunction("sceAtracGetMaxSample", &apiAtracGetMaxSample);
    registry.registerFunction("sceAtracGetRemainingSamples",
                              &apiAtracGetRemainingSamples);

    registry.registerFunction("__sceSasInit", &apiSasInit);
    registry.registerFunction("__sceSasGetOutputmode", &apiSasGetOutputMode);
    registry.registerFunction("__sceSasSetOutputmode", &apiSasSetOutputMode);
    registry.registerFunction("__sceSasRevType", &apiSasRevType);
    registry.registerFunction("__sceSasRevParam", &apiSasRevParam);
    registry.registerFunction("__sceSasRevEVOL", &apiSasRevEVOL);
    registry.registerFunction("__sceSasRevVON", &apiSasRevVON);

    registry.registerFunction("sceAudioOutputBlocking", &apiAudioOutputBlocking);
    registry.registerFunction("sceAudioOutputPanned", &apiAudioOutputPanned);
    registry.registerFunction("sceAudioOutputPannedBlocking", &apiAudioOutputPannedBlocking);
    registry.registerFunction("sceAtracReinit", &apiAtracReinit);
    registry.registerFunction("sceAtracSetMOutHalfwayBuffer", &apiAtracSetMOutHalfwayBuffer);
    registry.registerFunction("sceAtracGetStreamDataInfo", &apiAtracGetStreamDataInfo);
    registry.registerFunction("sceAtracReleaseAtracID", &apiAtracReleaseAtracID);
    registry.registerFunction("sceAtracDecodeData", &apiAtracDecodeData);
    registry.registerFunction("sceAtracGetAtracID", &apiAtracGetAtracID);
    registry.registerFunction("sceAtracAddStreamData", &apiAtracAddStreamData);
    registry.registerFunction("sceAtracSetLoopNum", &apiAtracSetLoopNum);
    registry.registerFunction("sceAtracGetRemainFrame", &apiAtracGetRemainFrame);
    registry.registerFunction("sceAtracGetSoundSample", &apiAtracGetSoundSample);
    registry.registerFunction("sceAtracGetNextDecodePosition", &apiAtracGetNextDecodePosition);
    registry.registerFunction("__sceSasSetADSR", &apiSasSetADSR);
    registry.registerFunction("__sceSasGetAllEnvelopeHeights", &apiSasGetAllEnvelopeHeights);
    registry.registerFunction("__sceSasGetPauseFlag", &apiSasGetPauseFlag);
    registry.registerFunction("__sceSasSetVolume", &apiSasSetVolume);
    registry.registerFunction("__sceSasCoreWithMix", &apiSasCoreWithMix);
    registry.registerFunction("__sceSasSetSL", &apiSasSetSL);
    registry.registerFunction("__sceSasGetEndFlag", &apiSasGetEndFlag);
    registry.registerFunction("__sceSasGetEnvelopeHeight", &apiSasGetEnvelopeHeight);
    registry.registerFunction("__sceSasSetKeyOn", &apiSasSetKeyOn);
    registry.registerFunction("__sceSasSetPause", &apiSasSetPause);
    registry.registerFunction("__sceSasSetVoice", &apiSasSetVoice);
    registry.registerFunction("__sceSasSetADSRmode", &apiSasSetADSRmode);
    registry.registerFunction("__sceSasSetKeyOff", &apiSasSetKeyOff);
    registry.registerFunction("__sceSasCore", &apiSasCore);
    registry.registerFunction("__sceSasSetPitch", &apiSasSetPitch);
    registry.registerFunction("__sceSasSetNoise", &apiSasSetNoise);
    registry.registerFunction("__sceSasGetGrain", &apiSasGetGrain);
    registry.registerFunction("__sceSasSetSimpleADSR", &apiSasSetSimpleADSR);
    registry.registerFunction("__sceSasSetGrain", &apiSasSetGrain);
    registry.registerFunction("__sceSasSetVoicePCM", &apiSasSetVoicePCM);
}

} // namespace psp
} // namespace gameport
