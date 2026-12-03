// psp_cpu_test.cpp - runs the decrypted game module on the Allegrex core.
//
// The test loads the module the way the PSP firmware would, replaces the
// import stubs with the syscall traps the CPU core understands, and then
// runs the module's entry point. Every PSP API the game calls is counted,
// so the output shows which APIs the startup path needs.
//
//     cmake -S host -B work/build-host
//     cmake --build work/build-host
//     work/build-host/psp_cpu_test work/derived/ifrit.dec.elf [iso directory]

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <map>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

#include "psp/cpu.h"
#include "psp/elf.h"
#include "psp/api_common.h"
#include "psp/hle.h"
#include "psp/memory.h"
#include "psp/module.h"
#include "psp/nid.h"

namespace {

using gameport::psp::Cpu;
using gameport::psp::HleContext;
using gameport::psp::HleModule;
using gameport::psp::HlePlatform;
using gameport::psp::HleRegistry;
using gameport::psp::IoDateTime;
using gameport::psp::IoDirent;
using gameport::psp::IoStat;
using gameport::psp::LoadedModule;
using gameport::psp::Memory;
using gameport::psp::ModuleLoader;
using gameport::psp::s32;
using gameport::psp::s64;
using gameport::psp::s16;
using gameport::psp::u32;
using gameport::psp::u64;
using gameport::psp::u8;

std::vector<unsigned char> readFile(const char *path) {
    std::vector<unsigned char> data;
    std::FILE *file = std::fopen(path, "rb");
    if (file == nullptr) {
        return data;
    }
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    data.resize(static_cast<size_t>(size));
    if (size > 0) {
        const size_t read = std::fread(data.data(), 1, data.size(), file);
        (void)read;
    }
    std::fclose(file);
    return data;
}

// The host file system behind the PSP's "ms0:" device.
class HostPlatform : public HlePlatform {
  private:
    // Fills a PSP timestamp from a host time.
    static void fillTime(IoDateTime *out, time_t when) {
        struct tm parts;
        if (localtime_r(&when, &parts) == nullptr) {
            return;
        }
        out->year = static_cast<s16>(parts.tm_year + 1900);
        out->month = static_cast<s16>(parts.tm_mon + 1);
        out->day = static_cast<s16>(parts.tm_mday);
        out->hour = static_cast<s16>(parts.tm_hour);
        out->minute = static_cast<s16>(parts.tm_min);
        out->second = static_cast<s16>(parts.tm_sec);
        out->microsecond = 0;
    }

  public:
    explicit HostPlatform(std::string root) : root_(std::move(root)) {}

    void log(const std::string &text) override {
        std::printf("%s\n", text.c_str());
    }

    int open(const std::string &path, u32 flags, u32 mode) override {
        (void)mode;
        const std::string host = translate(path);
        const char *access = "rb";
        if ((flags & 0x0003) == 0x0002) {
            access = (flags & 0x0200) ? ((flags & 0x0001) ? "r+b" : "wb") : "r+b";
        } else if ((flags & 0x0003) == 0x0003) {
            access = (flags & 0x0200) ? "r+b" : "w+b";
        }
        std::FILE *file = std::fopen(host.c_str(), access);
        if (file == nullptr) {
            std::printf("file: open(\"%s\") failed\n", path.c_str());
            return -1;
        }
        if (flags & 0x0400) {
            std::fclose(file);
            file = std::fopen(host.c_str(), "wb");
            if (file == nullptr) {
                std::printf("file: open(\"%s\") truncate failed\n", path.c_str());
                return -1;
            }
        }
        std::printf("file: open(\"%s\") -> %d\n", path.c_str(),
                    static_cast<int>(handles_.size()));
        handles_.push_back(file);
        names_.push_back(path);
        readBytes_.push_back(0);
        return static_cast<int>(handles_.size()) - 1;
    }

    int close(int fd) override {
        if (fd < 0 || fd >= static_cast<int>(handles_.size())) {
            return 0x80020005;
        }
        std::fclose(handles_[fd]);
        handles_[fd] = nullptr;
        return 0;
    }

    s32 read(int fd, void *buffer, u32 size) override {
        if (fd < 0 || fd >= static_cast<int>(handles_.size()) ||
            handles_[fd] == nullptr) {
            return 0x80020005;
        }
        const s32 got = static_cast<s32>(std::fread(buffer, 1, size, handles_[fd]));
        if (fd < static_cast<int>(readBytes_.size()) && got > 0) {
            readBytes_[fd] += static_cast<u64>(got);
        }
        return got;
    }

    s32 write(int fd, const void *buffer, u32 size) override {
        if (fd < 0 || fd >= static_cast<int>(handles_.size()) ||
            handles_[fd] == nullptr) {
            return 0x80020005;
        }
        return static_cast<s32>(std::fwrite(buffer, 1, size, handles_[fd]));
    }

    s32 seek(int fd, s64 offset, u32 whence) override {
        if (fd < 0 || fd >= static_cast<int>(handles_.size()) ||
            handles_[fd] == nullptr) {
            return 0x80020005;
        }
        const int origin = whence == 1 ? SEEK_CUR : (whence == 2 ? SEEK_END : SEEK_SET);
        std::fseek(handles_[fd], static_cast<long>(offset), origin);
        return static_cast<s32>(std::ftell(handles_[fd]));
    }

