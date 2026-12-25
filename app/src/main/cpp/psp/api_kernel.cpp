// api_kernel.cpp - the PSP's kernel, memory and thread APIs.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

#include "psp/api_common.h"

namespace gameport {
namespace psp {

std::string readPspString(Memory &memory, u32 address, u32 limit) {
    std::string result;
    for (u32 i = 0; i < limit; ++i) {
        const u8 c = memory.read8(address + i);
        if (c == 0) {
            return result;
        }
        result.push_back(static_cast<char>(c));
    }
    return result;
}

u32 argument(Cpu &cpu, u32 index) {
    // The PSP passes the first four arguments in $a0 to $a3 and the next
    // four in $t0 to $t3. Only the ninth argument and beyond are passed
    // on the stack.
    if (index < 4) {
        return cpu.reg(kRegA0 + index);
    }
    if (index < 8) {
        return cpu.reg(kRegT0 + (index - 4));
    }
    return cpu.stackArgument(index - 8);
}

u64 argument64(Cpu &cpu, u32 firstRegister) {
    return static_cast<u64>(cpu.reg(firstRegister)) |
           (static_cast<u64>(cpu.reg(firstRegister + 1)) << 32);
}

namespace {

// ---------------------------------------------------------------------------
// Memory
// ---------------------------------------------------------------------------

void apiMemcpy(Cpu &cpu, HleContext &context) {
    const u32 destination = argument(cpu, 0);
    const u32 source = argument(cpu, 1);
    const u32 size = argument(cpu, 2);
    if (size > 0 && context.memory != nullptr) {
        std::vector<u8> buffer(size);
        context.memory->readBlock(source, buffer.data(), size);
        context.memory->writeBlock(destination, buffer.data(), size);
    }
    returnPointer(cpu, destination);
}

void apiMemset(Cpu &cpu, HleContext &context) {
    const u32 destination = argument(cpu, 0);
    const u32 value = argument(cpu, 1) & 0xFF;
    const u32 size = argument(cpu, 2);
    if (size > 0 && context.memory != nullptr) {
        context.memory->fill(destination, static_cast<u8>(value), size);
    }
    returnPointer(cpu, destination);
}

void apiAllocPartitionMemory(Cpu &cpu, HleContext &context) {
    // sceKernelAllocPartitionMemory(partition, name, type, size, align).
    const u32 partition = argument(cpu, 0);
    const u32 name = argument(cpu, 1);
    const u32 type = argument(cpu, 2);
    const u32 size = argument(cpu, 3);
    const u32 alignment = argument(cpu, 4);
    (void)partition;
    (void)name;
    (void)type;

    if (context.memory == nullptr || size == 0) {
        returnValue(cpu, 0);
        return;
    }

    // The block comes out of the free part of the user partition, which is
    // where the PSP hands the game its memory from. The engine builds its
    // own allocator on top of this block.
    const u32 address = context.allocateMemory(size, alignment);
    if (address == 0) {
        returnValue(cpu, kPspErrorNoMemory);
        return;
    }
    returnPointer(cpu, address);
}

void apiFreePartitionMemory(Cpu &cpu, HleContext &context) {
    const u32 address = argument(cpu, 0);
    if (address == 0) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }
    context.freeMemory(address);
    returnValue(cpu, kPspOk);
}

void apiGetBlockHeadAddr(Cpu &cpu, HleContext &context) {
    (void)context;
    returnPointer(cpu, argument(cpu, 0));
}

// ---------------------------------------------------------------------------
// The volatile memory
//
// The volatile memory is a four megabyte region that the kernel hands out
// to the program that owns the shell. The game asks for it when it starts
// up and uses it as scratch space.
// ---------------------------------------------------------------------------

void apiVolatileMemLock(Cpu &cpu, HleContext &context) {
    // sceKernelVolatileMemLock(type, addressPointer, sizePointer).
    const u32 type = argument(cpu, 0);
    const u32 addressPointer = argument(cpu, 1);
    const u32 sizePointer = argument(cpu, 2);
    if (type != 0) {
        returnValue(cpu, kPspErrorInvalidMode);
        return;
    }
    if (context.volatileMemoryLocked) {
        returnValue(cpu, kPspErrorVmemInUse);
        return;
    }
    context.volatileMemoryLocked = true;
    if (context.memory != nullptr) {
        if (context.memory->mapped(addressPointer)) {
            context.memory->write32(addressPointer, 0x08400000u);
        }
        if (context.memory->mapped(sizePointer)) {
            context.memory->write32(sizePointer, 0x00400000u);
        }
    }
    returnValue(cpu, kPspOk);
}

void apiVolatileMemUnlock(Cpu &cpu, HleContext &context) {
    (void)cpu;
    context.volatileMemoryLocked = false;
    returnValue(cpu, kPspOk);
}

// ---------------------------------------------------------------------------
// The module manager
//
// The port runs the game as a single module, so the module manager has
// nothing to load. The game asks for the video player modules when it
// starts up and carries on when the request is answered, so the calls
// report success and hand back a handle of zero.
// ---------------------------------------------------------------------------

void apiLoadModule(Cpu &cpu, HleContext &context) {
    (void)context;
    // sceKernelLoadModule(name, information).
    returnValue(cpu, kPspOk);
}

void apiStartModule(Cpu &cpu, HleContext &context) {
    (void)context;
    // sceKernelStartModule(handle, information, moduleInformation).
    returnValue(cpu, kPspOk);
}

// ---------------------------------------------------------------------------
// Interrupts and the clock
// ---------------------------------------------------------------------------

void apiCpuSuspendIntr(Cpu &cpu, HleContext &context) {
    // The PSP's interrupt flag is always on in the port: nothing else
    // runs while the guest does.
    const u32 state = context.savedInterruptState;
    context.savedInterruptState = 1;
    returnValue(cpu, static_cast<s32>(state));
}

void apiCpuResumeIntr(Cpu &cpu, HleContext &context) {
    context.savedInterruptState = argument(cpu, 0);
    returnValue(cpu, kPspOk);
}

void apiGetSystemTimeLow(Cpu &cpu, HleContext &context) {
    // The system clock counts microseconds.
    returnValue(cpu, static_cast<s32>(context.clock * 1000ull));
}

void apiGetSystemTimeWide(Cpu &cpu, HleContext &context) {
    const u64 wide = context.clock * 1000ull;
    // The wide clock is returned in a 64 bit structure.
    const u32 address = argument(cpu, 0);
    if (context.memory != nullptr && address != 0) {
        context.memory->write32(address, static_cast<u32>(wide));
        context.memory->write32(address + 4, static_cast<u32>(wide >> 32));
    }
    returnValue(cpu, kPspOk);
}

void apiLibcTime(Cpu &cpu, HleContext &context) {
    returnValue(cpu, static_cast<s32>(context.platform != nullptr
                                           ? context.platform->time()
                                           : 0));
}

void apiLibcClock(Cpu &cpu, HleContext &context) {
    returnValue(cpu, static_cast<s32>(context.clock * 1000ull));
}

void apiLibcGettimeofday(Cpu &cpu, HleContext &context) {
    const u32 address = argument(cpu, 0);
    if (context.memory != nullptr && address != 0) {
        const s64 seconds = context.platform != nullptr ? context.platform->time() : 0;
        context.memory->write32(address, static_cast<u32>(seconds));
        context.memory->write32(address + 4, 0);
    }
    returnValue(cpu, kPspOk);
}

// ---------------------------------------------------------------------------
// Threads
// ---------------------------------------------------------------------------

void apiCreateThread(Cpu &cpu, HleContext &context) {
    // sceKernelCreateThread(name, entry, priority, stackSize, attributes,
    // option). The order of the middle arguments is the PSP's, not the
    // one the SDK header suggests.
    const u32 name = argument(cpu, 0);
    const u32 entry = argument(cpu, 1);
    const u32 priority = argument(cpu, 2);
    const u32 stackSize = argument(cpu, 3);
    const u32 attributes = argument(cpu, 4);
    const u32 option = argument(cpu, 5);

    const std::string threadName = context.memory != nullptr
                                       ? readPspString(*context.memory, name, 32)
                                       : std::string();
    if (context.traceCalls && context.platform != nullptr) {
        char buffer[256];
        std::snprintf(buffer, sizeof(buffer),
                      "guest: sceKernelCreateThread(name=\"%s\", entry=0x%08X, "
                      "priority=%u, stackSize=0x%X, attributes=0x%08X, "
                      "option=0x%08X)",
                      threadName.c_str(), entry, priority, stackSize,
                      attributes, option);
        context.platform->log(buffer);
    }

    auto thread = std::make_unique<HleThread>();
    thread->id = context.allocateHandle();
    thread->entry = entry;
    thread->priority = priority;
    thread->stackSize = stackSize;
    thread->name = name;
    thread->stackTop = context.allocateStack(stackSize);
    thread->state = HleThread::kCreated;
    const u32 id = thread->id;
    context.threads.push_back(std::move(thread));
    returnValue(cpu, static_cast<s32>(id));
}

void apiStartThread(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    const u32 argumentSize = argument(cpu, 1);
    const u32 argumentAddress = argument(cpu, 2);
    bool started = false;
    u32 newPriority = 0;
    for (const std::unique_ptr<HleThread> &thread : context.threads) {
        if (thread->id != id) {
            continue;
        }
        // The kernel copies the argument block to the new thread's own
        // stack and passes the block's size in $a0 and its address in
        // $a1.
        u32 sp = thread->stackTop;
        if (argumentSize > 0 && argumentAddress != 0 &&
            context.memory != nullptr) {
            const u32 aligned = (argumentSize + 0x0F) & ~0x0Fu;
            sp -= aligned;
            std::vector<u8> buffer(argumentSize);
            context.memory->readBlock(argumentAddress, buffer.data(),
                                      argumentSize);
            context.memory->writeBlock(sp, buffer.data(), argumentSize);
            thread->argument = buffer;
            thread->argumentAddress = sp;
            thread->argumentSize = argumentSize;
        }
        // Below the arguments the kernel leaves sixty four bytes that
        // hold the thread's return address.
        sp -= 64;
        thread->stackTop = sp;
        thread->state = HleThread::kRunnable;
        newPriority = thread->priority;
        started = true;
        break;
    }
    returnValue(cpu, started ? kPspOk : kPspErrorInvalidHandle);
    if (!started) {
        return;
    }

    // A smaller priority number means a higher priority, and a thread
    // that starts with a higher priority than the running one takes the
    // processor over straight away.
    const u32 currentPriority = context.currentThread != nullptr
                                    ? context.currentThread->priority
                                    : 0x7F;
    if (currentPriority > newPriority) {
        context.scheduleNext();
    }
}

void apiExitThread(Cpu &cpu, HleContext &context) {
    const s32 status = static_cast<s32>(argument(cpu, 0));
    if (context.currentThread != nullptr) {
        context.currentThread->state = HleThread::kTerminated;
        context.currentThread->exitStatus = status;
        context.wakeThreadWaiters(context.currentThread->id);
    }
    returnValue(cpu, kPspOk);
    if (!context.scheduleNext()) {
        cpu.halt("every guest thread has finished", cpu.pc());
    }
}

void apiExitDeleteThread(Cpu &cpu, HleContext &context) {
    apiExitThread(cpu, context);
}

void apiTerminateThread(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    const s32 status = static_cast<s32>(argument(cpu, 1));
    for (const std::unique_ptr<HleThread> &thread : context.threads) {
        if (thread->id == id) {
            thread->state = HleThread::kTerminated;
            thread->exitStatus = status;
            context.wakeThreadWaiters(thread->id);
            break;
        }
    }
    returnValue(cpu, kPspOk);
    context.reschedule();
}

void apiTerminateDeleteThread(Cpu &cpu, HleContext &context) {
    apiTerminateThread(cpu, context);
}

void apiDeleteThread(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    for (size_t i = 0; i < context.threads.size(); ++i) {
        if (context.threads[i]->id == id) {
            context.threads.erase(context.threads.begin() + i);
            break;
        }
    }
    returnValue(cpu, kPspOk);
}

void apiDelayThread(Cpu &cpu, HleContext &context) {
    const u32 delay = argument(cpu, 0);
    returnValue(cpu, kPspOk);
    context.sleepCurrent(delay);
}

void apiDelaySysClockThread(Cpu &cpu, HleContext &context) {
    // sceKernelDelaySysClockThread(clock). The clock is a 64 bit count of
    // microseconds.
    const u32 address = argument(cpu, 0);
    u64 microseconds = 0;
    if (context.memory != nullptr && context.memory->mapped(address)) {
        microseconds = context.memory->read32(address);
        microseconds |=
            static_cast<u64>(context.memory->read32(address + 4)) << 32;
    }
    returnValue(cpu, kPspOk);
    // The port's clock counts milliseconds.
    context.sleepCurrent((microseconds + 999) / 1000);
}

void apiDelayThreadCB(Cpu &cpu, HleContext &context) {
    // sceKernelDelayThreadCB(delay). The same as sceKernelDelayThread but
    // callbacks are processed while waiting. The port has no callback
    // mechanism of its own, so this behaves identically to DelayThread.
    const u32 delay = argument(cpu, 0);
    returnValue(cpu, kPspOk);
    context.sleepCurrent(delay);
}

// ---------------------------------------------------------------------------
// Thread wait/suspend/resume/status
// ---------------------------------------------------------------------------

HleThread *findThread(HleContext &context, u32 id) {
    for (const std::unique_ptr<HleThread> &thread : context.threads) {
        if (thread->id == id) {
            return thread.get();
        }
    }
    return nullptr;
}

void apiWaitThreadEnd(Cpu &cpu, HleContext &context) {
    // sceKernelWaitThreadEnd(thread, timeout).
    const u32 threadId = argument(cpu, 0);
    const u32 timeoutAddress = argument(cpu, 1);

    HleThread *thread = findThread(context, threadId);
    if (thread == nullptr) {
        returnValue(cpu, kPspErrorInvalidHandle);
        return;
    }

    if (thread->state == HleThread::kTerminated) {
        returnValue(cpu, kPspOk);
        return;
    }

    // Wake time: NULL or 0xFFFFFFFF waits forever; otherwise timeout is µs.
    u32 timeout = 0xFFFFFFFFu;
    bool haveTimeout = false;
    if (timeoutAddress != 0 && context.memory != nullptr &&
        context.memory->mapped(timeoutAddress)) {
        timeout = context.memory->read32(timeoutAddress);
        haveTimeout = true;
    }
    if (haveTimeout && timeout == 0) {
        returnValue(cpu, kPspErrorWaitTimeout);
        return;
    }

    // The current thread waits for the target thread to finish.
    if (context.currentThread != nullptr) {
        context.currentThread->state = HleThread::kWaiting;
        context.currentThread->waitingOnThreadId = threadId;
        context.currentThread->wakeTime =
            timeout == 0xFFFFFFFFu
                ? UINT64_MAX
                : context.clock + (static_cast<u64>(timeout) + 999) / 1000;
    }
    returnValue(cpu, kPspOk);
    if (!context.scheduleNext()) {
        cpu.halt("every guest thread is waiting", cpu.pc());
    }
}

void apiReferThreadStatus(Cpu &cpu, HleContext &context) {
    // sceKernelReferThreadStatus(thread, info).
    // Writes a SceKernelThreadInfo structure to guest memory.
    const u32 threadId = argument(cpu, 0);
    const u32 infoAddress = argument(cpu, 1);

    HleThread *thread = findThread(context, threadId);
    if (thread == nullptr) {
        returnValue(cpu, kPspErrorInvalidHandle);
        return;
    }

    if (context.memory == nullptr || infoAddress == 0) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }

