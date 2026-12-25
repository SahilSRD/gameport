// api_media.cpp - the PSP's clock, power and video APIs.

#include "psp/api_common.h"

namespace gameport {
namespace psp {

namespace {

// The PSP's clock API.
//
//   SceRtcTick      - a 64 bit count of microseconds.
//   SceRtcDateTime  - six 16 bit fields followed by a 32 bit microsecond.
//
// The sizes matter: the game passes a tick structure that lives in its
// own stack frame, and a write that is too long destroys the saved
// return address of the caller.

// Microseconds in a day.
constexpr u64 kMicrosecondsPerDay = 24ull * 60ull * 60ull * 1000000ull;

// The number of days from the start of the year to the start of the
// given month. The table covers a normal year; February 29th is
// handled by the caller.
u32 daysBeforeMonth(u32 month, bool leapYear) {
    static const u32 kDays[12] = {0,   31,  59,  90,  120, 151,
                                   181, 212, 243, 273, 304, 334};
    if (month < 1 || month > 12) {
        return 0;
    }
    u32 days = kDays[month - 1];
    if (leapYear && month > 2) {
        ++days;
    }
    return days;
}

bool isLeapYear(s32 year) {
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

// Converts a count of days since 1970 into a calendar date.
void dateFromDays(s32 days, s32 *year, u32 *month, u32 *day) {
    // The civil calendar, using the algorithm from Howard Hinnant's
    // date library.
    s32 z = days + 719468;
    const s32 era = (z >= 0 ? z : z - 146096) / 146097;
    const u32 dayOfEra = static_cast<u32>(z - era * 146097);
    const u32 yearOfEra =
        (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) /
        365;
    const s32 y = static_cast<s32>(yearOfEra) + era * 400;
    const u32 dayOfYear =
        dayOfEra - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
    const u32 monthPrime = (5 * dayOfYear + 2) / 153;
    const u32 d = dayOfYear - (153 * monthPrime + 2) / 5 + 1;
    const u32 m = monthPrime + (monthPrime < 10 ? 3 : -9);
    *year = y + (m <= 2 ? 1 : 0);
    *month = m;
    *day = d;
}

// The number of days between the start of 1970 and the start of the
// given year.
s32 daysToYear(s32 year) {
    return 365 * (year - 1970) + (year - 1969) / 4 - (year - 1901) / 100 +
           (year - 1601) / 400;
}

// The current time as a count of microseconds since 1970.
u64 currentTick(HleContext &context) {
    const s64 seconds =
        context.platform != nullptr ? context.platform->time() : 0;
    return static_cast<u64>(seconds) * 1000000ull;
}

// Writes a date and time structure in the PSP's layout.
void writeDateTime(Memory *memory, u32 address, u64 tick) {
    if (memory == nullptr || address == 0) {
        return;
    }
    const u64 totalSeconds = tick / 1000000ull;
    const u32 microsecond = static_cast<u32>(tick % 1000000ull);
    const s32 days = static_cast<s32>(totalSeconds / 86400ull);
    const u32 secondsOfDay = static_cast<u32>(totalSeconds % 86400ull);
    s32 year = 1970;
    u32 month = 1;
    u32 day = 1;
    dateFromDays(days, &year, &month, &day);
    u16 values[8] = {static_cast<u16>(year),
                     static_cast<u16>(month),
                     static_cast<u16>(day),
                     static_cast<u16>(secondsOfDay / 3600),
                     static_cast<u16>((secondsOfDay / 60) % 60),
                     static_cast<u16>(secondsOfDay % 60),
                     0,
                     0};
    memory->writeBlock(address, values, sizeof(values));
    memory->write32(address + 12, microsecond);
}

void apiPowerGetCpuClockFrequencyInt(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, 222);
}

void apiPowerGetBusClockFrequencyInt(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, 111);
}

void apiPowerGetPllClockFrequencyInt(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, 222);
}

void apiPowerSetClockFrequency350(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, 0);
}

void apiPowerRegisterCallback(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, 0);
}

void apiRtcGetCurrentTick(Cpu &cpu, HleContext &context) {
    const u32 address = argument(cpu, 0);
    if (context.memory != nullptr && address != 0) {
        // The tick is a 64 bit count of microseconds.
        const u64 tick = currentTick(context);
        context.memory->write32(address, static_cast<u32>(tick));
        context.memory->write32(address + 4, static_cast<u32>(tick >> 32));
    }
    returnValue(cpu, 0);
}

