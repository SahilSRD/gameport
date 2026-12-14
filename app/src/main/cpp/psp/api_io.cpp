// api_io.cpp - the PSP's file system APIs.

#include <cstdio>
#include <cstring>

#include "psp/api_common.h"

namespace gameport {
namespace psp {

namespace {

std::string pathOf(Cpu &cpu, HleContext &context, u32 index) {
    const u32 address = argument(cpu, index);
    if (context.memory == nullptr) {
        return std::string();
    }
    return readPspString(*context.memory, address, 1024);
}

void apiOpen(Cpu &cpu, HleContext &context) {
    const std::string path = pathOf(cpu, context, 0);
    const u32 flags = argument(cpu, 1);
    const u32 mode = argument(cpu, 2);
    if (context.platform == nullptr) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }
    const int handle = context.platform->open(path, flags, mode);
    if (context.traceCalls) {
        std::printf("io: open \"%s\" flags 0x%08X -> %d\n", path.c_str(), flags,
                    handle);
    }
    returnValue(cpu, handle);
}

void apiClose(Cpu &cpu, HleContext &context) {
    const int handle = static_cast<int>(argument(cpu, 0));
    if (context.platform == nullptr) {
        returnValue(cpu, kPspErrorInvalidHandle);
        return;
    }
    returnValue(cpu, context.platform->close(handle));
}

void apiRead(Cpu &cpu, HleContext &context) {
    const int handle = static_cast<int>(argument(cpu, 0));
    const u32 buffer = argument(cpu, 1);
    const u32 size = argument(cpu, 2);
    if (context.platform == nullptr || context.memory == nullptr) {
        returnValue(cpu, kPspErrorInvalidHandle);
        return;
    }
    std::vector<u8> data(size);
    const s32 read = context.platform->read(handle, data.data(), size);
    if (read > 0) {
        context.memory->writeBlock(buffer, data.data(),
                                   static_cast<u32>(read));
    }
    returnValue(cpu, read);
}

void apiWrite(Cpu &cpu, HleContext &context) {
    const int handle = static_cast<int>(argument(cpu, 0));
    const u32 buffer = argument(cpu, 1);
    const u32 size = argument(cpu, 2);
    if (context.platform == nullptr || context.memory == nullptr) {
        returnValue(cpu, kPspErrorInvalidHandle);
        return;
    }
    std::vector<u8> data(size);
    context.memory->readBlock(buffer, data.data(), size);
    returnValue(cpu, context.platform->write(handle, data.data(), size));
}

void apiLseek(Cpu &cpu, HleContext &context) {
    // sceIoLseek(fd, offset, whence). The offset is a 64-bit value, so
    // the PSP's calling convention puts it in $a2 and $a3 and leaves $a1
    // alone. The "whence" follows it in $t0. The new position comes back
    // as a 64-bit value in $v0 and $v1.
    const int handle = static_cast<int>(argument(cpu, 0));
    const s64 offset = static_cast<s64>(argument64(cpu, kRegA2));
    const u32 whence = argument(cpu, 4);
    if (context.platform == nullptr) {
        returnValue(cpu, kPspErrorInvalidHandle);
        return;
    }
    returnValue64(cpu, static_cast<u64>(context.platform->seek(handle, offset, whence)));
}

void apiGetstat(Cpu &cpu, HleContext &context) {
    const std::string path = pathOf(cpu, context, 0);
    const u32 statAddress = argument(cpu, 1);
    if (context.platform == nullptr || context.memory == nullptr) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }
    // The PSP's kernel fills in the first sixty four bytes of the
    // structure and leaves the six private words past them as the caller
    // had them.
    IoStat stat;
    std::memset(&stat, 0, sizeof(stat));
    if (statAddress != 0) {
        // The private words keep the values the caller had.
        context.memory->readBlock(statAddress, &stat, sizeof(stat));
    }
    const int result = context.platform->stat(path, &stat);
    if (result == kPspOk && statAddress != 0) {
        context.memory->writeBlock(statAddress, &stat, kIoStatWrittenSize);
    }
    returnValue(cpu, result);
}

void apiChstat(Cpu &cpu, HleContext &context) {
    const std::string path = pathOf(cpu, context, 0);
    const u32 statAddress = argument(cpu, 1);
    if (context.platform == nullptr || context.memory == nullptr) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }
    IoStat stat;
    std::memset(&stat, 0, sizeof(stat));
    context.memory->readBlock(statAddress, &stat, sizeof(stat));
    returnValue(cpu, context.platform->stat(path, &stat));
}