    // SceKernelThreadInfo layout (from PSP SDK):
    //   u32 size;            // size of structure (0x44)
    //   char name[8];
    //   u32 attr;
    //   u32 status;          // 0=ready, 1=dormant, 2=running, 3=waiting, 4=suspended, 5=stopped
    //   u32 entry;
    //   u32 stack;
    //   u32 stackSize;
    //   u32 gp;
    //   u32 fp;
    //   u32 initPriority;
    //   u32 currentPriority;
    //   u32 waitType;
    //   u32 waitId;
    //   u32 wakeupCount;
    //   u32 exitStatus;
    //   u32 reserved[3];

    // Map HleThread state to PSP status
    u32 pspStatus;
    switch (thread->state) {
        case HleThread::kCreated:   pspStatus = 1; break; // dormant
        case HleThread::kRunnable:  pspStatus = 0; break; // ready
        case HleThread::kSleeping:  pspStatus = 3; break; // waiting
        case HleThread::kWaiting:   pspStatus = 3; break; // waiting
        case HleThread::kTerminated: pspStatus = 2; break; // running -> use 2 for "running" but terminated
        default: pspStatus = 0;
    }

    u32 values[17];
    values[0] = 0x44;                    // size
    // name (8 bytes) - skip for now, leave zero
    values[2] = thread->attributes;      // attr
    values[3] = pspStatus;               // status
    values[4] = thread->entry;           // entry
    values[5] = thread->stackTop;        // stack
    values[6] = thread->stackSize;       // stackSize
    values[7] = 0;                       // gp
    values[8] = thread->stackTop;        // fp (approximate)
    values[9] = thread->priority;        // initPriority
    values[10] = thread->priority;       // currentPriority
    values[11] = 0;                      // waitType
    values[12] = 0;                      // waitId
    values[13] = 0;                      // wakeupCount
    values[14] = static_cast<u32>(thread->exitStatus); // exitStatus
    values[15] = 0;                      // reserved[0]
    values[16] = 0;                      // reserved[1]