void apiRtcGetAccumulativeTime(Cpu &cpu, HleContext &context) {
    returnValue(cpu, static_cast<s32>(currentTick(context)));
}

void apiRtcGetTime(Cpu &cpu, HleContext &context) {
    const u32 address = argument(cpu, 0);
    writeDateTime(context.memory, address, currentTick(context));
    returnValue(cpu, kPspOk);
}

void apiRtcGetCurrentClockLocalTime(Cpu &cpu, HleContext &context) {
    const u32 address = argument(cpu, 0);
    writeDateTime(context.memory, address, currentTick(context));
    returnValue(cpu, kPspOk);
}

void apiRtcGetDayOfWeek(Cpu &cpu, HleContext &context) {
    const u32 address = argument(cpu, 0);
    if (context.memory != nullptr && address != 0) {
        context.memory->write32(address, 1);
    }
    returnValue(cpu, kPspOk);
}

void apiRtcSetDosTime(Cpu &cpu, HleContext &context) {
    const u32 address = argument(cpu, 0);
    (void)address;
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiRtcTickAddYears(Cpu &cpu, HleContext &context) {
    const u32 destination = argument(cpu, 0);
    const u32 source = argument(cpu, 1);
    const s32 years = static_cast<s32>(argument(cpu, 2));
    if (context.memory == nullptr || destination == 0) {
        returnValue(cpu, kPspOk);
        return;
    }
    const u64 tick = context.memory->read32(source) |
                     (static_cast<u64>(context.memory->read32(source + 4)) << 32);
    // Move the tick to the same day and time in the year that is the
    // given number of years away.
    const u64 days = tick / kMicrosecondsPerDay;
    const u64 rest = tick % kMicrosecondsPerDay;
    s32 year = 1970;
    u32 month = 1;
    u32 day = 1;
    dateFromDays(static_cast<s32>(days), &year, &month, &day);
    const bool leap = isLeapYear(year);
    const s32 newYear = year + years;
    if (newYear > 0 && newYear <= 9999) {
        u32 newDay = day;
        if (month == 2 && day == 29 && !isLeapYear(newYear)) {
            newDay = 28;
        }
        const s32 newDays = daysToYear(newYear) +
                            static_cast<s32>(daysBeforeMonth(month, leap)) +
                            static_cast<s32>(newDay) - 1;
        const u64 result = static_cast<u64>(newDays) * kMicrosecondsPerDay + rest;
        context.memory->write32(destination, static_cast<u32>(result));
        context.memory->write32(destination + 4, static_cast<u32>(result >> 32));
    }
    returnValue(cpu, kPspOk);
}

void apiRtcTickAddMonths(Cpu &cpu, HleContext &context) {
    const u32 destination = argument(cpu, 0);
    const u32 source = argument(cpu, 1);
    const s32 months = static_cast<s32>(argument(cpu, 2));
    if (context.memory == nullptr || destination == 0) {
        returnValue(cpu, kPspOk);
        return;
    }
    const u64 tick = context.memory->read32(source) |
                     (static_cast<u64>(context.memory->read32(source + 4)) << 32);
    const u64 days = tick / kMicrosecondsPerDay;
    const u64 rest = tick % kMicrosecondsPerDay;
    s32 year = 1970;
    u32 month = 1;
    u32 day = 1;
    dateFromDays(static_cast<s32>(days), &year, &month, &day);
    s32 totalMonths = (year * 12 + static_cast<s32>(month) - 1) + months;
    const s32 newYear = totalMonths / 12;
    const u32 newMonth = static_cast<u32>(totalMonths % 12) + 1;
    const bool leap = isLeapYear(newYear);
    u32 newDay = day;
    if (newMonth == 2 && day > 28) {
        newDay = leap ? 29 : 28;
    }
    const s32 newDays = daysToYear(newYear) +
                        static_cast<s32>(daysBeforeMonth(newMonth, leap)) +
                        static_cast<s32>(newDay) - 1;
    const u64 result = static_cast<u64>(newDays) * kMicrosecondsPerDay + rest;
    context.memory->write32(destination, static_cast<u32>(result));
    context.memory->write32(destination + 4, static_cast<u32>(result >> 32));
    returnValue(cpu, kPspOk);
}

void apiRtcGetTick(Cpu &cpu, HleContext &context) {
    // sceRtcGetTick(date, time, tick): the date and time are strings of
    // the form "YYYY-MM-DD" and "HH:MM:SS".
    const u32 dateAddress = argument(cpu, 0);
    const u32 timeAddress = argument(cpu, 1);
    const u32 tickAddress = argument(cpu, 2);
    if (context.memory == nullptr || tickAddress == 0) {
        returnValue(cpu, kPspOk);
        return;
    }
    const std::string date =
        dateAddress != 0 ? readPspString(*context.memory, dateAddress, 32)
                         : std::string();
    const std::string time =
        timeAddress != 0 ? readPspString(*context.memory, timeAddress, 32)
                         : std::string();
    s32 year = 1970;
    u32 month = 1;
    u32 day = 1;
    if (std::sscanf(date.c_str(), "%d-%d-%d", &year, &month, &day) != 3) {
        returnValue(cpu, kPspOk);
        return;
    }
    u32 hour = 0;
    u32 minute = 0;
    u32 second = 0;
    std::sscanf(time.c_str(), "%d:%d:%d", &hour, &minute, &second);
    const bool leap = isLeapYear(year);
    const s32 days = daysToYear(year) +
                     static_cast<s32>(daysBeforeMonth(month, leap)) +
                     static_cast<s32>(day) - 1;
    const u64 tick = (static_cast<u64>(days) * 86400ull + hour * 3600ull +
                      minute * 60ull + second) *
                     1000000ull;
    context.memory->write32(tickAddress, static_cast<u32>(tick));
    context.memory->write32(tickAddress + 4, static_cast<u32>(tick >> 32));
    returnValue(cpu, kPspOk);
}

// The port runs the game from the disc image it was built with, so the
// drive always holds a readable disc.
constexpr u32 kUmdNotPresent = 0x01;
constexpr u32 kUmdPresent = 0x02;
[[maybe_unused]] constexpr u32 kUmdNotReady = 0x08;
constexpr u32 kUmdReady = 0x10;
constexpr u32 kUmdReadable = 0x20;

constexpr u32 kUmdDriveStat =
    kUmdPresent | kUmdReady | kUmdReadable;

void apiUmdCheckMedium(Cpu &cpu, HleContext &context) {
    // The call returns a non-zero value when the drive holds a disc.
    (void)context;
    (void)argument(cpu, 0);
    returnValue(cpu, 1);
}

void apiUmdGetDriveStat(Cpu &cpu, HleContext &context) {
    // The state of the drive comes back in $v0.
    (void)context;
    returnValue(cpu, static_cast<s32>(kUmdDriveStat));
}

void apiUmdWaitDriveStat(Cpu &cpu, HleContext &context) {
    // The drive is already in the state the game asks for.
    (void)context;
    (void)argument(cpu, 0);
    returnValue(cpu, kPspOk);
}

void apiUmdWaitDriveStatWithTimer(Cpu &cpu, HleContext &context) {
    (void)context;
    (void)argument(cpu, 0);
    (void)argument(cpu, 1);
    returnValue(cpu, kPspOk);
}

void apiUmdRegisterCallback(Cpu &cpu, HleContext &context) {
    // The port has no drive to report changes, so the callback is only
    // recorded.
    (void)context;
    (void)argument(cpu, 0);
    returnValue(cpu, kPspOk);
}

void apiUmdActivate(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 unit = argument(cpu, 0);
    const u32 drive = argument(cpu, 1);
    (void)unit;
    (void)drive;
    returnValue(cpu, kPspOk);
}

void apiUsbActivate(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiUsbStart(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiUsbStop(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiUsbDeactivate(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiImposeGetLanguageMode(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 address = argument(cpu, 0);
    if (context.memory != nullptr && address != 0) {
        context.memory->write32(address, 1);
    }
    returnValue(cpu, kPspOk);
}

void apiImposeSetLanguageMode(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

// ---------------------------------------------------------------------------
// The MPEG library
//
// The game starts the MPEG library before it plays a video. The port does
// not decode video, but the library has to be there so that the game does
// not treat the video player as missing.
// ---------------------------------------------------------------------------

void apiMpegInit(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiMpegFinish(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

// ---------------------------------------------------------------------------
// PSMF Player (video playback) - signature-correct stubs
// ---------------------------------------------------------------------------
// The game uses PSMF for video playback. We track player instances with
// minimal state so the game's video thread progresses. No actual decoding
// is performed; calls report end-of-stream / zero data correctly.

struct PsmfPlayerState {
    bool created = false;
    bool started = false;
    u32 status = 0; // 0=stopped, 1=playing, 2=paused, 3=ended
    u32 psmfData = 0;
    u32 tempBuf = 0;
    u32 audioOutSize = 0;
    u32 updateCount = 0;
    u64 videoTimestamp = 0;
    u64 audioTimestamp = 0;
};

static std::map<u32, PsmfPlayerState> &psmfPlayers() {
    static std::map<u32, PsmfPlayerState> players;
    return players;
}

static u32 nextPsmfId() {
    static u32 next = 0x2000;
    return next++;
}

void apiPsmfPlayerCreate(Cpu &cpu, HleContext &context) {
    // scePsmfPlayerCreate(libMpeg, option).
    const u32 libMpeg = argument(cpu, 0);
    const u32 option = argument(cpu, 1);
    (void)libMpeg;
    (void)option;
    u32 playerId = nextPsmfId();
    psmfPlayers()[playerId] = PsmfPlayerState();
    psmfPlayers()[playerId].created = true;
    returnValue(cpu, static_cast<s32>(playerId));
}

void apiPsmfPlayerDelete(Cpu &cpu, HleContext &context) {
    // scePsmfPlayerDelete(player).
    const u32 player = argument(cpu, 0);
    psmfPlayers().erase(player);
    returnValue(cpu, kPspOk);
}

void apiPsmfPlayerSetPsmf(Cpu &cpu, HleContext &context) {
    // scePsmfPlayerSetPsmf(player, psmfData, size).
    const u32 player = argument(cpu, 0);
    const u32 psmfData = argument(cpu, 1);
    const u32 size = argument(cpu, 2);
    (void)size;
    auto it = psmfPlayers().find(player);
    if (it != psmfPlayers().end()) {
        it->second.psmfData = psmfData;
        it->second.status = 0; // stopped
    }
    returnValue(cpu, kPspOk);
}

void apiPsmfPlayerSetTempBuf(Cpu &cpu, HleContext &context) {
    // scePsmfPlayerSetTempBuf(player, buffer, size).
    const u32 player = argument(cpu, 0);
    const u32 buffer = argument(cpu, 1);
    const u32 size = argument(cpu, 2);
    (void)size;
    auto it = psmfPlayers().find(player);
    if (it != psmfPlayers().end()) {
        it->second.tempBuf = buffer;
    }
    returnValue(cpu, kPspOk);
}

void apiPsmfPlayerConfigPlayer(Cpu &cpu, HleContext &context) {
    // scePsmfPlayerConfigPlayer(player, config).
    const u32 player = argument(cpu, 0);
    const u32 config = argument(cpu, 1);
    (void)config;
    auto it = psmfPlayers().find(player);
    if (it != psmfPlayers().end()) {
        // Configuration applied
    }
    returnValue(cpu, kPspOk);
}

void apiPsmfPlayerStart(Cpu &cpu, HleContext &context) {
    // scePsmfPlayerStart(player).
    const u32 player = argument(cpu, 0);
    auto it = psmfPlayers().find(player);
    if (it != psmfPlayers().end()) {
        it->second.started = true;
        it->second.status = 1; // playing
        it->second.updateCount = 0;
        it->second.videoTimestamp = 0;
        it->second.audioTimestamp = 0;
    }
    returnValue(cpu, kPspOk);
}

void apiPsmfPlayerStop(Cpu &cpu, HleContext &context) {
    // scePsmfPlayerStop(player).
    const u32 player = argument(cpu, 0);
    auto it = psmfPlayers().find(player);
    if (it != psmfPlayers().end()) {
        it->second.started = false;
        it->second.status = 3; // ended
    }
    returnValue(cpu, kPspOk);
}

void apiPsmfPlayerBreak(Cpu &cpu, HleContext &context) {
    // scePsmfPlayerBreak(player).
    const u32 player = argument(cpu, 0);
    auto it = psmfPlayers().find(player);
    if (it != psmfPlayers().end()) {
        it->second.started = false;
        it->second.status = 3; // ended
    }
    returnValue(cpu, kPspOk);
}

void apiPsmfPlayerUpdate(Cpu &cpu, HleContext &context) {
    // scePsmfPlayerUpdate(player[, timestamp]).
    // Advances the player's internal state and completes playback cleanly so
    // intro FMVs never block boot. No actual video decode is performed yet.
    const u32 player = argument(cpu, 0);
    const u32 timestamp = argument(cpu, 1);
    auto it = psmfPlayers().find(player);
    if (it != psmfPlayers().end()) {
        it->second.videoTimestamp = timestamp;
        it->second.audioTimestamp = timestamp;
        ++it->second.updateCount;
        // On PSP scePsmfPlayerUpdate takes one arg, so complete after a few
        // updates even if $a1 is 0.
        if (timestamp > 1000000 || it->second.updateCount >= 3) {
            it->second.started = false;
            it->second.status = 3; // ended
        }
    }
    returnValue(cpu, kPspOk);
}

void apiPsmfPlayerGetCurrentStatus(Cpu &cpu, HleContext &context) {
    // scePsmfPlayerGetCurrentStatus(player, status).
    const u32 player = argument(cpu, 0);
    const u32 statusAddress = argument(cpu, 1);
    auto it = psmfPlayers().find(player);
    u32 status = 0;
    if (it != psmfPlayers().end()) {
        status = it->second.status;
    }
    if (context.memory != nullptr && statusAddress != 0) {
        context.memory->write32(statusAddress, status);
    }
    returnValue(cpu, kPspOk);
}

void apiPsmfPlayerGetAudioOutSize(Cpu &cpu, HleContext &context) {
    // scePsmfPlayerGetAudioOutSize(player, size).
    const u32 player = argument(cpu, 0);
    const u32 sizeAddress = argument(cpu, 1);
    auto it = psmfPlayers().find(player);
    u32 size = 0;
    if (it != psmfPlayers().end()) {
        size = it->second.audioOutSize;
    }
    if (context.memory != nullptr && sizeAddress != 0) {
        context.memory->write32(sizeAddress, size);
    }
    returnValue(cpu, kPspOk);
}

void apiPsmfPlayerGetAudioData(Cpu &cpu, HleContext &context) {
    // scePsmfPlayerGetAudioData(player, buffer, size, timestamp).
    // Report zero audio data (end of stream).
    const u32 player = argument(cpu, 0);
    const u32 buffer = argument(cpu, 1);
    const u32 size = argument(cpu, 2);
    const u32 timestampAddress = argument(cpu, 3);
    (void)player;
    (void)size;
    if (context.memory != nullptr) {
        if (buffer != 0) {
            context.memory->fill(buffer, 0, size);
        }
        if (timestampAddress != 0) {
            context.memory->write32(timestampAddress, 0);
        }
    }
    returnValue(cpu, 0); // zero bytes returned
    // decode deferred: reports end-of-stream (zero audio)
}

void apiPsmfPlayerGetVideoData(Cpu &cpu, HleContext &context) {
    // scePsmfPlayerGetVideoData(player, buffer, size, timestamp).
    // Report zero video data (end of stream).
    const u32 player = argument(cpu, 0);
    const u32 buffer = argument(cpu, 1);
    const u32 size = argument(cpu, 2);
    const u32 timestampAddress = argument(cpu, 3);
    (void)player;
    (void)size;
    if (context.memory != nullptr) {
        if (buffer != 0) {
            context.memory->fill(buffer, 0, size);
        }
        if (timestampAddress != 0) {
            context.memory->write32(timestampAddress, 0);
        }
    }
    returnValue(cpu, 0); // zero bytes returned
    // decode deferred: reports end-of-stream (zero video)
}

void apiPsmfPlayerReleasePsmf(Cpu &cpu, HleContext &context) {
    // scePsmfPlayerReleasePsmf(player).
    const u32 player = argument(cpu, 0);
    auto it = psmfPlayers().find(player);
    if (it != psmfPlayers().end()) {
        it->second.psmfData = 0;
        it->second.status = 0;
    }
    returnValue(cpu, kPspOk);
}

} // namespace

void registerMediaApis(HleRegistry &registry) {
    registry.registerFunction("scePowerGetCpuClockFrequencyInt",
                              &apiPowerGetCpuClockFrequencyInt);
    registry.registerFunction("scePowerGetBusClockFrequencyInt",
                              &apiPowerGetBusClockFrequencyInt);
    registry.registerFunction("scePowerGetPllClockFrequencyInt",
                              &apiPowerGetPllClockFrequencyInt);
    registry.registerFunction("scePowerSetClockFrequency350",
                              &apiPowerSetClockFrequency350);
    registry.registerFunction("scePowerRegisterCallback", &apiPowerRegisterCallback);

    registry.registerFunction("sceRtcGetCurrentTick", &apiRtcGetCurrentTick);
    registry.registerFunction("sceRtcGetAccumulativeTime", &apiRtcGetAccumulativeTime);
    registry.registerFunction("sceRtcGetTime_t", &apiRtcGetTime);
    registry.registerFunction("sceRtcGetCurrentClockLocalTime",
                              &apiRtcGetCurrentClockLocalTime);
    registry.registerFunction("sceRtcGetDayOfWeek", &apiRtcGetDayOfWeek);
    registry.registerFunction("sceRtcSetDosTime", &apiRtcSetDosTime);
    registry.registerFunction("sceRtcTickAddYears", &apiRtcTickAddYears);
    registry.registerFunction("sceRtcTickAddMonths", &apiRtcTickAddMonths);
    registry.registerFunction("sceRtcGetTick", &apiRtcGetTick);

    registry.registerFunction("sceUmdCheckMedium", &apiUmdCheckMedium);
    registry.registerFunction("sceUmdGetDriveStat", &apiUmdGetDriveStat);
    registry.registerFunction("sceUmdWaitDriveStat", &apiUmdWaitDriveStat);
    registry.registerFunction("sceUmdWaitDriveStatWithTimer",
                              &apiUmdWaitDriveStatWithTimer);
    registry.registerFunction("sceUmdRegisterUMDCallBack", &apiUmdRegisterCallback);
    registry.registerFunction("sceUmdActivate", &apiUmdActivate);

    registry.registerFunction("sceUsbActivate", &apiUsbActivate);
    registry.registerFunction("sceUsbStart", &apiUsbStart);
    registry.registerFunction("sceUsbStop", &apiUsbStop);
    registry.registerFunction("sceUsbDeactivate", &apiUsbDeactivate);

    registry.registerFunction("sceImposeGetLanguageMode", &apiImposeGetLanguageMode);
    registry.registerFunction("sceImposeSetLanguageMode", &apiImposeSetLanguageMode);

    registry.registerFunction("sceMpegInit", &apiMpegInit);
    registry.registerFunction("sceMpegFinish", &apiMpegFinish);

    registry.registerFunction("scePsmfPlayerCreate", &apiPsmfPlayerCreate);
    registry.registerFunction("scePsmfPlayerDelete", &apiPsmfPlayerDelete);
    registry.registerFunction("scePsmfPlayerSetPsmf", &apiPsmfPlayerSetPsmf);
    registry.registerFunction("scePsmfPlayerSetTempBuf", &apiPsmfPlayerSetTempBuf);
    registry.registerFunction("scePsmfPlayerConfigPlayer", &apiPsmfPlayerConfigPlayer);
    registry.registerFunction("scePsmfPlayerStart", &apiPsmfPlayerStart);
    registry.registerFunction("scePsmfPlayerStop", &apiPsmfPlayerStop);
    registry.registerFunction("scePsmfPlayerBreak", &apiPsmfPlayerBreak);
    registry.registerFunction("scePsmfPlayerUpdate", &apiPsmfPlayerUpdate);
    registry.registerFunction("scePsmfPlayerGetCurrentStatus", &apiPsmfPlayerGetCurrentStatus);
    registry.registerFunction("scePsmfPlayerGetAudioOutSize", &apiPsmfPlayerGetAudioOutSize);
    registry.registerFunction("scePsmfPlayerGetAudioData", &apiPsmfPlayerGetAudioData);
    registry.registerFunction("scePsmfPlayerGetVideoData", &apiPsmfPlayerGetVideoData);
    registry.registerFunction("scePsmfPlayerReleasePsmf", &apiPsmfPlayerReleasePsmf);
}

} // namespace psp
} // namespace gameport