void apiMkdir(Cpu &cpu, HleContext &context) {
    const std::string path = pathOf(cpu, context, 0);
    if (context.platform == nullptr) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }
    returnValue(cpu, context.platform->mkdir(path));
}

void apiRmdir(Cpu &cpu, HleContext &context) {
    const std::string path = pathOf(cpu, context, 0);
    if (context.platform == nullptr) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }
    returnValue(cpu, context.platform->rmdir(path));
}

void apiRemove(Cpu &cpu, HleContext &context) {
    const std::string path = pathOf(cpu, context, 0);
    if (context.platform == nullptr) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }
    returnValue(cpu, context.platform->remove(path));
}

void apiRename(Cpu &cpu, HleContext &context) {
    const std::string from = pathOf(cpu, context, 0);
    const std::string to = pathOf(cpu, context, 1);
    if (context.platform == nullptr) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }
    returnValue(cpu, context.platform->rename(from, to));
}

void apiDopen(Cpu &cpu, HleContext &context) {
    const std::string path = pathOf(cpu, context, 0);
    if (context.platform == nullptr) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }
    returnValue(cpu, context.platform->dopen(path));
}

void apiDread(Cpu &cpu, HleContext &context) {
    const int handle = static_cast<int>(argument(cpu, 0));
    const u32 entryAddress = argument(cpu, 1);
    if (context.platform == nullptr || context.memory == nullptr) {
        returnValue(cpu, kPspErrorInvalidHandle);
        return;
    }
    IoDirent entry;
    std::memset(&entry, 0, sizeof(entry));
    const int result = context.platform->dread(handle, &entry);
    if (result == kPspOk && entryAddress != 0) {
        context.memory->writeBlock(entryAddress, &entry, sizeof(entry));
    }
    returnValue(cpu, result);
}

void apiDclose(Cpu &cpu, HleContext &context) {
    const int handle = static_cast<int>(argument(cpu, 0));
    if (context.platform == nullptr) {
        returnValue(cpu, kPspErrorInvalidHandle);
        return;
    }
    returnValue(cpu, context.platform->dclose(handle));
}

// ---------------------------------------------------------------------------
// Device control
//
// sceIoDevctl(device, command, input, inputSize, output, outputSize) hands
// a command to a device driver. The port answers the commands the game
// actually uses and ignores the rest.
//
//   "fatms0:" 0x02415821  register the memory stick's insert and eject
//                          callback. The callback's handle is in the input.
//   "disc0:"  0x00208810  the boot loader asks the device whether it may
//   "disc0:"  0x00208811  run a program from it.
// ---------------------------------------------------------------------------