    context.memory->writeBlock(infoAddress, values, sizeof(values));
    returnValue(cpu, kPspOk);
}

void apiSuspendThread(Cpu &cpu, HleContext &context) {
    // sceKernelSuspendThread(thread).
    const u32 threadId = argument(cpu, 0);

    HleThread *thread = findThread(context, threadId);
    if (thread == nullptr) {
        returnValue(cpu, kPspErrorInvalidHandle);
        return;
    }

    if (thread->state == HleThread::kTerminated) {
        returnValue(cpu, kPspErrorDormant);
        return;
    }

    // If suspending the current thread, it goes to sleep.
    if (context.currentThread != nullptr && thread->id == context.currentThread->id) {
        thread->state = HleThread::kSleeping;
        thread->wakeTime = UINT64_MAX; // wait forever until resumed
        returnValue(cpu, kPspOk);
        if (!context.scheduleNext()) {
            cpu.halt("every guest thread is asleep", cpu.pc());
        }
        return;
    }

    // Suspending another thread: mark it as sleeping (suspended).
    // The PSP actually has a distinct "suspended" state, but we reuse sleeping.
    thread->state = HleThread::kSleeping;
    thread->wakeTime = UINT64_MAX;
    returnValue(cpu, kPspOk);
}

void apiResumeThread(Cpu &cpu, HleContext &context) {
    // sceKernelResumeThread(thread).
    const u32 threadId = argument(cpu, 0);

    HleThread *thread = findThread(context, threadId);
    if (thread == nullptr) {
        returnValue(cpu, kPspErrorInvalidHandle);
        return;
    }

    if (thread->state == HleThread::kTerminated) {
        returnValue(cpu, kPspErrorDormant);
        return;
    }

    // If the thread was suspended (sleeping with UINT64_MAX wake time),
    // make it runnable again.
    if (thread->state == HleThread::kSleeping && thread->wakeTime == UINT64_MAX) {
        thread->state = HleThread::kRunnable;
        thread->wakeTime = 0;
        returnValue(cpu, kPspOk);
        context.reschedule();
        return;
    }

    returnValue(cpu, kPspOk);
}

// ---------------------------------------------------------------------------
// Module Manager
// ---------------------------------------------------------------------------

void apiUnloadModule(Cpu &cpu, HleContext &context) {
    // sceKernelUnloadModule(moduleId).
    // The port runs as a single module; unload is a no-op that succeeds.
    (void)argument(cpu, 0);
    returnValue(cpu, kPspOk);
}

void apiStopModule(Cpu &cpu, HleContext &context) {
    // sceKernelStopModule(moduleId, argSize, argPtr, status, option).
    // The port has no modules to stop; succeed.
    (void)argument(cpu, 0);
    (void)argument(cpu, 1);
    (void)argument(cpu, 2);
    (void)argument(cpu, 3);
    (void)argument(cpu, 4);
    returnValue(cpu, kPspOk);
}

void apiStopUnloadSelfModuleWithStatus(Cpu &cpu, HleContext &context) {
    // sceKernelStopUnloadSelfModuleWithStatus(status, argSize, argPtr, option).
    // The game calls this to exit; halt the CPU.
    const s32 status = static_cast<s32>(argument(cpu, 0));
    (void)argument(cpu, 1);
    (void)argument(cpu, 2);
    (void)argument(cpu, 3);
    cpu.halt("sceKernelStopUnloadSelfModuleWithStatus called", cpu.pc());
    returnValue(cpu, status);
}

void apiGetModuleIdByAddress(Cpu &cpu, HleContext &context) {
    // sceKernelGetModuleIdByAddress(address).
    // The port has only the main module at a fixed base.
    const u32 address = argument(cpu, 0);
    // Return the main module ID (0x1000) for any address in the module range.
    if (address >= 0x08800000 && address < 0x08C00000) {
        returnValue(cpu, 0x1000);
        return;
    }
    returnValue(cpu, kPspErrorNotFound);
}

void apiGetModuleId(Cpu &cpu, HleContext &context) {
    // sceKernelGetModuleId(name). Returns the main module ID.
    (void)argument(cpu, 0);
    returnValue(cpu, 0x1000);
}

void apiQueryModuleInfo(Cpu &cpu, HleContext &context) {
    // sceKernelQueryModuleInfo(moduleId, info).
    // Writes a SceKernelModuleInfo structure.
    const u32 moduleId = argument(cpu, 0);
    const u32 infoAddress = argument(cpu, 1);
    (void)moduleId;

    if (context.memory == nullptr || infoAddress == 0) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }

    // SceKernelModuleInfo layout:
    //   u16 size;              // 0x68
    //   u16 attr;
    //   u32 version;
    //   char name[28];
    //   u32 gp;
    //   u32 entTop;
    //   u32 entSize;
    //   u32 stubTop;
    //   u32 stubSize;
    //   u32 moduleStart;
    //   u32 moduleStartArgSize;
    //   u32 moduleStartArg;
    //   u32 bssSize;
    //   u32 segmentInfo[4][4]; // 4 segments, each {address, size, memsize, attr}
    //   u32 entryAddr;

    u32 values[32] = {};
    values[0] = (0x0000 << 16) | 0x0068; // attr=0, size=0x68
    values[1] = 0x01000000;              // version
    // name (28 bytes) - skip
    values[8] = 0;                       // gp
    values[9] = 0;                       // entTop
    values[10] = 0;                      // entSize
    values[11] = 0;                      // stubTop
    values[12] = 0;                      // stubSize
    values[13] = 0x08805700;             // moduleStart (entry point)
    values[14] = 0;                      // moduleStartArgSize
    values[15] = 0;                      // moduleStartArg
    values[16] = 0x400000;               // bssSize
    // segmentInfo[4][4] - all zero for now
    values[31] = 0x08805700;             // entryAddr

    context.memory->writeBlock(infoAddress, values, 0x68);
    returnValue(cpu, kPspOk);
}

void apiChangeCurrentThreadAttr(Cpu &cpu, HleContext &context) {
    // sceKernelChangeCurrentThreadAttr(clear, set). The vector unit bit is
    // the only attribute a user thread may change.
    constexpr u32 kThreadAttrVfpu = 0x00004000u;
    const u32 clearAttr = argument(cpu, 0);
    const u32 setAttr = argument(cpu, 1);
    if ((clearAttr & ~kThreadAttrVfpu) != 0 ||
        (setAttr & ~kThreadAttrVfpu) != 0) {
        returnValue(cpu, kPspErrorIllegalAttr);
        return;
    }
    if (context.currentThread != nullptr) {
        context.currentThread->attributes =
            (context.currentThread->attributes & ~clearAttr) | setAttr;
    }
    returnValue(cpu, kPspOk);
}

void apiChangeThreadPriority(Cpu &cpu, HleContext &context) {
    // sceKernelChangeThreadPriority(thread, priority). A thread id of zero
    // means the running thread and a priority of zero means the running
    // thread's priority.
    u32 id = argument(cpu, 0);
    s32 priority = static_cast<s32>(argument(cpu, 1));
    if (context.currentThread != nullptr) {
        if (id == 0) {
            id = context.currentThread->id;
        }
        if (priority == 0) {
            priority = static_cast<s32>(context.currentThread->priority);
        }
    }
    if (priority < 0x08 || priority > 0x77) {
        returnValue(cpu, kPspErrorIllegalPriority);
        return;
    }
    for (const std::unique_ptr<HleThread> &thread : context.threads) {
        if (thread->id != id) {
            continue;
        }
        if (thread->state == HleThread::kTerminated) {
            returnValue(cpu, kPspErrorDormant);
            return;
        }
        thread->priority = static_cast<u32>(priority);
        returnValue(cpu, kPspOk);
        // The thread may now outrank the running one.
        context.reschedule();
        return;
    }
    returnValue(cpu, kPspErrorInvalidHandle);
}

void apiWaitSema(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    const s32 value = static_cast<s32>(argument(cpu, 1));
    const u32 timeoutAddress = argument(cpu, 2);
    HleSemaphore *found = nullptr;
    for (HleSemaphore &semaphore : context.semaphores) {
        if (semaphore.id == id) {
            found = &semaphore;
            break;
        }
    }
    if (found == nullptr) {
        returnValue(cpu, kPspErrorInvalidHandle);
        return;
    }
    if (found->count >= value) {
        found->count -= value;
        returnValue(cpu, kPspOk);
        return;
    }

    // timeout is a SceUInt* in microseconds (NULL or 0xFFFFFFFF waits forever).
    u32 timeout = 0xFFFFFFFFu;
    bool haveTimeout = false;
    if (timeoutAddress != 0 && timeoutAddress != 0xFFFFFFFFu &&
        context.memory != nullptr && context.memory->mapped(timeoutAddress)) {
        timeout = context.memory->read32(timeoutAddress);
        haveTimeout = true;
    }
    if (haveTimeout && timeout == 0) {
        returnValue(cpu, kPspErrorWaitTimeout);
        return;
    }

    found->count = 0;
    found->waiting.push_back(context.currentThread);
    if (context.currentThread != nullptr) {
        context.currentThread->state = HleThread::kWaiting;
        context.currentThread->waitingOnSema = true;
        context.currentThread->wakeTime =
            timeout == 0xFFFFFFFFu
                ? UINT64_MAX
                : context.clock + (static_cast<u64>(timeout) + 999) / 1000;
    }
    returnValue(cpu, kPspOk);
    if (!context.scheduleNext()) {
        cpu.halt("every guest thread is waiting", cpu.pc());
    }
}

void apiSignalSema(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    const s32 value = static_cast<s32>(argument(cpu, 1));
    bool woke = false;
    for (HleSemaphore &semaphore : context.semaphores) {
        if (semaphore.id == id) {
            semaphore.count += value;
            for (size_t i = 0; i < semaphore.waiting.size();) {
                HleThread *thread = semaphore.waiting[i];
                if (thread != nullptr && thread->state == HleThread::kWaiting) {
                    thread->waitingOnSema = false;
                    thread->wakeTime = 0;
                    thread->state = HleThread::kRunnable;
                    semaphore.waiting.erase(semaphore.waiting.begin() + i);
                    woke = true;
                    break;
                }
                semaphore.waiting.erase(semaphore.waiting.begin() + i);
            }
            break;
        }
    }
    returnValue(cpu, kPspOk);
    if (woke) {
        context.reschedule();
    }
}

void apiPollSema(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    const s32 value = static_cast<s32>(argument(cpu, 1));
    for (HleSemaphore &semaphore : context.semaphores) {
        if (semaphore.id == id) {
            if (semaphore.count >= value) {
                semaphore.count -= value;
                returnValue(cpu, kPspOk);
            } else {
                returnValue(cpu, kPspErrorTimeout);
            }
            return;
        }
    }
    returnValue(cpu, kPspErrorInvalidHandle);
}

void apiCreateSema(Cpu &cpu, HleContext &context) {
    const s32 initial = static_cast<s32>(argument(cpu, 1));
    HleSemaphore semaphore;
    semaphore.id = context.allocateHandle();
    semaphore.count = initial;
    context.semaphores.push_back(semaphore);
    returnValue(cpu, static_cast<s32>(semaphore.id));
}