    bool fileInfo(int fd, u32 *startSector, u64 *size) override {
        if (fd < 0 || fd >= static_cast<int>(handles_.size()) ||
            handles_[fd] == nullptr) {
            return false;
        }
        // The host has no disc image, so every file starts at sector zero.
        // The game only uses the sector to turn the offsets it reads from
        // the sound packages into offsets inside the file, which works out
        // the same way as long as the sector is the same for the file and
        // for the offsets.
        *startSector = 0;
        struct stat info;
        if (::fstat(fileno(handles_[fd]), &info) != 0) {
            return false;
        }
        *size = static_cast<u64>(info.st_size);
        return true;
    }

    int stat(const std::string &path, IoStat *out) override {        struct stat info;
        if (::stat(translate(path).c_str(), &info) != 0) {
            static int reported = 0;
            if (reported < 8) {
                ++reported;
                std::printf("file: stat(\"%s\") failed\n", path.c_str());
            }
            return 0x80020001;
        }
        // The PSP reports the kind of the entry and its attributes, not
        // the permissions of the host's file system.
        const bool directory = S_ISDIR(info.st_mode);
        out->mode = directory ? 0x1000u : 0x2000u;
        out->attr = directory ? 0x10u : 0x20u;
        out->size = static_cast<u64>(info.st_size);
        fillTime(&out->cTime, info.st_ctime);
        fillTime(&out->aTime, info.st_atime);
        fillTime(&out->mTime, info.st_mtime);
        static int reported = 0;
        if (reported < 8) {
            ++reported;
            std::printf("file: stat(\"%s\") -> %llu bytes\n", path.c_str(),
                        static_cast<unsigned long long>(out->size));
        }
        return 0;
    }

    int mkdir(const std::string &path) override {
        return ::mkdir(translate(path).c_str(), 0777) == 0 ? 0 : 0x80020001;
    }

    int rmdir(const std::string &path) override {
        return ::rmdir(translate(path).c_str()) == 0 ? 0 : 0x80020001;
    }

    int remove(const std::string &path) override {
        return ::remove(translate(path).c_str()) == 0 ? 0 : 0x80020001;
    }

    int rename(const std::string &from, const std::string &to) override {
        return ::rename(translate(from).c_str(), translate(to).c_str()) == 0
                   ? 0
                   : 0x80020001;
    }

    int dopen(const std::string &path) override {
        const std::string host = translate(path);
        DIR *directory = opendir(host.c_str());
        if (directory == nullptr) {
            std::printf("file: dopen(\"%s\") failed (%s)\n", path.c_str(),
                        host.c_str());
            return -1;
        }
        std::printf("file: dopen(\"%s\") -> ok (%s)\n", path.c_str(),
                    host.c_str());
        directories_.push_back(directory);
        return static_cast<int>(directories_.size()) - 1;
    }

    int dread(int fd, IoDirent *entry) override {
        if (fd < 0 || fd >= static_cast<int>(directories_.size())) {
            return 0x80020005;
        }
        struct dirent *item = readdir(directories_[fd]);
        if (item == nullptr) {
            return 0x80020003;
        }
        std::memset(entry, 0, sizeof(*entry));
        std::strncpy(entry->name, item->d_name, sizeof(entry->name) - 1);
        std::printf("file: dread -> \"%s\"\n", entry->name);
        return 0;
    }

    int dclose(int fd) override {
        if (fd < 0 || fd >= static_cast<int>(directories_.size())) {
            return 0x80020005;
        }
        closedir(directories_[fd]);
        directories_[fd] = nullptr;
        return 0;
    }

    s64 time() override {
        return static_cast<s64>(
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch())
                .count());
    }

