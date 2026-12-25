// api_graphic.cpp - the PSP's display, geometry engine and control APIs.
//
// The geometry engine is not emulated: the game builds display lists that
// the PSP's own hardware would run. The port replaces the list with a
// command buffer the host can translate into OpenGL ES calls, so the list
// itself is stored verbatim and the calls that consume it are answered
// without doing any work.

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "psp/api_common.h"

namespace gameport {
namespace psp {

namespace {

// The number the firmware gives a display list.
//
// The engine numbers its lists from zero, but the number the game gets
// back has a marker in it so that a list number cannot be mistaken for
// an error code. The game hands the number back when it moves the stall
// address of a list on, so the marker has to be taken off again first.
constexpr u32 kGeListIdMagic = 0x35000000;

// The states sceGeListSync and sceGeDrawSync report.
constexpr u32 kGeListCompleted = 0;
constexpr u32 kGeListQueued = 1;
constexpr u32 kGeListDrawing = 2;
constexpr u32 kGeListStalling = 3;
constexpr u32 kGeListPaused = 4;

// Whether the lists the game hands to the engine are written to the
// log. The environment variable holds the number of lists to trace, and
// GAMEPORT_GE_TRACE_AFTER how many lists to let pass first, so that a
// frame from the middle of the run can be looked at without paying for
// the log of every frame before it.
bool traceEnqueue() {
    static const int count = []() {
        const char *value = std::getenv("GAMEPORT_GE_TRACE");
        return value != nullptr ? std::atoi(value) : 0;
    }();
    static const int after = []() {
        const char *value = std::getenv("GAMEPORT_GE_TRACE_AFTER");
        return value != nullptr ? std::atoi(value) : 0;
    }();
    static int enqueued = 0;
    static int traced = 0;
    const int index = enqueued++;
    if (count <= 0 || traced >= count || index < after) {
        return false;
    }
    ++traced;
    return true;
}

// Writes one line per display list the game hands over: how many commands
// the list ran, how many draws it made and how many pixels those draws
// lit. GAMEPORT_GE_LISTS holds how many lines to write, so that a frame
// in the middle of the run can be looked at without a log of every list
// before it.
void logListSummary(HleContext &context, u32 list, u32 stall) {
    static const long limit = []() {
        const char *value = std::getenv("GAMEPORT_GE_LISTS");
        return value != nullptr ? std::atol(value) : 0L;
    }();
    static long written = 0;
    if (limit <= 0 || written >= limit || context.ge == nullptr) {
        return;
    }
    static u64 lastCommand = 0;
    static u64 lastDraw = 0;
    static u64 lastPixel = 0;
    static u64 lastCulled = 0;
    const u64 command = context.ge->commandCount();
    const u64 draw = context.ge->drawCount();
    const u64 pixel = context.ge->pixelCount();
    const u64 culled = context.ge->culledCount();
    std::printf("ge: list %ld 0x%08X stall 0x%08X commands %llu draws %llu "
                "pixels %llu culled %llu\n",
                written, list, stall,
                static_cast<unsigned long long>(command - lastCommand),
                static_cast<unsigned long long>(draw - lastDraw),
                static_cast<unsigned long long>(pixel - lastPixel),
                static_cast<unsigned long long>(culled - lastCulled));
    lastCommand = command;
    lastDraw = draw;
    lastPixel = pixel;
    lastCulled = culled;
    ++written;
}

void apiDisplaySetMode(Cpu &cpu, HleContext &context) {
    // sceDisplaySetMode(displayMode, width, height).
    const u32 displayMode = argument(cpu, 0);
    const u32 width = argument(cpu, 1);
    const u32 height = argument(cpu, 2);
    (void)displayMode;
    if (context.ge != nullptr) {
        context.ge->setDisplaySize(width, height);
    }
    returnValue(cpu, kPspOk);
}

void apiDisplaySetFrameBuf(Cpu &cpu, HleContext &context) {
    // sceDisplaySetFrameBuf(address, stride, format, sync).
    //
    // The address is a pointer into the video RAM, the stride is the
    // number of pixels in a row and the format says how many bits each
    // pixel takes.
    const u32 address = argument(cpu, 0);
    const u32 stride = argument(cpu, 1);
    const u32 format = argument(cpu, 2);
    const u32 sync = argument(cpu, 3);
    (void)sync;
    if (context.ge != nullptr) {
        context.ge->setDisplayFramebuffer(address, stride, format);
    }
    returnValue(cpu, kPspOk);
}

void apiDisplayWaitVblankStart(Cpu &cpu, HleContext &context) {
    // The call blocks until the start of the next vertical blank. On the
    // PSP the thread sleeps in the meantime, so the other threads get
    // their turn.
    returnValue(cpu, kPspOk);
    context.waitForVblank();
}

void apiDisplaySetVblankCallback(Cpu &cpu, HleContext &context) {
    const u32 number = argument(cpu, 0);
    const u32 function = argument(cpu, 1);
    (void)number;
    context.vblankCallback = function;
    returnValue(cpu, kPspOk);
}

void apiGeDrawSync(Cpu &cpu, HleContext &context) {
    // sceGeDrawSync(mode).
    //
    // With mode zero the call waits until the engine has finished
    // everything it was given, and the lists that have finished are
    // freed so that the engine can use their numbers again. With mode
    // one the call only says where the engine has got to.
    const u32 mode = argument(cpu, 0);
    if (context.ge == nullptr) {
        returnValue(cpu, kPspOk);
        return;
    }
    if (mode == 0) {
        context.ge->completeAllLists();
        returnValue(cpu, kPspOk);
        return;
    }
    returnValue(cpu, static_cast<s32>(context.ge->drawSyncState()));
}

void apiGeListSync(Cpu &cpu, HleContext &context) {
    // sceGeListSync(list, mode).
    //
    // With mode zero the call waits for the list to finish. The engine
    // here runs the lists as the game hands them over, so a list that
    // has not finished is one the game is still filling in and there is
    // nothing to wait for.
    const u32 list = argument(cpu, 0);
    const u32 mode = argument(cpu, 1);
    if (context.ge == nullptr) {
        returnValue(cpu, kPspOk);
        return;
    }
    const int id = static_cast<int>(list ^ kGeListIdMagic);
    if (mode == 0) {
        returnValue(cpu, static_cast<s32>(kGeListCompleted));
        return;
    }
    returnValue(cpu, static_cast<s32>(context.ge->listSyncState(id)));
}

void apiGeListEnQueue(Cpu &cpu, HleContext &context) {
    // sceGeListEnQueue(list, stall, callback, parameters).
    //
    // The list is the display list the game built, the stall is the
    // address the engine may not pass and the callback is the
    // interrupt handler for the list.
    //
    // The game hands the list over before it has filled it in, so the
    // engine stops at the stall address and waits there until the game
    // moves the stall address on.
    const u32 list = argument(cpu, 0);
    const u32 stall = argument(cpu, 1);
    const u32 callback = argument(cpu, 2);
    const u32 parameters = argument(cpu, 3);
    if (context.ge == nullptr) {
        returnValue(cpu, static_cast<s32>(kGeListIdMagic));
        return;
    }
    if (traceEnqueue()) {
        // The first words of the list, so that the list the game
        // built can be looked at.
        std::printf("ge: enqueue list 0x%08X stall 0x%08X from pc 0x%08X\n",
                    list, stall, cpu.pc());
        // The most recent calls, so that the code that built the list can
        // be found; the guest's stack itself is not walked here.
        const std::vector<u32> &calls = cpu.callStack();
        const size_t first = calls.size() > 8 ? calls.size() - 8 : 0;
        for (size_t index = first; index < calls.size(); ++index) {
            std::printf("ge:   called from 0x%08X\n", calls[index]);
        }
        const u8 *bytes = context.memory != nullptr
                             ? context.memory->hostPointer(list)
                             : nullptr;
        if (bytes != nullptr) {
            for (u32 word = 0; word < 16; ++word) {
                u32 value = 0;
                std::memcpy(&value, bytes + word * 4, sizeof(value));
                std::printf("ge:   %08X  %08X\n", list + word * 4, value);
            }
        }
    }
    const int id = context.ge->enqueueList(list, stall, callback, parameters);
    logListSummary(context, list, stall);
    // The engine hands back the number of the list.
    returnValue(cpu, static_cast<s32>(kGeListIdMagic ^ static_cast<u32>(id)));
}

void apiGeListEnQueueHead(Cpu &cpu, HleContext &context) {
    // The same as sceGeListEnQueue, but the list jumps to the front of
    // the queue.
    const u32 list = argument(cpu, 0);
    const u32 stall = argument(cpu, 1);
    const u32 callback = argument(cpu, 2);
    const u32 parameters = argument(cpu, 3);
    if (context.ge == nullptr) {
        returnValue(cpu, static_cast<s32>(kGeListIdMagic));
        return;
    }
    const int id = context.ge->enqueueList(list, stall, callback, parameters, true);
    returnValue(cpu, static_cast<s32>(kGeListIdMagic ^ static_cast<u32>(id)));
}

void apiGeListUpdateStallAddr(Cpu &cpu, HleContext &context) {
    // sceGeListUpdateStallAddr(list, stall).
    //
    // The game has filled the list in up to the new stall address, so
    // the engine may now run on that far.
    const u32 list = argument(cpu, 0);
    const u32 stall = argument(cpu, 1);
    if (context.ge == nullptr) {
        returnValue(cpu, kPspOk);
        return;
    }
    const int id = static_cast<int>(list ^ kGeListIdMagic);
    if (context.ge->updateStall(id, stall)) {
        returnValue(cpu, kPspOk);
        return;
    }
    returnValue(cpu, static_cast<s32>(0x80000025));
}

void apiGeEdramGetSize(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, 0x200000);
}

void apiGeEdramGetAddr(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, 0x04000000);
}

void apiGeEdramSetAddrTranslation(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiGeGetCmd(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, 0);
}

void apiGeSetCallback(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiGeUnsetCallback(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiGeSaveContext(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 address = argument(cpu, 0);
    const u32 size = argument(cpu, 1);
    (void)address;
    (void)size;
    returnValue(cpu, kPspOk);
}

void apiGeRestoreContext(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 address = argument(cpu, 0);
    const u32 size = argument(cpu, 1);
    (void)address;
    (void)size;
    returnValue(cpu, kPspOk);
}

void apiGeContinue(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiCtrlSetSamplingMode(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 mode = argument(cpu, 0);
    (void)mode;
    returnValue(cpu, kPspOk);
}

void apiCtrlReadBufferPositive(Cpu &cpu, HleContext &context) {
    const u32 address = argument(cpu, 0);
    const u32 count = argument(cpu, 1);
    // SceCtrlData is 16 bytes: TimeStamp (4), Buttons (4), Lx (1), Ly (1), Rsrv (6).
    constexpr u32 kSceCtrlDataSize = 16;
    // The port does not wire touch/gamepad input to sceCtrl yet, so clear all records.
    if (context.memory != nullptr && address != 0 && count > 0) {
        const u64 byteCount = static_cast<u64>(count) * kSceCtrlDataSize;
        if (byteCount <= 0x10000u) {
            context.memory->fill(address, 0, static_cast<u32>(byteCount));
        }
    }
    returnValue(cpu, kPspOk);
}

} // namespace

void registerGraphicApis(HleRegistry &registry) {
    registry.registerFunction("sceDisplaySetMode", &apiDisplaySetMode);
    registry.registerFunction("sceDisplaySetFrameBuf", &apiDisplaySetFrameBuf);
    registry.registerFunction("sceDisplayWaitVblankStart", &apiDisplayWaitVblankStart);
    registry.registerFunction("sceDisplaySetVblankCallback",
                              &apiDisplaySetVblankCallback);
    registry.registerFunction("sceGeDrawSync", &apiGeDrawSync);
    registry.registerFunction("sceGeListSync", &apiGeListSync);
    registry.registerFunction("sceGeListEnQueue", &apiGeListEnQueue);
    registry.registerFunction("sceGeListEnQueueHead", &apiGeListEnQueueHead);
    registry.registerFunction("sceGeListUpdateStallAddr", &apiGeListUpdateStallAddr);
    registry.registerFunction("sceGeEdramGetSize", &apiGeEdramGetSize);
    registry.registerFunction("sceGeEdramGetAddr", &apiGeEdramGetAddr);
    registry.registerFunction("sceGeEdramSetAddrTranslation", &apiGeEdramSetAddrTranslation);
    registry.registerFunction("sceGeGetCmd", &apiGeGetCmd);
    registry.registerFunction("sceGeSetCallback", &apiGeSetCallback);
    registry.registerFunction("sceGeUnsetCallback", &apiGeUnsetCallback);
    registry.registerFunction("sceGeSaveContext", &apiGeSaveContext);
    registry.registerFunction("sceGeRestoreContext", &apiGeRestoreContext);
    registry.registerFunction("sceGeContinue", &apiGeContinue);
    registry.registerFunction("sceCtrlSetSamplingMode", &apiCtrlSetSamplingMode);
    registry.registerFunction("sceCtrlReadBufferPositive", &apiCtrlReadBufferPositive);
}

} // namespace psp
} // namespace gameport