void apiDeleteSema(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    for (size_t i = 0; i < context.semaphores.size(); ++i) {
        if (context.semaphores[i].id == id) {
            context.semaphores.erase(context.semaphores.begin() + i);
            break;
        }
    }
    returnValue(cpu, kPspOk);
}

// ---------------------------------------------------------------------------
// Event flags
//
// The PSP's event flag carries a pattern of bits. A thread waits until the
// bits it asks for are present. The wait mode says which bits have to
// match and what is cleared when the wait succeeds:
//
//   0x00  every bit of the pattern has to be set
//   0x01  at least one bit of the pattern has to be set
//   0x10  clear the whole pattern when the wait succeeds
//   0x20  clear the bits of the pattern when the wait succeeds
//
// The signature of the two wait calls is
//
//   sceKernelWaitEventFlag(id, bits, mode, result, timeout)
//
// where `result` points at the word that receives the matched bits and
// `timeout` points at a count of microseconds. A timeout pointer that is
// not there means the thread waits for ever.
// ---------------------------------------------------------------------------

constexpr u32 kEventWaitOr = 0x01;
constexpr u32 kEventWaitClearAll = 0x10;
constexpr u32 kEventWaitClear = 0x20;
constexpr u32 kEventWaitKnown =
    kEventWaitOr | kEventWaitClearAll | kEventWaitClear;

// The "wait multiple" attribute lets more than one thread wait on the same
// flag.
constexpr u32 kEventAttrWaitMultiple = 0x200;

HleEventFlag *findEventFlag(HleContext &context, u32 id) {
    for (HleEventFlag &flag : context.eventFlags) {
        if (flag.id == id) {
            return &flag;
        }
    }
    return nullptr;
}

// Prints one event flag operation, with the name of the thread that made
// it, so that a thread left waiting for a flag that was never set can be
// traced back to whoever was meant to set it.
void traceEventFlag(Cpu &cpu, HleContext &context, const char *what, u32 id,
                    u32 bits, u32 mode, const HleEventFlag *flag) {
    if (!context.traceCalls && !context.traceEvents) {
        return;
    }
    std::string name = "(none)";
    if (context.currentThread != nullptr && context.currentThread->name != 0 &&
        context.memory != nullptr) {
        name = readPspString(*context.memory, context.currentThread->name, 32);
    }
    std::printf("evf: %-10s thread \"%s\" id 0x%08X bits 0x%08X mode 0x%02X "
                "flag 0x%08X waiters %zu (pc 0x%08X)\n",
                what, name.c_str(), id, bits, mode,
                flag != nullptr ? flag->bits : 0u,
                flag != nullptr ? flag->waiting.size() : 0u, cpu.pc());
    // The guest call stack says which engine function made the call, since
    // the pc is only the wrapper that the import stub returns to.
    for (u32 frame : cpu.callStack()) {
        std::printf("evf:   from 0x%08X\n", frame);
    }
}

// True when the bits the thread asks for are present in the flag.
bool eventFlagMatches(u32 current, u32 wanted, u32 mode) {
    if ((mode & kEventWaitOr) != 0) {
        return (current & wanted) != 0;
    }
    return (current & wanted) == wanted;
}

// Applies the clearing the wait mode asks for and hands the matched bits
// back to the caller.
void eventFlagApply(HleContext &context, HleEventFlag &flag, u32 wanted,
                    u32 mode, u32 resultAddress) {
    if (context.memory != nullptr && resultAddress != 0 &&
        (resultAddress & 3) == 0 && context.memory->mapped(resultAddress)) {
        context.memory->write32(resultAddress, wanted);
    }
    if ((mode & kEventWaitClear) != 0) {
        flag.bits &= ~wanted;
    }
    if ((mode & kEventWaitClearAll) != 0) {
        flag.bits = 0;
    }
}

// The two wait calls differ only in the way they treat the callbacks the
// thread has registered: the "CB" variant runs them while it waits. The
// port has no callbacks of its own yet, so both behave the same.
void waitEventFlag(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    const u32 wanted = argument(cpu, 1);
    const u32 mode = argument(cpu, 2);
    const u32 resultAddress = argument(cpu, 3);
    const u32 timeoutAddress = argument(cpu, 4);

    if ((mode & ~kEventWaitKnown) != 0) {
        returnValue(cpu, kPspErrorIllegalMode);
        return;
    }
    if (wanted == 0) {
        returnValue(cpu, kPspErrorEvfIlpat);
        return;
    }
    HleEventFlag *flag = findEventFlag(context, id);
    if (flag == nullptr) {
        returnValue(cpu, kPspErrorUnknownEvfId);
        return;
    }

    // The timeout is a pointer to a count of microseconds. A pointer that
    // is not there means the thread waits for ever.
    u32 timeout = 0xFFFFFFFFu;
    bool haveTimeout = false;
    if (timeoutAddress != 0 && context.memory != nullptr &&
        context.memory->mapped(timeoutAddress)) {
        timeout = context.memory->read32(timeoutAddress);
        haveTimeout = true;
    }

    if (eventFlagMatches(flag->bits, wanted, mode)) {
        traceEventFlag(cpu, context, "wait-hit", id, wanted, mode, flag);
        eventFlagApply(context, *flag, wanted, mode, resultAddress);
        returnValue(cpu, kPspOk);
        return;
    }
    traceEventFlag(cpu, context, "wait-block", id, wanted, mode, flag);

    if (!flag->waiting.empty() &&
        (flag->attr & kEventAttrWaitMultiple) == 0) {
        returnValue(cpu, kPspErrorEvfMulti);
        return;
    }

    // A timeout of zero means "do not wait at all".
    if (haveTimeout && timeout == 0) {
        returnValue(cpu, kPspErrorWaitTimeout);
        return;
    }

    flag->waiting.push_back(
        {context.currentThread, wanted, mode, resultAddress});
    if (context.currentThread != nullptr) {
        context.currentThread->state = HleThread::kSleeping;
        context.currentThread->waitingOnEventFlag = true;
        // The clock counts milliseconds, the timeout counts microseconds.
        context.currentThread->wakeTime =
            timeout == 0xFFFFFFFFu
                ? UINT64_MAX
                : context.clock + (static_cast<u64>(timeout) + 999) / 1000;
    }
    returnValue(cpu, kPspOk);
    if (!context.scheduleNext()) {
        cpu.halt("every guest thread is waiting", cpu.pc());
    }
}

void apiWaitEventFlag(Cpu &cpu, HleContext &context) {
    waitEventFlag(cpu, context);
}

void apiWaitEventFlagCB(Cpu &cpu, HleContext &context) {
    waitEventFlag(cpu, context);
}

void apiSetEventFlag(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    const u32 bits = argument(cpu, 1);
    for (HleEventFlag &flag : context.eventFlags) {
        if (flag.id != id) {
            continue;
        }
        flag.bits |= bits;
        traceEventFlag(cpu, context, "set", id, bits, 0, &flag);
        // Every thread whose pattern is now present wakes up.
        for (size_t i = 0; i < flag.waiting.size();) {
            HleEventFlag::Wait &wait = flag.waiting[i];
            if (!eventFlagMatches(flag.bits, wait.bits, wait.mode)) {
                ++i;
                continue;
            }
            eventFlagApply(context, flag, wait.bits, wait.mode,
                           wait.resultAddress);
            if (wait.thread != nullptr &&
                wait.thread->state != HleThread::kTerminated) {
                wait.thread->state = HleThread::kRunnable;
                wait.thread->wakeTime = 0;
                wait.thread->waitingOnEventFlag = false;
            }
            flag.waiting.erase(flag.waiting.begin() + i);
        }
        break;
    }
    returnValue(cpu, kPspOk);
    // The thread that was woken may outrank the one that set the flag.
    context.reschedule();
}