    u32 ticks() override {
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        return static_cast<u32>(
            std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
    }

    // Reports how much of every file the guest has read, which is how the
    // streaming of the game's data files is followed.
    void reportFiles() const {
        for (size_t fd = 0; fd < handles_.size(); ++fd) {
            const char *name =
                fd < names_.size() ? names_[fd].c_str() : "<unnamed>";
            const unsigned long long read =
                fd < readBytes_.size()
                    ? static_cast<unsigned long long>(readBytes_[fd])
                    : 0ull;
            long position = -1;
            long size = -1;
            if (handles_[fd] != nullptr) {
                position = std::ftell(handles_[fd]);
                struct stat info;
                if (::fstat(fileno(handles_[fd]), &info) == 0) {
                    size = static_cast<long>(info.st_size);
                }
            }
            std::printf("file %zu  %-56s read %llu  position %ld  size %ld\n",
                        fd, name, read, position, size);
        }
    }

  private:
    // Turns a PSP path into a host path.
    std::string translate(const std::string &path) const {
        std::string result = path;
        // The port mounts the disc image as the root, so the disc devices
        // and the memory stick all point at the same tree.
        static const char *const kPrefixes[] = {
            "ms0:/", "disc0:/", "umd:/", "umd1:/",
        };
        for (const char *prefix : kPrefixes) {
            const size_t length = std::strlen(prefix);
            if (result.compare(0, length, prefix) == 0) {
                result = result.substr(length);
                break;
            }
        }
        if (!result.empty() && result[0] == '/') {
            result = result.substr(1);
        }
        return root_ + "/" + result;
    }

    std::string root_;
    std::vector<std::FILE *> handles_;
    std::vector<std::string> names_;
    std::vector<u64> readBytes_;
    std::vector<DIR *> directories_;
};

} // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <module.elf> [iso directory] "
                             "[instruction budget]\n",
                     argv[0]);
        return 2;
    }

    const std::vector<unsigned char> image = readFile(argv[1]);
    if (image.empty()) {
        std::fprintf(stderr, "%s is empty or missing\n", argv[1]);
        return 2;
    }

    const std::string root = argc >= 3 ? argv[2] : "work/iso";
    const u64 budget =
        argc >= 4 ? std::strtoull(argv[3], nullptr, 10) : 20000000ull;

    Memory memory;
    LoadedModule module;
    std::string error;
    if (!ModuleLoader().load(memory, image.data(), image.size(), 0, &module,
                             &error)) {
        std::fprintf(stderr, "load failed: %s\n", error.c_str());
        return 1;
    }

    const u32 patched = gameport::psp::patchImportStubs(memory, module);
    std::printf("module %s at 0x%08X, entry 0x%08X\n", module.info.name.c_str(),
                module.baseAddress, module.entryPoint);
    std::printf("import stubs patched: %u of %u\n", patched,
                module.totalImportedSymbols());
    // GAMEPORT_DUMP_IMPORTS lists every import with the index the syscall
    // trap carries, so that a trap seen in a trace can be named.
    if (std::getenv("GAMEPORT_DUMP_IMPORTS") != nullptr) {
        for (u32 index = 0; index < module.importStubs.size(); ++index) {
            std::printf("import %3u  0x%08X  %08X  %s\n", index,
                        module.importStubs[index], module.importNids[index],
                        gameport::psp::nidName(module.importNids[index]));
        }
    }
    std::printf("\n");

    // Setting GAMEPORT_DUMP_IMAGE to a file name writes the loaded user
    // RAM out, so that it can be compared with the module file.
    if (const char *path = std::getenv("GAMEPORT_DUMP_IMAGE")) {
        std::string name = std::string(path) + ".load";
        std::FILE *out = std::fopen(name.c_str(), "wb");
        const u8 *bytes = memory.hostPointer(Memory::kUserBase);
        if (out != nullptr && bytes != nullptr) {
            std::fwrite(bytes, 1, Memory::kUserSize, out);
        }
        if (out != nullptr) {
            std::fclose(out);
        }
        std::printf("loaded user RAM written to %s\n", name.c_str());
    }

    HostPlatform platform(root);
    HleContext context;
    context.memory = &memory;
    context.platform = &platform;
    gameport::psp::GeContext ge(memory);
    context.ge = &ge;
    // GAMEPORT_NO_RASTER skips the pixel work of the rasteriser, so that a
    // long run can reach a late frame in a reasonable time.
    if (std::getenv("GAMEPORT_NO_RASTER") != nullptr) {
        ge.setRasterisationEnabled(false);
    }
    // The heap and the stacks live in the kernel's RAM, above the scratch
    // pad.
    context.heapBase = 0x08D00000;
    context.heapSize = 0x01300000;
    context.stackTop = 0x00800000;
    context.stackLimit = 0x00400000;
    context.traceCalls = true;
    // GAMEPORT_TRACE_EVF writes only the event flag operations to the log,
    // which is how a thread left waiting on a flag is traced back to
    // whoever was meant to set it.
    if (std::getenv("GAMEPORT_TRACE_EVF") != nullptr) {
        context.traceEvents = true;
    }
    // GAMEPORT_TRACE_CALLS sets how many calls of each symbol are
    // written to the log.
    if (const char *limit = std::getenv("GAMEPORT_TRACE_CALLS")) {
        context.traceCallLimit = std::strtoull(limit, nullptr, 10);
    }

    HleRegistry registry;
    HleModule hle(registry, module, context);

    Cpu cpu(memory);
    context.cpu = &cpu;
    cpu.setHleHost(&hle);

    // Keep the last few instructions around so that a crash can be
    // traced back to the code that caused it.
    constexpr size_t kHistory = 256;
    std::vector<std::pair<u32, u32>> history;
    history.reserve(kHistory);

    // Setting GAMEPORT_TRACE to a file name writes the whole instruction
    // trace there.
    std::FILE *traceFile = nullptr;
    if (const char *path = std::getenv("GAMEPORT_TRACE")) {
        traceFile = std::fopen(path, "w");
    }

    cpu.setTraceCallback([&history, traceFile](u32 pc, u32 instruction) {
        if (history.size() == kHistory) {
            history.erase(history.begin());
        }
        history.push_back({pc, instruction});
        if (traceFile != nullptr) {
            std::fprintf(traceFile, "%08X %08X\n", pc, instruction);
        }
    });

    // GAMEPORT_PC_HIT="0x08C0D97C:20" prints the registers every time the
    // guest reaches one address (a comma separated list is accepted), which
    // shows where a pointer that is later used came from.
    struct PcHit {
        u32 address;
        int limit;
        int seen;
    };
    std::vector<PcHit> pcHits;
    if (const char *spec = std::getenv("GAMEPORT_PC_HIT")) {
        std::string text(spec);
        size_t start = 0;
        while (start < text.size()) {
            const size_t comma = text.find(',', start);
            const std::string item = text.substr(
                start, comma == std::string::npos ? std::string::npos
                                                  : comma - start);
            unsigned long address = 0;
            int limit = 4;
            std::sscanf(item.c_str(), "%lx:%d", &address, &limit);
            if (address != 0) {
                pcHits.push_back({static_cast<u32>(address), limit, 0});
            }
            if (comma == std::string::npos) {
                break;
            }
            start = comma + 1;
        }
    }
    if (!pcHits.empty()) {
        cpu.setTraceCallback([&history, traceFile, &pcHits,
                              &cpu](u32 pc, u32 instruction) {
            if (history.size() == kHistory) {
                history.erase(history.begin());
            }
            history.push_back({pc, instruction});
            if (traceFile != nullptr) {
                std::fprintf(traceFile, "%08X %08X\n", pc, instruction);
            }
            for (PcHit &hit : pcHits) {
                if (hit.address != pc || hit.seen >= hit.limit) {
                    continue;
                }
                ++hit.seen;
                std::printf(
                    "hit: 0x%08X #%d sp=0x%08X ra=0x%08X a0=0x%08X "
                    "a1=0x%08X a2=0x%08X a3=0x%08X s0=0x%08X s1=0x%08X "
                    "s2=0x%08X s3=0x%08X v0=0x%08X\n",
                    pc, hit.seen,
                    cpu.reg(gameport::psp::kRegSp),
                    cpu.reg(gameport::psp::kRegRa),
                    cpu.reg(gameport::psp::kRegA0),
                    cpu.reg(gameport::psp::kRegA1),
                    cpu.reg(gameport::psp::kRegA2),
                    cpu.reg(gameport::psp::kRegA3),
                    cpu.reg(gameport::psp::kRegS0),
                    cpu.reg(gameport::psp::kRegS1),
                    cpu.reg(gameport::psp::kRegS2),
                    cpu.reg(gameport::psp::kRegS3),
                    cpu.reg(gameport::psp::kRegV0));
                const std::vector<u32> &calls = cpu.callStack();
                const size_t first = calls.size() > 8 ? calls.size() - 8 : 0;
                for (size_t index = first; index < calls.size(); ++index) {
                    std::printf("hit:   from 0x%08X\n", calls[index]);
                }
            }
        });
    }

    // GAMEPORT_WATCHDOG makes the test report where the guest is when it
    // has not moved for a while, which shows a call that never returns.
    if (std::getenv("GAMEPORT_WATCHDOG") != nullptr) {
        static std::vector<std::pair<u32, u32>> *watchedHistory = &history;
        static gameport::psp::Cpu *watchedCpu = &cpu;
        static HleContext *watchedContext = &context;
        struct sigaction action = {};
        action.sa_handler = [](int) {
            char buffer[256];
            const int length =
                std::snprintf(buffer, sizeof(buffer),
                              "\nwatchdog: pc=0x%08X api=%s\n",
                              watchedCpu->pc(),
                              watchedContext->currentApi != nullptr
                                  ? watchedContext->currentApi
                                  : "(none)");
            ssize_t ignored = write(STDERR_FILENO, buffer, length);
            (void)ignored;
            const std::vector<std::pair<u32, u32>> &recent = *watchedHistory;
            const size_t shown = recent.size() < 16 ? recent.size() : 16;
            for (size_t i = recent.size() - shown; i < recent.size(); ++i) {
                const int line = std::snprintf(buffer, sizeof(buffer),
                                               "watchdog:   %08X %08X\n",
                                               recent[i].first, recent[i].second);
                ignored = write(STDERR_FILENO, buffer, line);
                (void)ignored;
            }
            _exit(3);
        };
        sigemptyset(&action.sa_mask);
        sigaction(SIGALRM, &action, nullptr);
        alarm(10);
    }

    // The module's entry point runs on the main thread.
    auto mainThread = std::make_unique<gameport::psp::HleThread>();
    mainThread->id = 1;
    mainThread->entry = module.entryPoint;
    mainThread->priority = 0x20;
    mainThread->stackTop = context.allocateStack(0x40000);
    mainThread->state = gameport::psp::HleThread::kRunnable;
    context.currentThread = mainThread.get();
    context.threads.push_back(std::move(mainThread));

    // Setting GAMEPORT_WATCH to "start:end" makes the test report every
    // write the guest makes into that range of memory.
    u32 watchStart = 0;
    u32 watchEnd = 0;
    bool watchRange = false;
    // GAMEPORT_WATCH_WRITE_VALUE reports every write of one 32-bit value,
    // which is how a bogus pointer is traced back to the code that stored it.
    u32 watchWriteValue = 0;
    bool watchWrite = false;
    if (const char *range = std::getenv("GAMEPORT_WATCH")) {
        unsigned long begin = 0;
        unsigned long end = 0;
        if (std::sscanf(range, "%lx:%lx", &begin, &end) == 2) {
            watchStart = static_cast<u32>(begin);
            watchEnd = static_cast<u32>(end);
            watchRange = true;
        }
    }
    if (const char *watched = std::getenv("GAMEPORT_WATCH_WRITE_VALUE")) {
        watchWriteValue = static_cast<u32>(std::strtoul(watched, nullptr, 0));
        watchWrite = true;
    }
    if (watchRange || watchWrite) {
        memory.setWriteObserver([&watchStart, watchEnd, watchRange, watchWrite,
                                 watchWriteValue, &cpu,
                                 &context](u32 address, u32 value,
                                           u32 size) {
            if (watchRange && address >= watchStart && address < watchEnd) {
                std::printf(
                    "watch: 0x%08X <- 0x%08X (%u bytes) from 0x%08X "
                    "sp=0x%08X ra=0x%08X a0=0x%08X\n",
                    address, value, size, cpu.pc() - 4,
                    cpu.reg(gameport::psp::kRegSp),
                    cpu.reg(gameport::psp::kRegRa),
                    cpu.reg(gameport::psp::kRegA0));
                // The first few writes also show the chain of calls that
                // made them, so that the code that placed an object in
                // the wrong part of the address space can be found.
                static int traced = 0;
                if (traced < 40) {
                    ++traced;
                    const std::vector<u32> &calls = cpu.callStack();
                    const size_t first = calls.size() > 10 ? calls.size() - 10 : 0;
                    for (size_t index = first; index < calls.size(); ++index) {
                        std::printf("watch:   called from 0x%08X\n", calls[index]);
                    }
                }
            }
            if (watchWrite && value == watchWriteValue) {
                std::printf(
                    "watch: 0x%08X <- 0x%08X (%u bytes) from 0x%08X\n",
                    address, value, size, cpu.pc() - 4);
            }
        });
    }

    // GAMEPORT_WATCH_VALUE watches for a 32-bit value appearing in one of
    // the guest's registers, which is how a bogus pointer is traced back
    // to the instruction that made it.
    if (const char *watched = std::getenv("GAMEPORT_WATCH_VALUE")) {
        cpu.setValueWatch(static_cast<u32>(std::strtoul(watched, nullptr, 0)));
    }

    cpu.reset(module.entryPoint);
    cpu.setReg(gameport::psp::kRegSp, context.currentThread->stackTop);
    if (std::getenv("GAMEPORT_PC_SAMPLES") != nullptr) {
        cpu.setPcSampling(true);
    }

    // GAMEPORT_PROGRESS makes the test report where the guest is every
    // few million instructions, which shows where a run gets stuck.
    const u64 progressStep =
        std::getenv("GAMEPORT_PROGRESS") != nullptr ? 1000000 : 0;

    u64 executed = 0;
    const auto started = std::chrono::steady_clock::now();
    while (executed < budget) {
        const u64 chunk =
            progressStep != 0 && budget - executed > progressStep
                ? progressStep
                : budget - executed;
        const u64 done = cpu.run(chunk);
        executed += done;
        if (progressStep != 0) {
            const auto now = std::chrono::steady_clock::now();
            const double seconds =
                std::chrono::duration<double>(now - started).count();
            std::printf("progress: %llu instructions, pc=0x%08X, clock=%llu, "
                        "api=%llu, switches=%llu, %.1fs\n",
                        static_cast<unsigned long long>(executed), cpu.pc(),
                        static_cast<unsigned long long>(context.clock),
                        static_cast<unsigned long long>(cpu.syscallCount()),
                        static_cast<unsigned long long>(context.scheduleCount),
                        seconds);
            std::fflush(stdout);
        }
        if (done < chunk) {
            break;
        }
    }

    // The same dump again, so that the writes the guest made can be seen.
    if (const char *path = std::getenv("GAMEPORT_DUMP_IMAGE")) {
        std::FILE *out = std::fopen(path, "wb");
        const u8 *bytes = memory.hostPointer(Memory::kUserBase);
        if (out != nullptr && bytes != nullptr) {
            std::fwrite(bytes, 1, Memory::kUserSize, out);
        }
        if (out != nullptr) {
            std::fclose(out);
        }
        std::printf("user RAM after the run written to %s\n", path);
    }

    // GAMEPORT_DUMP_REGION writes any region of the guest's memory out, so
    // that the display lists the game builds in the scratch pad can be
    // looked at. The value is "address:size:file name". Several regions can
    // be given at once, separated by commas.
    if (const char *regions = std::getenv("GAMEPORT_DUMP_REGION")) {
        std::string rest = regions;
        while (!rest.empty()) {
            const size_t comma = rest.find(',');
            std::string one = rest.substr(0, comma);
            if (comma == std::string::npos) {
                rest.clear();
            } else {
                rest = rest.substr(comma + 1);
            }
            unsigned long address = 0;
            unsigned long size = 0;
            char name[512] = {};
            if (std::sscanf(one.c_str(), "%lx:%lx:%511s", &address, &size, name) != 3) {
                continue;
            }
            std::FILE *out = std::fopen(name, "wb");
            const u8 *bytes = memory.hostPointer(static_cast<u32>(address));
            if (out != nullptr && bytes != nullptr) {
                std::fwrite(bytes, 1, size, out);
            }
            if (out != nullptr) {
                std::fclose(out);
            }
            std::printf("region 0x%08X (%lu bytes) written to %s\n",
                        static_cast<u32>(address), size, name);
        }
    }

    // GAMEPORT_DUMP_FRAMEBUFFER writes the framebuffer the game drew into
    // out as a PPM file, so that the geometry engine's work can be looked
    // at.
    if (const char *path = std::getenv("GAMEPORT_DUMP_FRAMEBUFFER")) {
        // The addresses say which buffer the picture was drawn into, and
        // whether the game ever told the display where to look.
        std::printf("display framebuffer 0x%08X stride %u format %u\n",
                    ge.displayFramebuffer(), ge.displayFramebufferStride(),
                    ge.displayFramebufferFormat());
        std::printf("render framebuffer 0x%08X stride %u format %u\n",
                    ge.renderFramebuffer(), ge.renderFramebufferStride(),
                    ge.renderFramebufferFormat());
        const u32 width = ge.displayWidth();
        const u32 height = ge.displayHeight();
        std::vector<u8> pixels;
        ge.readDisplayFramebuffer(&pixels);
        std::FILE *out = std::fopen(path, "wb");
        if (out != nullptr) {
            std::fprintf(out, "P6\n%u %u\n255\n", width, height);
            for (u32 y = 0; y < height && y * width * 4 + width * 4 <= pixels.size();
                 ++y) {
                for (u32 x = 0; x < width; ++x) {
                    const u8 *pixel = pixels.data() + (y * width + x) * 4;
                    std::fwrite(pixel, 1, 3, out);
                }
            }
            std::fclose(out);
        }
        std::printf("framebuffer %ux%u written to %s\n", width, height, path);
        std::printf("geometry engine: %llu commands, %llu draws, %llu unknown\n",
                    static_cast<unsigned long long>(ge.commandCount()),
                    static_cast<unsigned long long>(ge.drawCount()),
                    static_cast<unsigned long long>(ge.unknownCount()));
        std::printf("geometry engine: %llu pixels written, %llu triangles culled\n",
                    static_cast<unsigned long long>(ge.pixelCount()),
                    static_cast<unsigned long long>(ge.culledCount()));
        std::printf("geometry engine: %llu bright pixels\n",
                    static_cast<unsigned long long>(ge.brightPixelCount()));
    }

    // GAMEPORT_DUMP_FILES reports how much of every open file the guest
    // has read, which shows whether the streaming has started.
    if (std::getenv("GAMEPORT_DUMP_FILES") != nullptr) {
        platform.reportFiles();
    }

    // GAMEPORT_DUMP_VRAM writes the whole 2 MiB of video memory out, so
    // that the picture can be found even when the display points at a
    // buffer the port has not learned about yet.
    if (const char *path = std::getenv("GAMEPORT_DUMP_VRAM")) {
        const u8 *bytes = memory.hostPointer(0x04000000);
        std::FILE *out = std::fopen(path, "wb");
        if (out != nullptr && bytes != nullptr) {
            std::fwrite(bytes, 1, 0x200000, out);
        }
        if (out != nullptr) {
            std::fclose(out);
            std::printf("video memory written to %s\n", path);
        }
    }

    if (std::getenv("GAMEPORT_THREADS") != nullptr) {
        // Where every thread is and what it waits on, which is how a guest
        // that has stopped making progress is diagnosed: a thread that
        // waits for a flag no one will ever set never runs again.
        std::printf("threads:\n");
        for (const auto &thread : context.threads) {
            static const char *const kStates[] = {"created", "runnable",
                                                  "sleeping", "waiting",
                                                  "terminated"};
            const char *state = thread->state < 5 ? kStates[thread->state] : "?";
            std::printf("  id %-3u prio %-2u %-10s pc=0x%08X", thread->id,
                        thread->priority, state,
                        thread->hasState ? thread->cpuState.pc : 0);
            if (thread->state == gameport::psp::HleThread::kSleeping) {
                std::printf(" wake=%llu",
                            static_cast<unsigned long long>(thread->wakeTime));
            }
            if (thread->waitingOnEventFlag) {
                std::printf(" on-event-flag");
            }
            if (thread->name != 0 && context.memory != nullptr) {
                std::printf(" \"%s\"",
                            gameport::psp::readPspString(*context.memory,
                                                         thread->name, 32)
                                .c_str());
            }
            std::printf("\n");
            if (thread->hasState && thread->state != gameport::psp::HleThread::kTerminated) {
                // The return address chain, so that a thread parked in a
                // wait helper can be traced back to the engine code that
                // asked for the wait.
                const u32 ra = thread->cpuState.gpr[31];
                const u32 sp = thread->cpuState.gpr[29];
                std::printf("      ra=0x%08X sp=0x%08X", ra, sp);
                if (context.memory != nullptr) {
                    u32 shown = 0;
                    for (u32 offset = 0; offset < 0x200 && shown < 8; offset += 4) {
                        const u32 value = context.memory->read32(sp + offset);
                        if (value >= 0x08804000u && value < 0x08E34000u) {
                            std::printf(" [sp+0x%X]=0x%08X", offset, value);
                            ++shown;
                        }
                    }
                }
                std::printf("\n");
            }
        }
        std::printf("event flags:\n");
        for (const auto &flag : context.eventFlags) {
            std::printf("  id 0x%08X bits 0x%08X waiters %zu\n", flag.id,
                        flag.bits, flag.waiting.size());
            for (const auto &wait : flag.waiting) {
                std::printf("    thread %u bits 0x%08X mode %u\n",
                            wait.thread != nullptr ? wait.thread->id : 0,
                            wait.bits, wait.mode);
            }
        }
        std::printf("semaphores:\n");
        for (const auto &semaphore : context.semaphores) {
            std::printf("  id 0x%08X count %d waiters %zu\n", semaphore.id,
                        semaphore.count, semaphore.waiting.size());
        }
    }

    if (!cpu.valueWatchHits().empty()) {
        std::printf("the watched value appeared in a register:\n");
        for (const gameport::psp::ValueWatchHit &hit : cpu.valueWatchHits()) {
            std::printf("  pc=0x%08X insn=%08X\n", hit.pc, hit.instruction);
            for (u32 i = 0; i < 32; ++i) {
                std::printf("    r%-2u = 0x%08X\n", i, hit.registers[i]);
            }
        }
    }

    if (const char *sampleSetting = std::getenv("GAMEPORT_PC_SAMPLES")) {
        // The places the guest spent the most time, with the number of
        // samples each of them collected.
        std::vector<std::pair<u64, u32>> samples;
        samples.reserve(cpu.pcSamples().size());
        for (const auto &entry : cpu.pcSamples()) {
            samples.push_back({entry.second, entry.first});
        }
        std::sort(samples.begin(), samples.end(),
                  [](const std::pair<u64, u32> &a, const std::pair<u64, u32> &b) {
                      return a.first > b.first;
                  });
        if (sampleSetting[0] == '/') {
            // The name of a file to write the whole table to.
            std::FILE *out = std::fopen(sampleSetting, "w");
            if (out != nullptr) {
                for (const auto &entry : samples) {
                    std::fprintf(out, "0x%08X %llu\n", entry.second,
                                 static_cast<unsigned long long>(entry.first));
                }
                std::fclose(out);
            }
            std::printf("%zu program counter samples written to %s\n",
                        samples.size(), sampleSetting);
        } else {
            const size_t wanted = std::strtoul(sampleSetting, nullptr, 0);
            std::printf("the places the guest spent the most time:\n");
            for (size_t i = 0; i < samples.size() && i < wanted; ++i) {
                std::printf("  0x%08X  %llu samples\n", samples[i].second,
                            static_cast<unsigned long long>(samples[i].first));
            }
        }
    }

    std::printf("instructions executed : %" PRIu64 "\n", executed);
    std::printf("PSP API calls         : %" PRIu64 "\n", cpu.syscallCount());
    std::printf("memory faults         : %" PRIu64 "\n", memory.faultCount());
    if (!cpu.faultSites().empty()) {
        std::printf("the first places that touched unmapped memory:\n");
        for (const gameport::psp::FaultSite &site : cpu.faultSites()) {
            std::printf("  pc=0x%08X insn=%08X addr=0x%08X %s r%u=0x%08X\n",
                        site.pc, site.instruction, site.address,
                        site.write ? "write" : "read", site.baseRegister,
                        site.baseValue);
            if (!site.callStack.empty()) {
                // Only the innermost few frames are interesting; the outer
                // ones are the same for every site.
                std::printf("      called from:");
                const size_t shown = site.callStack.size() < 6
                                         ? site.callStack.size()
                                         : 6;
                for (size_t i = site.callStack.size() - shown;
                     i < site.callStack.size(); ++i) {
                    std::printf(" 0x%08X", site.callStack[i]);
                }
                std::printf("\n");
            }
            if (!site.recent.empty()) {
                std::printf("      just before:");
                for (const auto &entry : site.recent) {
                    std::printf(" %08X:%08X", entry.first, entry.second);
                }
                std::printf("\n");
            }
        }
    }
    if (!memory.faultAddresses().empty()) {
        std::printf("the first unmapped addresses:");
        for (u32 address : memory.faultAddresses()) {
            std::printf(" 0x%08X", address);
        }
        std::printf("\n");
    }
    std::printf("unhandled instructions: %" PRIu64 "\n",
                cpu.unhandledInstructionCount());
    if (cpu.halted()) {
        std::printf("halted at 0x%08X: %s\n", cpu.haltAddress(),
                    cpu.haltReason().c_str());
        std::printf("\nmemory around the stop:\n");
        u32 window = cpu.haltAddress();
        for (auto it = history.rbegin(); it != history.rend(); ++it) {
            if (memory.mapped(it->first)) {
                window = it->first;
                break;
            }
        }
        for (u32 line = 0; line < 4; ++line) {
            const u32 address = (window & ~3u) - 32 + line * 16;
            std::printf("  0x%08X:", address);
            for (u32 i = 0; i < 16; ++i) {
                std::printf(" %02X", memory.read8(address + i));
            }
            std::printf("\n");
        }
        std::printf("\nthe last instructions before the stop:\n");
        for (const auto &entry : history) {
            std::printf("  0x%08X: %08X\n", entry.first, entry.second);
        }
        std::printf("\nthe call stack:\n");
        const std::vector<u32> &stack = cpu.callStack();
        for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
            std::printf("  0x%08X\n", *it);
        }
        std::printf("\nthe registers:\n");
        static const char *kRegisterNames[32] = {
            "zero", "at",   "v0",   "v1",   "a0",   "a1",   "a2",   "a3",
            "t0",   "t1",   "t2",   "t3",   "t4",   "t5",   "t6",   "t7",
            "s0",   "s1",   "s2",   "s3",   "s4",   "s5",   "s6",   "s7",
            "t8",   "t9",   "k0",   "k1",   "gp",   "sp",   "fp",   "ra",
        };
        for (u32 index = 0; index < 32; ++index) {
            std::printf("  %-4s 0x%08X\n", kRegisterNames[index],
                        cpu.reg(index));
        }
    } else {
        std::printf("stopped at 0x%08X after the instruction budget\n",
                    cpu.pc());
        std::printf("\nthe call stack:\n");
        for (u32 address : cpu.callStack()) {
            std::printf("  0x%08X\n", address);
        }
        std::printf("\nthe last instructions before the stop:\n");
        for (const auto &entry : history) {
            std::printf("  0x%08X: %08X\n", entry.first, entry.second);
        }
        std::printf("\nthe registers:\n");
        static const char *kRegisterNames[32] = {
            "zero", "at",   "v0",   "v1",   "a0",   "a1",   "a2",   "a3",
            "t0",   "t1",   "t2",   "t3",   "t4",   "t5",   "t6",   "t7",
            "s0",   "s1",   "s2",   "s3",   "s4",   "s5",   "s6",   "s7",
            "t8",   "t9",   "k0",   "k1",   "gp",   "sp",   "fp",   "ra",
        };
        for (u32 index = 0; index < 32; ++index) {
            std::printf("  %-4s 0x%08X\n", kRegisterNames[index],
                        cpu.reg(index));
        }
    }
    std::printf("\n");

    std::printf("PSP APIs the game called:\n");
    for (const auto &entry : context.callCounts) {
        std::printf("  %6" PRIu64 "  %s%s\n", entry.second, entry.first.c_str(),
                    registry.implemented(entry.first.c_str()) ? "" : "  (stub)");
    }

    std::printf("\nthe guest threads:\n");
    for (const std::unique_ptr<gameport::psp::HleThread> &thread :
         context.threads) {
        static const char *kStates[] = {"created", "runnable", "sleeping",
                                        "waiting", "terminated"};
        std::printf("  id=0x%X entry=0x%08X priority=%u state=%s pc=0x%08X%s\n",
                    thread->id, thread->entry, thread->priority,
                    kStates[static_cast<int>(thread->state)],
                    thread->cpuState.pc,
                    thread.get() == context.currentThread ? " (current)" : "");
    }

    if (!context.unimplementedCalls.empty()) {
        std::printf("\nAPIs that still need an implementation:\n");
        for (const std::string &name : context.unimplementedCalls) {
            std::printf("  %s\n", name.c_str());
        }
    }

    {
        const std::vector<std::string> missing = hle.missingSymbols();
        std::printf("\nimported symbols without an implementation: %zu of %u\n",
                    missing.size(), hle.totalCount());
        for (const std::string &name : missing) {
            std::printf("  %s\n", name.c_str());
        }
    }

    std::printf("\ninstructions by primary opcode:\n");
    static const char *kOpcodeNames[80] = {
        "special", "regimm", "j", "jal", "beq", "bne", "blez", "bgtz",
        "addi", "addiu", "slti", "sltiu", "andi", "ori", "xori", "lui",
        "cop0", "cop1", "cop2", "cop3", "beql", "bnel", "blezl", "bgtzl",
        "0x18", "0x19", "0x1a", "0x1b", "0x1c", "0x1d", "0x1e", "0x1f",
        "lb", "lh", "lwl", "lw", "lbu", "lhu", "lwr", "0x27",
        "sb", "sh", "swl", "sw", "0x2c", "0x2d", "swr", "cache",
        "ll", "lwc1", "lvlq", "lwc2", "lvl", "lwc3", "lvq", "lwc4",
        "0x28", "svb", "svh", "swlq", "swl2", "swl", "swl3", "svq",
        "0x30", "swc1", "0x32", "0x33", "0x34", "0x35", "0x36", "0x37",
        "0x38", "swc2", "0x3a", "0x3b", "0x3c", "0x3d", "0x3e", "0x3f",
    };
    for (u32 opcode = 0; opcode < 64; ++opcode) {
        const u64 count = cpu.opcodeCounts()[opcode];
        if (count == 0) {
            continue;
        }
        std::printf("  %-8s %10" PRIu64 "\n", kOpcodeNames[opcode], count);
    }

    std::printf("\n%s\n", cpu.halted() ? "the run stopped early"
                                       : "the run used up its budget");
    if (traceFile != nullptr) {
        std::fclose(traceFile);
    }
    return 0;
}
