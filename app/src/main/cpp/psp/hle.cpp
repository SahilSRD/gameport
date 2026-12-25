// hle.cpp - the host side of the PSP API.

#include "psp/hle.h"

#include <cstdio>

#include "psp/nid.h"
#include "psp/api_common.h"

namespace gameport {
namespace psp {

namespace {

// The default implementation of a symbol the port has not written yet: it
// reports the call and returns zero.
void stubImplementation(Cpu &cpu, HleContext &context) {
    (void)context;
    // A stub hands back zero, in both of the return registers.
    cpu.setReg(kRegV0, 0);
    cpu.setReg(kRegV1, 0);
}

} // namespace

HleRegistry::HleRegistry() {
    registerKernelApis(*this);
    registerIoApis(*this);
    registerGraphicApis(*this);
    registerAudioApis(*this);
    registerMediaApis(*this);
    registerUtilityApis(*this);
}

void HleRegistry::registerFunction(const char *name, HleFunction function) {
    if (name == nullptr || function == nullptr) {
        return;
    }
    functions_[name] = function;
    implemented_[name] = true;
}

void HleRegistry::registerStub(const char *name) {
    if (name == nullptr) {
        return;
    }
    if (functions_.find(name) != functions_.end()) {
        return;
    }
    functions_[name] = &stubImplementation;
    implemented_[name] = false;
}

HleFunction HleRegistry::find(const char *name) const {
    if (name == nullptr) {
        return nullptr;
    }
    const auto it = functions_.find(name);
    return it != functions_.end() ? it->second : nullptr;
}

HleFunction HleRegistry::stubFunction() {
    return &stubImplementation;
}

HleFunction HleRegistry::findOrStub(const char *name) const {
    const HleFunction function = find(name);
    return function != nullptr ? function : stubFunction();
}

bool HleRegistry::implemented(const char *name) const {
    if (name == nullptr) {
        return false;
    }
    const auto it = implemented_.find(name);
    return it != implemented_.end() && it->second;
}

size_t HleRegistry::implementedCount() const {
    size_t count = 0;
    for (const auto &entry : implemented_) {
        if (entry.second) {
            ++count;
        }
    }
    return count;
}

HleModule::HleModule(const HleRegistry &registry, const LoadedModule &module,
                     HleContext &context)    : registry_(registry), context_(context) {
    names_.reserve(module.importNids.size());
    functions_.reserve(module.importNids.size());

    for (u32 nid : module.importNids) {
        const char *name = nidName(nid);
        names_.push_back(name != nullptr ? name : "");
        HleFunction function = nullptr;
        if (name != nullptr) {
            // A symbol the port knows nothing about still gets an entry:
            // the call is reported and the function hands back zero.
            function = registry_.findOrStub(name);
        } else {
            function = registry_.stubFunction();
        }
        functions_.push_back(function);
        if (name != nullptr && registry_.implemented(name)) {
            ++implemented_;
        }
    }
}

const std::string &HleModule::symbolName(u32 index) const {
    static const std::string empty;
    if (index >= names_.size()) {
        return empty;
    }
    return names_[index];
}

bool HleModule::call(u32 index, Cpu &cpu) {
    if (index >= functions_.size()) {
        return false;
    }
    HleFunction function = functions_[index];
    if (function == nullptr) {
        return false;
    }
    ++context_.callCounts[names_[index]];
    if (!registry_.implemented(names_[index].c_str())) {
        bool known = false;
        for (const std::string &name : context_.unimplementedCalls) {
            if (name == names_[index]) {
                known = true;
                break;
            }
        }
        if (!known) {
            context_.unimplementedCalls.push_back(names_[index]);
        }
    }
    if (context_.traceCalls && context_.platform != nullptr) {
        // The game calls some APIs thousands of times a second, so only
        // the first few calls of each symbol are written to the log.
        u64 &count = context_.traceCounts[names_[index]];
        if (count < context_.traceCallLimit) {
            ++count;
            std::string line = "guest: " + names_[index];
            // The arguments live in the registers, in the PSP's own order.
            static const u32 kArgumentRegisters[8] = {
                kRegA0, kRegA1, kRegA2, kRegA3,
                kRegT0, kRegT1, kRegT2, kRegT3,
            };
            for (u32 argument = 0; argument < 8; ++argument) {
                char buffer[16];
                std::snprintf(buffer, sizeof(buffer), " %08X",
                              cpu.reg(kArgumentRegisters[argument]));
                line += buffer;
            }
            char buffer[96];
            std::snprintf(buffer, sizeof(buffer), "  (pc 0x%08X", cpu.pc());
            line += buffer;
            // The thread the call came from, so that a call made by the
            // loader can be told apart from the same call made by the
            // sound thread.
            if (context_.currentThread != nullptr &&
                context_.currentThread->name != 0 &&
                context_.memory != nullptr) {
                std::snprintf(buffer, sizeof(buffer), " \"%s\"",
                              readPspString(*context_.memory,
                                            context_.currentThread->name, 32)
                                  .c_str());
                line += buffer;
            }
            line += ")";
            context_.platform->log(line);
        }
    }
    context_.currentApi = names_[index].c_str();
    function(cpu, context_);
    context_.currentApi = nullptr;
    return true;
}

bool HleModule::threadReturned(Cpu &cpu) {
    // The thread's entry function has finished. The kernel retires the
    // thread and hands the processor to the next one that can run.
    if (context_.currentThread != nullptr) {
        if (context_.platform != nullptr) {
            char buffer[160];
            std::snprintf(buffer, sizeof(buffer),
                          "guest: thread 0x%X (entry 0x%08X) returned at "
                          "0x%08X",
                          context_.currentThread->id,
                          context_.currentThread->entry,
                          cpu.pc());
            context_.platform->log(buffer);
            for (u32 address : cpu.callStack()) {
                std::snprintf(buffer, sizeof(buffer), "guest:   called from 0x%08X",
                              address);
                context_.platform->log(buffer);
            }
            const auto &recent = cpu.recentInstructions();
            const size_t first = recent.size() > 64 ? recent.size() - 64 : 0;
            for (size_t i = first; i < recent.size(); ++i) {
                std::snprintf(buffer, sizeof(buffer),
                              "guest:   recent 0x%08X %08X", recent[i].first,
                              recent[i].second);
                context_.platform->log(buffer);
            }
        }
        context_.currentThread->state = HleThread::kTerminated;
    }
    if (!context_.scheduleNext()) {
        cpu.halt("every guest thread has finished", cpu.pc());
        return false;
    }
    return true;
}

std::vector<std::string> HleModule::missingSymbols() const {
    std::vector<std::string> missing;
    for (u32 i = 0; i < names_.size(); ++i) {
        if (functions_[i] == nullptr ||
            !registry_.implemented(names_[i].c_str())) {
            missing.push_back(names_[i]);
        }
    }
    return missing;
}

u32 HleContext::allocateStack(u32 size) {
    if (size == 0) {
        size = 0x1000;
    }
    const u32 aligned = (size + 15) & ~15u;
    if (stackUsed + aligned > stackLimit) {
        return 0;
    }
    const u32 top = stackTop - stackUsed;
    stackUsed += aligned;
    return top;
}

u32 HleContext::allocateMemory(u32 size, u32 alignment) {
    if (size == 0 || heapSize == 0) {
        return 0;
    }
    if (alignment < 16) {
        alignment = 16;
    }
    if ((alignment & (alignment - 1)) != 0) {
        return 0;
    }
    if (heapFree.empty() && heapAllocations.empty()) {
        heapFree.push_back({heapBase, heapSize});
    }
    const u32 rounded = (size + 15) & ~15u;
    for (size_t index = 0; index < heapFree.size(); ++index) {
        HeapBlock &block = heapFree[index];
        const u32 start = (block.address + alignment - 1) & ~(alignment - 1);
        const u32 skip = start - block.address;
        if (block.size < skip || block.size - skip < rounded) {
            continue;
        }
        const u32 total = skip + rounded;
        HeapAllocation allocation;
        allocation.base = block.address;
        allocation.size = total;
        heapAllocations[start] = allocation;
        if (block.size > total) {
            block.address += total;
            block.size -= total;
        } else {
            heapFree.erase(heapFree.begin() + index);
        }
        heapUsed += total;
        allocatedBytes += size;
        if (memory != nullptr) {
            memory->fill(start, 0, size);
        }
        return start;
    }
    return 0;
}

bool HleContext::freeMemory(u32 address) {
    const std::map<u32, HeapAllocation>::iterator found =
        heapAllocations.find(address);
    if (found == heapAllocations.end()) {
        return false;
    }
    HeapBlock released;
    released.address = found->second.base;
    released.size = found->second.size;
    if (heapUsed >= released.size) {
        heapUsed -= released.size;
    } else {
        heapUsed = 0;
    }
    heapAllocations.erase(found);

    // Put the block back in address order and merge it with the free
    // blocks it now touches, so that a pool that is deleted leaves the heap
    // as one piece again.
    size_t index = 0;
    while (index < heapFree.size() && heapFree[index].address < released.address) {
        ++index;
    }
    heapFree.insert(heapFree.begin() + static_cast<std::ptrdiff_t>(index), released);
    if (index + 1 < heapFree.size() &&
        heapFree[index].address + heapFree[index].size ==
            heapFree[index + 1].address) {
        heapFree[index].size += heapFree[index + 1].size;
        heapFree.erase(heapFree.begin() + static_cast<std::ptrdiff_t>(index) + 1);
    }
    if (index > 0 &&
        heapFree[index - 1].address + heapFree[index - 1].size ==
            heapFree[index].address) {
        heapFree[index - 1].size += heapFree[index].size;
        heapFree.erase(heapFree.begin() + static_cast<std::ptrdiff_t>(index));
    }
    return true;
}

bool HleContext::scheduleNext(bool preempt) {
    if (cpu == nullptr) {
        return false;
    }
    ++scheduleCount;
    if (!preempt && currentThread != nullptr &&
        currentThread->state == HleThread::kRunnable) {
        // The thread did not actually block.
        return true;
    }

    if (currentThread != nullptr) {
        cpu->saveState(&currentThread->cpuState);
        currentThread->hasState = true;
    }

    // The loop walks over the threads a few times: when nothing can run,
    // the clock moves forward to the next wake up and the threads that
    // are waiting for it become runnable again.
    for (int pass = 0; pass < 16; ++pass) {
        // Wake up the threads whose timeout has passed.
        for (const std::unique_ptr<HleThread> &thread : threads) {
            if ((thread->state != HleThread::kSleeping &&
                 thread->state != HleThread::kWaiting) ||
                thread->wakeTime > clock) {
                continue;
            }
            if (thread->waitingOnEventFlag) {
                // The wait on the event flag ran out of time. The thread
                // leaves the flag's waiting list and sees the error.
                removeEventFlagWaiter(*thread);
                thread->waitingOnEventFlag = false;
                if (thread->hasState) {
                    thread->cpuState.gpr[kRegV0] = kPspErrorWaitTimeout;
                }
            } else if (thread->waitingOnSema) {
                removeSemaphoreWaiter(*thread);
                thread->waitingOnSema = false;
                if (thread->hasState) {
                    thread->cpuState.gpr[kRegV0] = kPspErrorWaitTimeout;
                }
            } else if (thread->waitingOnThreadId != 0) {
                thread->waitingOnThreadId = 0;
                if (thread->hasState) {
                    thread->cpuState.gpr[kRegV0] = kPspErrorWaitTimeout;
                }
            }
            thread->state = HleThread::kRunnable;
        }

        // The PSP runs the runnable thread with the highest priority,
        // which is the one with the smallest priority number.
        HleThread *next = nullptr;
        for (const std::unique_ptr<HleThread> &thread : threads) {
            if (thread->state != HleThread::kRunnable) {
                continue;
            }
            if (next == nullptr || thread->priority < next->priority) {
                next = thread.get();
            }
        }

        if (next == nullptr) {
            // Nothing can run. Move the clock to the next wake up.
            u64 earliest = UINT64_MAX;
            for (const std::unique_ptr<HleThread> &thread : threads) {
                if ((thread->state == HleThread::kSleeping ||
                     thread->state == HleThread::kWaiting) &&
                    thread->wakeTime < earliest) {
                    earliest = thread->wakeTime;
                }
            }
            if (earliest == UINT64_MAX) {
                return false;
            }
            if (earliest > clock) {
                clock = earliest;
            }
            continue;
        }

        currentThread = next;
        if (!next->hasState) {
            ThreadState state;
            state.pc = next->entry;
            state.gpr[kRegSp] = next->stackTop;
            state.gpr[kRegGp] = 0;
            state.gpr[kRegFp] = next->stackTop;
            state.gpr[kRegA0] = next->argumentSize;
            state.gpr[kRegA1] = next->argumentAddress;
            // The link register of a fresh thread points at the kernel's
            // thread exit stub. Returning to it ends the thread, which the
            // CPU recognises as a jump to address zero.
            state.gpr[kRegRa] = 0;
            next->cpuState = state;
            next->hasState = true;
        }
        cpu->restoreState(next->cpuState);
        return true;
    }

    return false;
}

void HleContext::reschedule() {
    if (cpu == nullptr || currentThread == nullptr) {
        return;
    }
    // The PSP hands the processor to the runnable thread with the highest
    // priority as soon as one of them outranks the running thread.
    for (const std::unique_ptr<HleThread> &thread : threads) {
        if (thread->state == HleThread::kRunnable &&
            thread->priority < currentThread->priority) {
            scheduleNext(true);
            return;
        }
    }
}

void HleContext::removeEventFlagWaiter(HleThread &thread) {
    for (HleEventFlag &flag : eventFlags) {
        for (size_t i = 0; i < flag.waiting.size(); ++i) {
            if (flag.waiting[i].thread == &thread) {
                flag.waiting.erase(flag.waiting.begin() + i);
                return;
            }
        }
    }
}

void HleContext::removeSemaphoreWaiter(HleThread &thread) {
    for (HleSemaphore &semaphore : semaphores) {
        for (size_t i = 0; i < semaphore.waiting.size(); ++i) {
            if (semaphore.waiting[i] == &thread) {
                semaphore.waiting.erase(semaphore.waiting.begin() + i);
                return;
            }
        }
    }
}

void HleContext::wakeThreadWaiters(u32 threadId) {
    if (threadId == 0) {
        return;
    }
    for (const std::unique_ptr<HleThread> &thread : threads) {
        if (thread->state == HleThread::kWaiting &&
            thread->waitingOnThreadId == threadId) {
            thread->waitingOnThreadId = 0;
            thread->wakeTime = 0;
            thread->state = HleThread::kRunnable;
            if (thread->hasState) {
                thread->cpuState.gpr[kRegV0] = kPspOk;
            }
        }
    }
}

void HleContext::wakeExpiredThreads() {
    if (cpu == nullptr) {
        return;
    }
    for (const std::unique_ptr<HleThread> &thread : threads) {
        if ((thread->state != HleThread::kSleeping &&
             thread->state != HleThread::kWaiting) ||
            thread->wakeTime > clock) {
            continue;
        }
        if (thread->waitingOnEventFlag) {
            removeEventFlagWaiter(*thread);
            thread->waitingOnEventFlag = false;
            if (thread->hasState) {
                thread->cpuState.gpr[kRegV0] = kPspErrorWaitTimeout;
            }
        } else if (thread->waitingOnSema) {
            removeSemaphoreWaiter(*thread);
            thread->waitingOnSema = false;
            if (thread->hasState) {
                thread->cpuState.gpr[kRegV0] = kPspErrorWaitTimeout;
            }
        } else if (thread->waitingOnThreadId != 0) {
            thread->waitingOnThreadId = 0;
            if (thread->hasState) {
                thread->cpuState.gpr[kRegV0] = kPspErrorWaitTimeout;
            }
        }
        thread->state = HleThread::kRunnable;
    }
}

void HleContext::sleepCurrent(u64 ticks) {
    if (currentThread != nullptr) {
        currentThread->wakeTime = clock + ticks;
        currentThread->state = HleThread::kSleeping;
    }
    if (!scheduleNext() && cpu != nullptr) {
        cpu->halt("every guest thread is asleep", cpu->pc());
    }
}

void HleContext::waitForVblank() {
    if (currentThread != nullptr) {
        currentThread->wakeTime = nextVblank;
        currentThread->state = HleThread::kSleeping;
        nextVblank += frameTicks;
    }
    if (!scheduleNext() && cpu != nullptr) {
        cpu->halt("every guest thread is asleep", cpu->pc());
    }
}

} // namespace psp
} // namespace gameport
