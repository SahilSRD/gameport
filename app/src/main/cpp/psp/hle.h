// hle.h - the host side of the PSP API.
//
// The game module imports 216 functions from 23 PSP libraries. Every one of
// them is called through an import stub, which the module loader replaces
// with a syscall trap. The CPU core catches the trap and hands the index
// of the imported symbol to the HLE layer, which runs the host
// implementation.
//
// The implementations live in api_*.cpp and are registered by name. The
// mapping from a NID to a name comes from the generated table in
// nid_table_data.inc, so a symbol the game imports is bound to its
// implementation by name rather than by a hard coded index.
//
// Every imported symbol gets an entry, even the ones with no
// implementation yet: those are "stubs" that report the call and return
// zero, so that the trace of a running game shows which APIs the game
// actually reaches for.

#ifndef GAMEPORT_PSP_HLE_H
#define GAMEPORT_PSP_HLE_H

#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "psp/audio_mixer.h"
#include "psp/cpu.h"
#include "psp/ge.h"
#include "psp/module.h"
#include "psp/types.h"

namespace gameport {
namespace psp {

// The PSP's file flags, as the game sees them.
enum IoFlags : u32 {
    kIoRead = 0x0001,
    kIoWrite = 0x0002,
    kIoReadWrite = 0x0003,
    kIoAppend = 0x0008,
    kIoCreate = 0x0200,
    kIoTruncate = 0x0400,
    kIoExclusive = 0x0800,
    kIoTruncateExisting = 0x0800,
    kIoNoWait = 0x8000,
    kIoDirect = 0x4000,
    kIoNoRead = 0x80000000,
};

// The PSP's timestamps.
//
// The PSP keeps the date and the time in separate sixteen bit fields and
// the microseconds in a word of their own, so the whole structure is
// sixteen bytes.
struct IoDateTime {
    s16 year = 0;
    s16 month = 0;
    s16 day = 0;
    s16 hour = 0;
    s16 minute = 0;
    s16 second = 0;
    u32 microsecond = 0;
};

// The PSP's stat structure.
//
// The layout matters: the game reads the size of a file from the third
// word of the structure, so the port has to put it in the same place as
// the PSP's own kernel does. The structure is eighty eight bytes long and
// the last twenty four of them are private to the caller: the PSP's
// kernel leaves them alone when it fills the rest in.
struct IoStat {
    // The kind of the entry: 0x1000 for a directory, 0x2000 for a file.
    u32 mode = 0;
    // The attributes: 0x10 for a directory, 0x20 for a file.
    u32 attr = 0;
    // The size of the file, in bytes.
    u64 size = 0;
    // The three timestamps.
    IoDateTime cTime;
    IoDateTime aTime;
    IoDateTime mTime;
    // The private words, which the kernel does not touch.
    u32 privateMember[6] = {};
};

// The size of the part of the stat structure that the PSP's kernel fills
// in. The private words past it keep the values the caller had.
constexpr u32 kIoStatWrittenSize = 64;

// The PSP's directory entries, as the game sees them.
struct IoDirent {
    IoStat stat;
    char name[256];
    u32 privateMember;
};

// The PSP's error codes.
enum PspError : u32 {
    kPspOk = 0x00000000u,
    kPspErrorNotImplemented = 0x8000FFFFu,
    kPspErrorNoSuchFile = 0x80020001u,
    kPspErrorFileExists = 0x80020002u,
    kPspErrorNotFound = 0x80020003u,
    kPspErrorInvalidArgument = 0x80020004u,
    kPspErrorInvalidHandle = 0x80020005u,
    kPspErrorNoMemory = 0x80020006u,
    kPspErrorNoSpace = 0x80020007u,
    kPspErrorReadOnly = 0x80020008u,
    kPspErrorTimeout = 0x80020009u,
    kPspErrorBusy = 0x8002000Au,
    kPspErrorCancelled = 0x8002000Bu,
    kPspErrorAlready = 0x8002000Cu,
    kPspErrorIllegal = 0x80020025u,
    kPspErrorNoMemory2 = 0x80070001u,

    // The kernel's own error codes.
    kPspErrorIllegalAttr = 0x80020191u,
    kPspErrorIllegalPriority = 0x80020193u,
    kPspErrorIllegalMode = 0x80020195u,
    kPspErrorUnknownEvfId = 0x8002019Au,
    kPspErrorDormant = 0x800201A2u,
    kPspErrorWaitTimeout = 0x800201A8u,
    kPspErrorEvfCond = 0x800201AFu,
    kPspErrorEvfMulti = 0x800201B0u,
    kPspErrorEvfIlpat = 0x800201B1u,
    kPspErrorInvalidMode = 0x80000107u,
    kPspErrorVmemInUse = 0x802B0200u,