void apiClearEventFlag(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    const u32 bits = argument(cpu, 1);
    for (HleEventFlag &flag : context.eventFlags) {
        if (flag.id == id) {
            // The firmware keeps the pattern bits the caller names and
            // drops everything else: the argument is a mask, not a set of
            // bits to remove. A mask of zero therefore clears the whole
            // pattern, which is how the engine acknowledges a wake up.
            flag.bits &= bits;
            traceEventFlag(cpu, context, "clear", id, bits, 0, &flag);
            break;
        }
    }
    returnValue(cpu, kPspOk);
}

void apiPollEventFlag(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    const u32 wanted = argument(cpu, 1);
    const u32 mode = argument(cpu, 2);
    const u32 resultAddress = argument(cpu, 3);

    if ((mode & ~kEventWaitKnown) != 0) {
        returnValue(cpu, kPspErrorIllegalMode);
        return;
    }
    if (wanted == 0) {
        returnValue(cpu, kPspErrorEvfIlpat);
        return;
    }
    HleEventFlag *flag = findEventFlag(context, id);
    if (flag == nullptr) {
        returnValue(cpu, kPspErrorUnknownEvfId);
        return;
    }
    if (eventFlagMatches(flag->bits, wanted, mode)) {
        eventFlagApply(context, *flag, wanted, mode, resultAddress);
        returnValue(cpu, kPspOk);
        return;
    }
    // The poll failed. The caller gets the flag's current pattern.
    if (context.memory != nullptr && resultAddress != 0 &&
        (resultAddress & 3) == 0 && context.memory->mapped(resultAddress)) {
        context.memory->write32(resultAddress, flag->bits);
    }
    returnValue(cpu, kPspErrorEvfCond);
}

void apiCreateEventFlag(Cpu &cpu, HleContext &context) {
    // sceKernelCreateEventFlag(name, attributes, initialPattern, options).
    const u32 attr = argument(cpu, 1);
    const u32 initial = argument(cpu, 2);
    (void)argument(cpu, 0);
    (void)argument(cpu, 3);

    if ((attr & 0x100) != 0 || attr >= 0x300) {
        returnValue(cpu, kPspErrorIllegalAttr);
        return;
    }

    HleEventFlag flag;
    flag.id = context.allocateHandle();
    flag.attr = attr;
    flag.bits = initial;
    context.eventFlags.push_back(flag);
    if (context.traceCalls || context.traceEvents) {
        std::string name = "(none)";
        if (context.memory != nullptr) {
            name = readPspString(*context.memory, argument(cpu, 0), 32);
        }
        std::printf("evf: create     id 0x%08X attr 0x%08X pattern 0x%08X "
                    "name \"%s\" (pc 0x%08X)\n",
                    flag.id, attr, initial, name.c_str(), cpu.pc());
    }
    returnValue(cpu, static_cast<s32>(flag.id));
}

void apiDeleteEventFlag(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    for (size_t i = 0; i < context.eventFlags.size(); ++i) {
        if (context.eventFlags[i].id == id) {
            context.eventFlags.erase(context.eventFlags.begin() + i);
            break;
        }
    }
    returnValue(cpu, kPspOk);
}

// ---------------------------------------------------------------------------
// Mutexes and callbacks
// ---------------------------------------------------------------------------

void apiCreateLwMutex(Cpu &cpu, HleContext &context) {
    HleMutex mutex;
    mutex.id = context.allocateHandle();
    context.mutexes.push_back(mutex);
    returnValue(cpu, static_cast<s32>(mutex.id));
}

void apiLockLwMutex(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    for (HleMutex &mutex : context.mutexes) {
        if (mutex.id == id) {
            mutex.locked = true;
            mutex.owner = context.currentThread;
            break;
        }
    }
    returnValue(cpu, kPspOk);
}

void apiTryLockLwMutex(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    for (HleMutex &mutex : context.mutexes) {
        if (mutex.id == id) {
            if (mutex.locked && mutex.owner != context.currentThread) {
                returnValue(cpu, kPspErrorBusy);
            } else {
                mutex.locked = true;
                mutex.owner = context.currentThread;
                returnValue(cpu, kPspOk);
            }
            return;
        }
    }
    returnValue(cpu, kPspErrorInvalidHandle);
}

void apiUnlockLwMutex(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    for (HleMutex &mutex : context.mutexes) {
        if (mutex.id == id) {
            mutex.locked = false;
            mutex.owner = nullptr;
            break;
        }
    }
    returnValue(cpu, kPspOk);
}

void apiDeleteLwMutex(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    for (size_t i = 0; i < context.mutexes.size(); ++i) {
        if (context.mutexes[i].id == id) {
            context.mutexes.erase(context.mutexes.begin() + i);
            break;
        }
    }
    returnValue(cpu, kPspOk);
}

// ---------------------------------------------------------------------------
// Memory pools
//
// The PSP calls these "fast psp mutexes" (FPL). They hand out blocks of a
// fixed size out of one contiguous allocation. The game builds a slab
// allocator out of them: it creates a pool with a single block, takes the
// block, frees it and repeats that until the whole area is covered.
// ---------------------------------------------------------------------------

// The attributes the kernel knows about.
constexpr u32 kFplAttrFifo = 0x0000;
constexpr u32 kFplAttrPriority = 0x0100;
constexpr u32 kFplAttrHighMem = 0x4000;
constexpr u32 kFplAttrKnown =
    kFplAttrFifo | kFplAttrPriority | kFplAttrHighMem;

// Finds a pool by its identifier.
HleFpl *findFpl(HleContext &context, u32 id) {
    for (HleFpl &fpl : context.fpls) {
        if (fpl.id == id) {
            return &fpl;
        }
    }
    return nullptr;
}

// Hands out the first free block of a pool. Returns zero when the pool is
// full.
u32 allocateFplBlock(HleFpl &fpl) {
    for (size_t i = 0; i < fpl.used.size(); ++i) {
        if (!fpl.used[i]) {
            fpl.used[i] = true;
            return fpl.address + fpl.alignedSize * static_cast<u32>(i);
        }
    }
    return 0;
}

// Gives a block back to its pool.
bool freeFplBlock(HleFpl &fpl, u32 block) {
    if (fpl.alignedSize == 0 || block < fpl.address) {
        return false;
    }
    const u32 offset = block - fpl.address;
    if (offset % fpl.alignedSize != 0) {
        return false;
    }
    const size_t index = offset / fpl.alignedSize;
    if (index >= fpl.used.size() || !fpl.used[index]) {
        return false;
    }
    fpl.used[index] = false;
    return true;
}