void apiIoDevctl(Cpu &cpu, HleContext &context) {
    const u32 deviceAddress = argument(cpu, 0);
    const u32 command = argument(cpu, 1);
    const u32 inputAddress = argument(cpu, 2);
    const u32 inputSize = argument(cpu, 3);
    const u32 outputAddress = argument(cpu, 4);
    const u32 outputSize = argument(cpu, 5);

    const std::string device = context.memory != nullptr
                                   ? readPspString(*context.memory, deviceAddress, 16)
                                   : std::string();

    if (device == "fatms0:" && command == 0x02415821) {
        // The memory stick's callback is registered by writing its handle
        // into the input block. The port has no memory stick to report
        // changes, so the handle is only checked.
        if (context.memory == nullptr || inputSize < 4 ||
            !context.memory->mapped(inputAddress)) {
            returnValue(cpu, kPspErrorInvalidArgument);
            return;
        }
        returnValue(cpu, kPspOk);
        return;
    }

    if (device == "disc0:" &&
        (command == 0x00208810 || command == 0x00208811)) {
        // The disc can hold a program the boot loader may run.
        returnValue(cpu, kPspOk);
        return;
    }

    if (device == "umd:" || device == "umd1:") {
        switch (command) {
        case 0x01E18030:
            // Does the disc's region match the console's? Everything the
            // port can run matches.
            returnValue(cpu, inputSize >= 16 ? kPspOk : kPspErrorInvalidArgument);
            return;
        case 0x01F20001: {
            // The type of the disc. The port runs the game's own copy, so
            // it behaves like a game disc.
            if (context.memory == nullptr || outputAddress == 0 ||
                outputSize < 8 || !context.memory->mapped(outputAddress)) {
                returnValue(cpu, kPspErrorInvalidArgument);
                return;
            }
            context.memory->write32(outputAddress + 4, 0x00000004u);
            returnValue(cpu, kPspOk);
            return;
        }
        case 0x01F20002:
            // The current sector of the disc.
            if (context.memory == nullptr || outputAddress == 0 ||
                outputSize < 4 || !context.memory->mapped(outputAddress)) {
                returnValue(cpu, kPspErrorInvalidArgument);
                return;
            }
            context.memory->write32(outputAddress, 0x00000010u);
            returnValue(cpu, kPspOk);
            return;
        default:
            break;
        }
    }

    (void)outputAddress;
    (void)outputSize;
    returnValue(cpu, kPspOk);
}

void apiIoctl(Cpu &cpu, HleContext &context) {
    // sceIoIoctl(fd, command, input, inputSize, output, outputSize).
    //
    // The sound system uses two of the commands to learn where its
    // packages live on the disc: the sector the file starts at and the
    // file's size in bytes.
    const int handle = static_cast<int>(argument(cpu, 0));
    const u32 command = argument(cpu, 1);
    const u32 outputAddress = argument(cpu, 4);
    const u32 outputSize = argument(cpu, 5);

    if (context.platform == nullptr || context.memory == nullptr) {
        returnValue(cpu, kPspErrorInvalidHandle);
        return;
    }

    switch (command) {
    case 0x01020006: {
        // The sector the file starts at.
        u32 sector = 0;
        u64 size = 0;
        if (!context.platform->fileInfo(handle, &sector, &size)) {
            returnValue(cpu, kPspErrorInvalidHandle);
            return;
        }
        if (outputAddress == 0 || outputSize < 4 ||
            !context.memory->mapped(outputAddress)) {
            returnValue(cpu, kPspErrorInvalidArgument);
            return;
        }
        context.memory->write32(outputAddress, sector);
        returnValue(cpu, kPspOk);
        return;
    }
    case 0x01020007: {
        // The size of the file in bytes.
        u32 sector = 0;
        u64 size = 0;
        if (!context.platform->fileInfo(handle, &sector, &size)) {
            returnValue(cpu, kPspErrorInvalidHandle);
            return;
        }
        if (outputAddress == 0 || outputSize < 8 ||
            !context.memory->mapped(outputAddress)) {
            returnValue(cpu, kPspErrorInvalidArgument);
            return;
        }
        context.memory->write64(outputAddress, size);
        returnValue(cpu, kPspOk);
        return;
    }
    default:
        break;
    }

    returnValue(cpu, kPspOk);
}

void apiChangeAsyncPriority(Cpu &cpu, HleContext &context) {
    // sceIoChangeAsyncPriority(fd, priority). The priority is the one the
    // thread that submits an asynchronous read or write runs at.
    (void)context;
    const int handle = static_cast<int>(argument(cpu, 0));
    const s32 priority = static_cast<s32>(argument(cpu, 1));
    if (priority != -1 && (priority < 0x08 || priority > 0x77)) {
        returnValue(cpu, kPspErrorIllegalPriority);
        return;
    }
    if (handle == -1) {
        // The handle -1 means "the default priority for every file".
        returnValue(cpu, kPspOk);
        return;
    }
    // The port has no asynchronous file operations, so there is no queue
    // whose priority could be changed.
    returnValue(cpu, kPspOk);
}