    // The sound core's error codes.
    kSasErrorInvalidGrain = 0x80420001u,
    kSasErrorInvalidMaxVoices = 0x80420002u,
    kSasErrorInvalidOutputMode = 0x80420003u,
    kSasErrorInvalidSampleRate = 0x80420004u,
    kSasErrorBadAddress = 0x80420005u,
    kSasErrorRevInvalidType = 0x80420020u,
    kSasErrorRevInvalidFeedback = 0x80420021u,
    kSasErrorRevInvalidDelay = 0x80420022u,
    kSasErrorRevInvalidVolume = 0x80420023u,
};

// The host services the HLE layer needs. The Android build backs these
// with the app's asset manager, the OpenGL ES context and AAudio; the host
// test backs them with the real file system.
class HlePlatform {
  public:
    virtual ~HlePlatform() = default;

    // Writes a line to the log.
    virtual void log(const std::string &text) = 0;

    // Hands a block of interleaved stereo PCM to the host's audio device.
    // Called from the guest's audio thread. Must not block longer than the
    // audio's own duration. `frames` is the number of stereo frames.
    // `sampleRate` is the sample rate of the provided samples.
    virtual void submitAudio(const s16 *samples, u32 frames, u32 sampleRate) {}

    // File system. Paths are PSP paths, for example "ms0:/USRDIR/...".
    virtual int open(const std::string &path, u32 flags, u32 mode) = 0;
    virtual int close(int fd) = 0;
    virtual s32 read(int fd, void *buffer, u32 size) = 0;
    virtual s32 write(int fd, const void *buffer, u32 size) = 0;
    virtual s32 seek(int fd, s64 offset, u32 whence) = 0;
    virtual int stat(const std::string &path, IoStat *out) = 0;
    virtual int mkdir(const std::string &path) = 0;
    virtual int rmdir(const std::string &path) = 0;
    virtual int remove(const std::string &path) = 0;
    virtual int rename(const std::string &from, const std::string &to) = 0;
    virtual int dopen(const std::string &path) = 0;
    virtual int dread(int fd, IoDirent *entry) = 0;
    virtual int dclose(int fd) = 0;

    // The wall clock, in seconds since the epoch.
    virtual s64 time() = 0;

    // The number of milliseconds the guest has been running.
    virtual u32 ticks() = 0;

    // The size of an open file and the sector the file starts at.
    //
    // The sound system asks the device for both: it turns the sector into
    // the file's place on the disc and adds the offsets it reads from the
    // package headers to it.
    virtual bool fileInfo(int fd, u32 *startSector, u64 *size) = 0;
};

// The state of one guest thread.
struct HleThread {
    enum State {
        kCreated,
        kRunnable,
        kSleeping,
        kWaiting,
        kTerminated,
    };

    u32 id = 0;
    u32 entry = 0;
    u32 stackSize = 0;
    u32 stackTop = 0;
    u32 priority = 0;
    u32 name = 0;
    u32 attributes = 0;
    s32 exitStatus = 0;
    State state = kCreated;
    u64 wakeTime = 0;
    u32 argumentAddress = 0;
    u32 argumentSize = 0;
    std::vector<u8> argument;
    bool hasState = false;
    // Set while the thread waits on an event flag. The scheduler takes the
    // thread off the flag's waiting list when its timeout expires.
    bool waitingOnEventFlag = false;
    // Set while the thread waits on a semaphore.
    bool waitingOnSema = false;
    // Non-zero while the thread waits for another thread to end.
    u32 waitingOnThreadId = 0;
    ThreadState cpuState;
};

// A counting semaphore.
struct HleSemaphore {
    u32 id = 0;
    s32 count = 0;
    std::vector<HleThread *> waiting;
};

// A bit mask the threads wait on.
//
// The flag holds a pattern of bits. A thread waits until the bits it asks
// for are present; the wait mode says which bits have to match and what is
// cleared when the wait succeeds.
struct HleEventFlag {
    u32 id = 0;
    // The attributes the flag was created with. The only one that matters
    // is the "wait multiple" bit, which allows more than one thread to
    // wait on the same flag.
    u32 attr = 0;
    // The bits that are currently set.
    u32 bits = 0;
    struct Wait {
        HleThread *thread;
        u32 bits;
        u32 mode;
        u32 resultAddress;
    };
    std::vector<Wait> waiting;
};

// A lightweight mutex.
struct HleMutex {
    u32 id = 0;
    bool locked = false;
    HleThread *owner = nullptr;
};

// A callback the kernel would run at a given moment.
struct HleCallback {
    u32 id = 0;
    u32 function = 0;
    u32 argument = 0;
};

// A pool of equally sized memory blocks.
//
// The PSP calls this a "fast psp mutex" (FPL). The game uses it as a
// slab allocator: it creates a pool with one block, hands the block out
// and frees it again, and repeats that until the whole area is covered.
struct HleFpl {
    u32 id = 0;
    std::string name;
    u32 attr = 0;
    u32 blockSize = 0;
    u32 alignedSize = 0;
    u32 numBlocks = 0;
    u32 address = 0;
    std::vector<bool> used;
};

// The sound channel the game pushes its samples into.
//
// The PSP's sound core plays the samples at a fixed rate and holds two
// buffers. The call that hands a buffer over waits until the hardware has
// room for another one, which is what keeps the game's sound thread from
// spinning.
struct HleAudioChannel {
    bool reserved = false;
    // The length of one buffer, in stereo frames.
    u32 sampleCount = 0;
    // The rate the hardware plays the samples at.
    u32 sampleRate = 44100;
    // The times at which the buffers that are still playing will be done.
    std::deque<u64> playing;
};

// The state the HLE implementations share.
struct HleContext {
    HleContext() = default;

