// api_utility.cpp - the PSP's on screen keyboard, message dialog and
// savedata APIs.

#include "psp/api_common.h"

namespace gameport {
namespace psp {

namespace {

void apiUtilityGetSystemParamInt(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 id = argument(cpu, 0);
    const u32 address = argument(cpu, 1);
    switch (id) {
    case 1: // the language
        if (context.memory != nullptr && address != 0) {
            context.memory->write32(address, 1);
        }
        returnValue(cpu, kPspOk);
        return;
    case 2: // the button type
        if (context.memory != nullptr && address != 0) {
            context.memory->write32(address, 1);
        }
        returnValue(cpu, kPspOk);
        return;
    case 3: // the date format
        if (context.memory != nullptr && address != 0) {
            context.memory->write32(address, 0);
        }
        returnValue(cpu, kPspOk);
        return;
    default:
        returnValue(cpu, kPspOk);
        return;
    }
}

void apiUtilityLoadModule(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 name = argument(cpu, 0);
    (void)name;
    returnValue(cpu, 0);
}

void apiUtilityUnloadModule(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiUtilityOskInitStart(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiUtilityOskUpdate(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 status = argument(cpu, 0);
    (void)status;
    returnValue(cpu, kPspOk);
}

void apiUtilityOskGetStatus(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, 0);
}

void apiUtilityOskShutdownStart(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiUtilityMsgDialogInitStart(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiUtilityMsgDialogUpdate(Cpu &cpu, HleContext &context) {
    (void)context;
    const u32 status = argument(cpu, 0);
    (void)status;
    returnValue(cpu, kPspOk);
}

void apiUtilityMsgDialogGetStatus(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, 0);
}

void apiUtilityMsgDialogShutdownStart(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiUtilitySavedataInitStart(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiUtilitySavedataGetStatus(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, 0);
}

void apiUtilitySavedataUpdate(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiUtilitySavedataShutdownStart(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

} // namespace

void registerUtilityApis(HleRegistry &registry) {
    registry.registerFunction("sceUtilityGetSystemParamInt",
                              &apiUtilityGetSystemParamInt);
    registry.registerFunction("sceUtilityLoadModule", &apiUtilityLoadModule);
    registry.registerFunction("sceUtilityUnloadModule", &apiUtilityUnloadModule);
    registry.registerFunction("sceUtilityOskInitStart", &apiUtilityOskInitStart);
    registry.registerFunction("sceUtilityOskUpdate", &apiUtilityOskUpdate);
    registry.registerFunction("sceUtilityOskGetStatus", &apiUtilityOskGetStatus);
    registry.registerFunction("sceUtilityOskShutdownStart",
                              &apiUtilityOskShutdownStart);
    registry.registerFunction("sceUtilityMsgDialogInitStart",
                              &apiUtilityMsgDialogInitStart);
    registry.registerFunction("sceUtilityMsgDialogUpdate", &apiUtilityMsgDialogUpdate);
    registry.registerFunction("sceUtilityMsgDialogGetStatus",
                              &apiUtilityMsgDialogGetStatus);
    registry.registerFunction("sceUtilityMsgDialogShutdownStart",
                              &apiUtilityMsgDialogShutdownStart);
    registry.registerFunction("sceUtilitySavedataInitStart",
                              &apiUtilitySavedataInitStart);
    registry.registerFunction("sceUtilitySavedataGetStatus",
                              &apiUtilitySavedataGetStatus);
    registry.registerFunction("sceUtilitySavedataUpdate", &apiUtilitySavedataUpdate);
    registry.registerFunction("sceUtilitySavedataShutdownStart",
                              &apiUtilitySavedataShutdownStart);
}

} // namespace psp
} // namespace gameport