void apiCreateFpl(Cpu &cpu, HleContext &context) {
    const u32 nameAddress = argument(cpu, 0);
    const u32 partition = argument(cpu, 1);
    const u32 attr = argument(cpu, 2);
    const u32 blockSize = argument(cpu, 3);
    const u32 numBlocks = argument(cpu, 4);
    const u32 optAddress = argument(cpu, 5);

    // Only the kernel and the user partition exist in the port.
    if (partition < 1 || partition > 6) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }
    if ((attr & ~kFplAttrKnown & ~0xFFu) != 0) {
        returnValue(cpu, kPspErrorInvalidArgument);
        return;
    }
    if (blockSize == 0 || numBlocks == 0) {
        returnValue(cpu, kPspErrorNoMemory);
        return;
    }

    // The optional structure holds the size of the structure itself and
    // the alignment of the blocks. A valid alignment is a power of two.
    u32 alignment = 4;
    if (optAddress != 0 && context.memory != nullptr) {
        const u32 optSize = context.memory->read32(optAddress);
        if (optSize >= 4) {
            alignment = context.memory->read32(optAddress + 4);
            if (alignment == 0 || (alignment & (alignment - 1)) != 0) {
                returnValue(cpu, kPspErrorInvalidArgument);
                return;
            }
        }
    }
    if (alignment < 4) {
        alignment = 4;
    }

    const u32 alignedSize = (blockSize + alignment - 1) & ~(alignment - 1);
    const u64 total = static_cast<u64>(alignedSize) * numBlocks;
    if (total > 0xFFFFFFFFull) {
        returnValue(cpu, kPspErrorNoMemory);
        return;
    }

    const u32 address = context.allocateMemory(static_cast<u32>(total));
    if (address == 0) {
        returnValue(cpu, kPspErrorNoMemory);
        return;
    }

    HleFpl fpl;
    fpl.id = context.allocateHandle();
    if (context.memory != nullptr && nameAddress != 0) {
        fpl.name = readPspString(*context.memory, nameAddress, 64);
    }
    fpl.attr = attr;
    fpl.blockSize = blockSize;
    fpl.alignedSize = alignedSize;
    fpl.numBlocks = numBlocks;
    fpl.address = address;
    fpl.used.assign(numBlocks, false);
    context.fpls.push_back(fpl);
    returnValue(cpu, static_cast<s32>(fpl.id));
}

void apiDeleteFpl(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    for (size_t i = 0; i < context.fpls.size(); ++i) {
        if (context.fpls[i].id == id) {
            // The pool's blocks are one allocation, so the whole area goes
            // back to the heap. The engine deletes its probe pools here.
            context.freeMemory(context.fpls[i].address);
            context.fpls.erase(context.fpls.begin() + i);
            break;
        }
    }
    returnValue(cpu, kPspOk);
}

void apiTryAllocateFpl(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    const u32 blockPointer = argument(cpu, 1);
    HleFpl *fpl = findFpl(context, id);
    if (fpl == nullptr) {
        returnValue(cpu, kPspErrorInvalidHandle);
        return;
    }
    const u32 block = allocateFplBlock(*fpl);
    if (block == 0) {
        returnValue(cpu, kPspErrorNoMemory);
        return;
    }
    if (context.memory != nullptr && blockPointer != 0) {
        context.memory->write32(blockPointer, block);
    }
    returnValue(cpu, kPspOk);
}

void apiAllocateFpl(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    const u32 blockPointer = argument(cpu, 1);
    HleFpl *fpl = findFpl(context, id);
    if (fpl == nullptr) {
        returnValue(cpu, kPspErrorInvalidHandle);
        return;
    }
    const u32 block = allocateFplBlock(*fpl);
    if (block == 0) {
        // The port does not block: the game always uses the non blocking
        // variant.
        returnValue(cpu, kPspErrorNoMemory);
        return;
    }
    if (context.memory != nullptr && blockPointer != 0) {
        context.memory->write32(blockPointer, block);
    }
    returnValue(cpu, kPspOk);
}

void apiFreeFpl(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    const u32 block = argument(cpu, 1);
    HleFpl *fpl = findFpl(context, id);
    if (fpl == nullptr) {
        returnValue(cpu, kPspErrorInvalidHandle);
        return;
    }
    returnValue(cpu, freeFplBlock(*fpl, block) ? kPspOk : kPspErrorInvalidArgument);
}

void apiSetCompilerVersion(Cpu &cpu, HleContext &context) {
    // The kernel only records the version the module was built with. The
    // port has no use for it.
    (void)context;
    (void)argument(cpu, 0);
    returnValue(cpu, kPspOk);
}

void apiSetCompiledSdkVersion(Cpu &cpu, HleContext &context) {
    (void)context;
    (void)argument(cpu, 0);
    returnValue(cpu, kPspOk);
}

void apiCreateCallback(Cpu &cpu, HleContext &context) {
    const u32 name = argument(cpu, 0);
    const u32 function = argument(cpu, 1);
    const u32 argumentValue = argument(cpu, 2);
    (void)name;
    HleCallback callback;
    callback.id = context.allocateHandle();
    callback.function = function;
    callback.argument = argumentValue;
    context.callbacks.push_back(callback);
    returnValue(cpu, static_cast<s32>(callback.id));
}

void apiCheckCallback(Cpu &cpu, HleContext &context) {
    const u32 id = argument(cpu, 0);
    for (const HleCallback &callback : context.callbacks) {
        if (callback.id == id) {
            returnValue(cpu, kPspOk);
            return;
        }
    }
    returnValue(cpu, kPspErrorInvalidHandle);
}

// ---------------------------------------------------------------------------
// Modules and the process
// ---------------------------------------------------------------------------

void apiExitGame(Cpu &cpu, HleContext &context) {
    (void)context;
    cpu.halt("the game called sceKernelExitGame", cpu.pc());
}

void apiRegisterExitCallback(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiGetThreadId(Cpu &cpu, HleContext &context) {
    returnValue(cpu, context.currentThread != nullptr
                         ? static_cast<s32>(context.currentThread->id)
                         : 1);
}

void apiPrintf(Cpu &cpu, HleContext &context) {
    const u32 format = argument(cpu, 0);
    if (context.memory == nullptr || context.platform == nullptr) {
        returnValue(cpu, 0);
        return;
    }
    const std::string text = readPspString(*context.memory, format, 1024);
    context.platform->log("guest: " + text);
    returnValue(cpu, static_cast<s32>(text.size()));
}

// ---------------------------------------------------------------------------
// The cache and the power manager
//
// The host has one view of the guest's memory, so the cache maintenance
// calls have nothing to do. The power tick only tells the kernel that the
// game is still running.
// ---------------------------------------------------------------------------

void apiDcacheWritebackAll(Cpu &cpu, HleContext &context) {
    (void)context;
    returnValue(cpu, kPspOk);
}

void apiDcacheWritebackRange(Cpu &cpu, HleContext &context) {
    (void)context;
    (void)argument(cpu, 0);
    (void)argument(cpu, 1);
    returnValue(cpu, kPspOk);
}

void apiDcacheInvalidateRange(Cpu &cpu, HleContext &context) {
    (void)context;
    (void)argument(cpu, 0);
    (void)argument(cpu, 1);
    returnValue(cpu, kPspOk);
}

void apiPowerTick(Cpu &cpu, HleContext &context) {
    (void)context;
    (void)argument(cpu, 0);
    returnValue(cpu, kPspOk);
}

} // namespace