    Memory *memory = nullptr;
    HlePlatform *platform = nullptr;
    Cpu *cpu = nullptr;

    // The geometry engine. It is owned by the host and shared with the
    // display and graphics calls.
    GeContext *ge = nullptr;

    // Writes every PSP API call to the log. The host test turns this on;
    // the Android build leaves it off.
    bool traceCalls = false;

    // Writes only the event flag operations to the log, which is how a
    // thread left waiting on a flag is traced back to whoever was meant to
    // set it without paying for a log of every call.
    bool traceEvents = false;

    // How many calls of each symbol are written to the log.
    u64 traceCallLimit = 4;

    // The state of the interrupt flag, saved by sceKernelCpuSuspendIntr.
    u32 savedInterruptState = 0;

    // The port's own clock, in milliseconds since the guest started.
    //
    // It only moves when every thread is waiting, so the guest runs as
    // fast as the host allows instead of at the speed of the wall clock.
    u64 clock = 0;

    // The display refresh period and the time of the next vertical blank.
    u64 frameTicks = 16;
    u64 nextVblank = 0;

    // The callback the display runs at every vertical blank, if the game
    // registered one.
    u32 vblankCallback = 0;

    // The sound core's output mode, which the game asks for with
    // __sceSasGetOutputmode.
    u32 sasOutputMode = 0;

    // The sound core's grain size (samples per channel per voice), set by
    // __sceSasInit.
    u32 sasGrainSize = 0;

    // The sound channel the game pushes its samples into.
    HleAudioChannel audio;

    // The PCM mixer for SasCore voices. Initialised on first audio init.
    AudioMixer audioMixer;

    // Whether the audio streams have been loaded.
    bool audioStreamsLoaded = false;

    // How often the scheduler had to pick another thread. The host test
    // uses it to show how much of the run is spent switching threads.
    u64 scheduleCount = 0;

    // The name of the API that is running right now. The host test shows
    // it when a run gets stuck.
    const char *currentApi = nullptr;

    // True once the game has locked the volatile memory region.
    bool volatileMemoryLocked = false;

    // The heap the memory APIs allocate from. On the PSP this is the free
    // part of the user partition, above the game's own module.
    u32 heapBase = 0;
    u32 heapSize = 0;
    u32 heapUsed = 0;

    // The parts of the heap that are still free, in address order, and the
    // blocks that have been handed out. The engine measures how much memory
    // it can have by creating and deleting a fixed size pool of every size
    // it tries, so the memory has to come back to the heap.
    struct HeapBlock {
        u32 address = 0;
        u32 size = 0;
    };
    struct HeapAllocation {
        u32 base = 0;
        u32 size = 0;
    };
    std::vector<HeapBlock> heapFree;
    std::map<u32, HeapAllocation> heapAllocations;

    // The thread stacks are carved out of the top of the kernel RAM.
    u32 stackTop = 0;
    u32 stackUsed = 0;
    u32 stackLimit = 0;

    // The next handle the object APIs hand out.
    u32 nextHandle = 0x1000;

    // The guest's threads and the objects they wait on.
    std::vector<std::unique_ptr<HleThread>> threads;
    HleThread *currentThread = nullptr;
    std::vector<HleSemaphore> semaphores;
    std::vector<HleEventFlag> eventFlags;
    std::vector<HleMutex> mutexes;
    std::vector<HleCallback> callbacks;
    std::vector<HleFpl> fpls;

    // The calls the trace should show.
    std::map<std::string, u64> callCounts;
    std::map<std::string, u64> traceCounts;
    std::vector<std::string> unimplementedCalls;