void apiIoAssign(Cpu &cpu, HleContext &context) {
    // sceIoAssign(device, devno, name, mode, unk1, unk2).
    // The port has a fixed device table; assignment is a no-op.
    (void)context;
    (void)argument(cpu, 0);
    (void)argument(cpu, 1);
    (void)argument(cpu, 2);
    (void)argument(cpu, 3);
    (void)argument(cpu, 4);
    (void)argument(cpu, 5);
    returnValue(cpu, kPspOk);
}

void apiIoIoctlAsync(Cpu &cpu, HleContext &context) {
    // sceIoIoctlAsync(fd, command, input, inputSize, output, outputSize, async).
    // The port has no async I/O; delegate to synchronous ioctl.
    const int handle = static_cast<int>(argument(cpu, 0));
    const u32 command = argument(cpu, 1);
    const u32 inputAddress = argument(cpu, 2);
    const u32 inputSize = argument(cpu, 3);
    const u32 outputAddress = argument(cpu, 4);
    const u32 outputSize = argument(cpu, 5);
    (void)argument(cpu, 6); // async

    if (context.platform == nullptr || context.memory == nullptr) {
        returnValue(cpu, kPspErrorInvalidHandle);
        return;
    }

    // Reuse the synchronous ioctl logic for the commands we know.
    switch (command) {
    case 0x01020006: {
        u32 sector = 0;
        u64 size = 0;
        if (!context.platform->fileInfo(handle, &sector, &size)) {
            returnValue(cpu, kPspErrorInvalidHandle);
            return;
        }
        if (outputAddress == 0 || outputSize < 4 ||
            !context.memory->mapped(outputAddress)) {
            returnValue(cpu, kPspErrorInvalidArgument);
            return;
        }
        context.memory->write32(outputAddress, sector);
        returnValue(cpu, kPspOk);
        return;
    }
    case 0x01020007: {
        u32 sector = 0;
        u64 size = 0;
        if (!context.platform->fileInfo(handle, &sector, &size)) {
            returnValue(cpu, kPspErrorInvalidHandle);
            return;
        }
        if (outputAddress == 0 || outputSize < 8 ||
            !context.memory->mapped(outputAddress)) {
            returnValue(cpu, kPspErrorInvalidArgument);
            return;
        }
        context.memory->write64(outputAddress, size);
        returnValue(cpu, kPspOk);
        return;
    }
    default:
        break;
    }

    returnValue(cpu, kPspOk);
}

} // namespace

void registerIoApis(HleRegistry &registry) {
    registry.registerFunction("sceIoOpen", &apiOpen);
    registry.registerFunction("sceIoClose", &apiClose);
    registry.registerFunction("sceIoRead", &apiRead);
    registry.registerFunction("sceIoWrite", &apiWrite);
    registry.registerFunction("sceIoLseek", &apiLseek);
    registry.registerFunction("sceIoGetstat", &apiGetstat);
    registry.registerFunction("sceIoChstat", &apiChstat);
    registry.registerFunction("sceIoMkdir", &apiMkdir);
    registry.registerFunction("sceIoRmdir", &apiRmdir);
    registry.registerFunction("sceIoRemove", &apiRemove);
    registry.registerFunction("sceIoRename", &apiRename);
    registry.registerFunction("sceIoDopen", &apiDopen);
    registry.registerFunction("sceIoDread", &apiDread);
    registry.registerFunction("sceIoDclose", &apiDclose);
    registry.registerFunction("sceIoDevctl", &apiIoDevctl);
    registry.registerFunction("sceIoIoctl", &apiIoctl);
    registry.registerFunction("sceIoChangeAsyncPriority", &apiChangeAsyncPriority);
    registry.registerFunction("sceIoAssign", &apiIoAssign);
    registry.registerFunction("sceIoIoctlAsync", &apiIoIoctlAsync);
}

} // namespace psp
} // namespace gameport
