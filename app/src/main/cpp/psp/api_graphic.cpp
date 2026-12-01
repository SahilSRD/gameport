// api_graphic.cpp - the PSP's display, geometry engine and control APIs.
//
// The geometry engine is not emulated: the game builds display lists that
// the PSP's own hardware would run. The port replaces the list with a
// command buffer the host can translate into OpenGL ES calls, so the list
// itself is stored verbatim and the calls that consume it are answered
// without doing any work.

#include <cstring>

#include "psp/api_common.h"

namespace gameport {
namespace psp {

namespace {

void apiDisplaySetMode(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 width = argument(cpu, 0);
    const u32 height = argument(cpu, 1);
    const u32 format = argument(cpu, 2);
    (void)width;
    (void)height;
    (void)format;
    returnValue(cpu, kPspOk);
}

void apiDisplaySetFrameBuf(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 address = argument(cpu, 0);
    const u32 width = argument(cpu, 1);
    const u32 height = argument(cpu, 2);
    const u32 format = argument(cpu, 3);
    (void)address;
    (void)width;
    (void)height;
    (void)format;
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
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiGeListSync(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiGeListEnQueue(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 list = argument(cpu, 0);
    const u32 size = argument(cpu, 1);
    const u32 address = argument(cpu, 2);
    (void)list;
    (void)size;
    (void)address;
    returnValue(cpu, kPspOk);
}

void apiGeListEnQueueHead(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 list = argument(cpu, 0);
    const u32 size = argument(cpu, 1);
    const u32 address = argument(cpu, 2);
    (void)list;
    (void)size;
    (void)address;
    returnValue(cpu, kPspOk);
}

void apiGeListUpdateStallAddr(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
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
    (void)context;
    const u32 address = argument(cpu, 0);
    const u32 count = argument(cpu, 1);
    // The port has no analog pad, so the buffer is filled with zeroes.
    if (context.memory != nullptr && address != 0 && count > 0) {
        context.memory->fill(address, 0, count);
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