    // The number of bytes the game has allocated.
    u64 allocatedBytes = 0;

    u32 allocateHandle() { return nextHandle++; }

    // Carves a stack out of the kernel RAM for a new thread.
    u32 allocateStack(u32 size);

    // Hands out a block of memory from the port's heap. The memory comes
    // back zeroed and aligned to the requested power of two. Returns zero
    // when the heap is exhausted.
    u32 allocateMemory(u32 size, u32 alignment = 16);

    // Gives a block back to the heap. Returns false when the address was
    // not handed out by allocateMemory.
    bool freeMemory(u32 address);

    // Puts the current thread to sleep for the given number of
    // milliseconds and hands the processor to another thread.
    void sleepCurrent(u64 ticks);

    // Puts the current thread to sleep until the next vertical blank and
    // hands the processor to another thread.
    void waitForVblank();

    // Hands the processor over to another runnable thread. Returns false
    // when no thread can run, which means the guest is stuck.
    //
    // The current thread keeps running when it did not block. Pass true
    // for `preempt` to switch away from it anyway, which is what happens
    // when a thread of a higher priority is started.
    bool scheduleNext(bool preempt = false);

    // Hands the processor to a thread with a higher priority when there is
    // one. The PSP does this when a call wakes a thread that outranks the
    // running one.
    void reschedule();

    // Takes a thread off the waiting list of the event flag it waits on.
    void removeEventFlagWaiter(HleThread &thread);

    // Takes a thread off the waiting list of any semaphore it waits on.
    void removeSemaphoreWaiter(HleThread &thread);

    // Wakes any thread blocked in sceKernelWaitThreadEnd on `threadId`.
    void wakeThreadWaiters(u32 threadId);

    // Wakes up any sleeping or waiting threads whose wakeTime has passed, without
    // switching away from the current thread. Called periodically to advance
    // virtual time when the current thread runs for a long slice.
    void wakeExpiredThreads();
};

// One PSP API implementation.
//
// The arguments arrive in the CPU's registers and the guest stack, and the
// result goes back into $v0, exactly like the PSP's own calling convention.
using HleFunction = void (*)(Cpu &cpu, HleContext &context);

struct HleEntry {
    const char *name;
    HleFunction function;
    bool implemented;
};

// The registry of PSP API implementations.
class HleRegistry {
  public:
    HleRegistry();

    // Registers an implementation under its PSP symbol name.
    void registerFunction(const char *name, HleFunction function);

    // Registers a stub: the call is reported and the function returns zero.
    void registerStub(const char *name);

    // Looks an implementation up.
    HleFunction find(const char *name) const;

    // The implementation of a symbol the port has not written yet. It
    // reports the call and hands back zero.
    static HleFunction stubFunction();

    // Looks an implementation up and falls back to the stub when the
    // symbol is not known at all.
    HleFunction findOrStub(const char *name) const;

    // True when the name has a real implementation.
    bool implemented(const char *name) const;

    size_t size() const { return functions_.size(); }
    size_t implementedCount() const;

  private:
    std::map<std::string, HleFunction> functions_;
    std::map<std::string, bool> implemented_;
};

// The host side of the PSP API, bound to one loaded module.
class HleModule : public HleHost {
  public:
    HleModule(const HleRegistry &registry, const LoadedModule &module,
              HleContext &context);

    // HleHost.
    bool call(u32 index, Cpu &cpu) override;

    // HleHost.
    bool threadReturned(Cpu &cpu) override;

    // The name of the symbol with the given import index, or an empty
    // string when the index is out of range.
    const std::string &symbolName(u32 index) const;

    // The number of imports that have an implementation.
    u32 implementedCount() const { return implemented_; }
    u32 totalCount() const { return static_cast<u32>(names_.size()); }

    // The symbols that have no implementation yet.
    std::vector<std::string> missingSymbols() const;

    // How often each symbol was called.
    const std::map<std::string, u64> &callCounts() const {
        return context_.callCounts;
    }

  private:
    const HleRegistry &registry_;
    HleContext &context_;
    std::vector<std::string> names_;
    std::vector<HleFunction> functions_;
    u32 implemented_ = 0;
};

// Registers every PSP API implementation. Split over several files so that
// each library's code stays together.
void registerKernelApis(HleRegistry &registry);
void registerIoApis(HleRegistry &registry);
void registerGraphicApis(HleRegistry &registry);
void registerAudioApis(HleRegistry &registry);
void registerMediaApis(HleRegistry &registry);
void registerUtilityApis(HleRegistry &registry);

} // namespace psp
} // namespace gameport

#endif // GAMEPORT_PSP_HLE_H