void registerKernelApis(HleRegistry &registry) {
    registry.registerFunction("sceKernelMemcpy", &apiMemcpy);
    registry.registerFunction("sceKernelMemset", &apiMemset);
    registry.registerFunction("sceKernelAllocPartitionMemory",
                              &apiAllocPartitionMemory);
    registry.registerFunction("sceKernelFreePartitionMemory",
                              &apiFreePartitionMemory);
    registry.registerFunction("sceKernelGetBlockHeadAddr", &apiGetBlockHeadAddr);
    registry.registerFunction("sceKernelCpuSuspendIntr", &apiCpuSuspendIntr);
    registry.registerFunction("sceKernelCpuResumeIntr", &apiCpuResumeIntr);
    registry.registerFunction("sceKernelGetSystemTimeLow", &apiGetSystemTimeLow);
    registry.registerFunction("sceKernelGetSystemTimeWide", &apiGetSystemTimeWide);
    registry.registerFunction("sceKernelLibcTime", &apiLibcTime);
    registry.registerFunction("sceKernelLibcClock", &apiLibcClock);
    registry.registerFunction("sceKernelLibcGettimeofday", &apiLibcGettimeofday);

    registry.registerFunction("sceKernelCreateThread", &apiCreateThread);
    registry.registerFunction("sceKernelStartThread", &apiStartThread);
    registry.registerFunction("sceKernelExitThread", &apiExitThread);
    registry.registerFunction("sceKernelExitDeleteThread", &apiExitDeleteThread);
    registry.registerFunction("sceKernelTerminateThread", &apiTerminateThread);
    registry.registerFunction("sceKernelTerminateDeleteThread",
                              &apiTerminateDeleteThread);
    registry.registerFunction("sceKernelDeleteThread", &apiDeleteThread);
    registry.registerFunction("sceKernelDelayThread", &apiDelayThread);
    registry.registerFunction("sceKernelWaitSema", &apiWaitSema);
    registry.registerFunction("sceKernelSignalSema", &apiSignalSema);
    registry.registerFunction("sceKernelPollSema", &apiPollSema);
    registry.registerFunction("sceKernelCreateSema", &apiCreateSema);
    registry.registerFunction("sceKernelDeleteSema", &apiDeleteSema);
    registry.registerFunction("sceKernelWaitEventFlag", &apiWaitEventFlag);
    registry.registerFunction("sceKernelSetEventFlag", &apiSetEventFlag);
    registry.registerFunction("sceKernelClearEventFlag", &apiClearEventFlag);
    registry.registerFunction("sceKernelPollEventFlag", &apiPollEventFlag);
    registry.registerFunction("sceKernelCreateEventFlag", &apiCreateEventFlag);
    registry.registerFunction("sceKernelDeleteEventFlag", &apiDeleteEventFlag);
    registry.registerFunction("sceKernelCreateLwMutex", &apiCreateLwMutex);
    registry.registerFunction("sceKernelLockLwMutex", &apiLockLwMutex);
    registry.registerFunction("sceKernelTryLockLwMutex_600", &apiTryLockLwMutex);
    registry.registerFunction("sceKernelUnlockLwMutex", &apiUnlockLwMutex);
    registry.registerFunction("sceKernelDeleteLwMutex", &apiDeleteLwMutex);
    registry.registerFunction("sceKernelCreateCallback", &apiCreateCallback);
    registry.registerFunction("sceKernelCheckCallback", &apiCheckCallback);

    registry.registerFunction("sceKernelExitGame", &apiExitGame);
    registry.registerFunction("sceKernelRegisterExitCallback",
                              &apiRegisterExitCallback);
    registry.registerFunction("sceKernelGetThreadId", &apiGetThreadId);
    registry.registerFunction("sceKernelPrintf", &apiPrintf);

    // The cache maintenance calls have no effect on the host.
    registry.registerFunction("sceKernelDcacheWritebackAll",
                              &apiDcacheWritebackAll);
    registry.registerFunction("sceKernelDcacheInvalidateRange",
                              &apiDcacheInvalidateRange);
    registry.registerFunction("sceKernelDcacheWritebackRange",
                              &apiDcacheWritebackRange);
    registry.registerFunction("sceKernelSetCompilerVersion", &apiSetCompilerVersion);
    registry.registerFunction("sceKernelSetCompiledSdkVersion600_602",
                              &apiSetCompiledSdkVersion);
    registry.registerFunction("sceKernelVolatileMemLock", &apiVolatileMemLock);
    registry.registerFunction("sceKernelVolatileMemUnlock", &apiVolatileMemUnlock);
    registry.registerFunction("sceKernelPowerTick", &apiPowerTick);
    registry.registerFunction("sceKernelDelaySysClockThread",
                              &apiDelaySysClockThread);
    registry.registerFunction("sceKernelWaitEventFlagCB", &apiWaitEventFlagCB);
    registry.registerFunction("sceKernelCreateFpl", &apiCreateFpl);
    registry.registerFunction("sceKernelTryAllocateFpl", &apiTryAllocateFpl);
    registry.registerFunction("sceKernelAllocateFpl", &apiAllocateFpl);
    registry.registerFunction("sceKernelFreeFpl", &apiFreeFpl);
    registry.registerFunction("sceKernelDeleteFpl", &apiDeleteFpl);
    registry.registerFunction("sceKernelDelayThreadCB", &apiDelayThreadCB);
    registry.registerFunction("sceKernelWaitThreadEnd", &apiWaitThreadEnd);
    registry.registerFunction("sceKernelReferThreadStatus", &apiReferThreadStatus);
    registry.registerFunction("sceKernelSuspendThread", &apiSuspendThread);
    registry.registerFunction("sceKernelResumeThread", &apiResumeThread);
    registry.registerFunction("sceKernelChangeThreadPriority",
                              &apiChangeThreadPriority);
    registry.registerFunction("sceKernelChangeCurrentThreadAttr",
                              &apiChangeCurrentThreadAttr);
    registry.registerFunction("sceKernelLoadModule", &apiLoadModule);
    registry.registerFunction("sceKernelStartModule", &apiStartModule);
    registry.registerFunction("sceKernelUnloadModule", &apiUnloadModule);
    registry.registerFunction("sceKernelStopModule", &apiStopModule);
    registry.registerFunction("sceKernelStopUnloadSelfModuleWithStatus",
                              &apiStopUnloadSelfModuleWithStatus);
    registry.registerFunction("sceKernelGetModuleIdByAddress",
                              &apiGetModuleIdByAddress);
    registry.registerFunction("sceKernelGetModuleId", &apiGetModuleId);
    registry.registerFunction("sceKernelQueryModuleInfo",
                              &apiQueryModuleInfo);
    registry.registerFunction("sceKernelStdout", [] (Cpu &cpu, HleContext &context) {
        (void)context;
        returnValue(cpu, 1); // stdout = 1
    });
    registry.registerFunction("sceKernelStderr", [] (Cpu &cpu, HleContext &context) {
        (void)context;
        returnValue(cpu, 2); // stderr = 2
    });
    registry.registerFunction("sceKernelStdin", [] (Cpu &cpu, HleContext &context) {
        (void)context;
        returnValue(cpu, 0); // stdin = 0
    });
}

} // namespace psp
} // namespace gameport
