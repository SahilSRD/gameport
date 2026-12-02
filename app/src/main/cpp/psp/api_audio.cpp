// api_audio.cpp - the PSP's audio APIs.
//
// The game's sound is ATRAC3 in RIFF wrappers, which the sound tool
// extracts into plain WAV files. The port feeds those to the host's audio
// back end, so the PSP's own audio channels are stubbed out: the calls
// succeed, but no samples are mixed here.

#include "psp/api_common.h"

namespace gameport {
namespace psp {

namespace {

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
    (void)buffer;
    if (volume > 0xFFFFFu) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }
    if (!context.audio.reserved) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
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

void apiAtracSetData(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 id = argument(cpu, 0);
    const u32 data = argument(cpu, 1);
    const u32 bytes = argument(cpu, 2);
    (void)id;
    (void)data;
    (void)bytes;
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

    registry.registerStub("sceAudioOutputBlocking");
    registry.registerStub("sceAudioOutputPanned");
    registry.registerStub("sceAudioOutputPannedBlocking");
    registry.registerStub("sceAtracReinit");
    registry.registerStub("sceAtracSetMOutHalfwayBuffer");
    registry.registerStub("sceAtracGetStreamDataInfo");
    registry.registerStub("sceAtracReleaseAtracID");
    registry.registerStub("sceAtracDecodeData");
    registry.registerStub("sceAtracGetAtracID");
    registry.registerStub("sceAtracAddStreamData");
    registry.registerStub("sceAtracSetLoopNum");
    registry.registerStub("sceAtracGetRemainFrame");
    registry.registerStub("sceAtracGetSoundSample");
    registry.registerStub("sceAtracGetNextDecodePosition");
    registry.registerStub("__sceSasSetADSR");
    registry.registerStub("__sceSasGetAllEnvelopeHeights");
    registry.registerStub("__sceSasGetPauseFlag");
    registry.registerStub("__sceSasSetVolume");
    registry.registerStub("__sceSasCoreWithMix");
    registry.registerStub("__sceSasSetSL");
    registry.registerStub("__sceSasGetEndFlag");
    registry.registerStub("__sceSasGetEnvelopeHeight");
    registry.registerStub("__sceSasSetKeyOn");
    registry.registerStub("__sceSasSetPause");
    registry.registerStub("__sceSasSetVoice");
    registry.registerStub("__sceSasSetADSRmode");
    registry.registerStub("__sceSasSetKeyOff");
    registry.registerStub("__sceSasCore");
    registry.registerStub("__sceSasSetPitch");
    registry.registerStub("__sceSasSetNoise");
    registry.registerStub("__sceSasGetGrain");
    registry.registerStub("__sceSasSetSimpleADSR");
    registry.registerStub("__sceSasSetGrain");
    registry.registerStub("__sceSasSetVoicePCM");
}

} // namespace psp
} // namespace gameport
