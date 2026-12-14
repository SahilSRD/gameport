// game_runtime.cpp - the guest, running inside the app.

#include "game_runtime.h"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <utility>
#include <vector>

#ifdef __ANDROID__
#include <android/log.h>
#define GAMEPORT_LOG(...) __android_log_print(ANDROID_LOG_INFO, kLogTag, __VA_ARGS__)
#else
#define GAMEPORT_LOG(...)                    \
    do {                                     \
        std::fprintf(stderr, __VA_ARGS__);   \
        std::fprintf(stderr, "\n");          \
    } while (0)
#endif

namespace gameport {
namespace core {

namespace {

constexpr const char *kLogTag = "gameport-runtime";

using psp::u32;
using psp::u64;
using psp::u8;

} // namespace

GameRuntime::GameRuntime() : ge_(memory_), cpu_(memory_) {}

GameRuntime::~GameRuntime() = default;

bool GameRuntime::initialize(psp::HlePlatform *platform, const std::vector<uint8_t> &moduleImage) {
    if (platform == nullptr) {
        error_ = "no file system";
        return false;
    }
    if (moduleImage.empty()) {
        error_ = "the game executable is missing";
        GAMEPORT_LOG("%s", error_.c_str());
        return false;
    }

    std::string error;
    if (!psp::ModuleLoader().load(memory_, moduleImage.data(), moduleImage.size(), 0,
                                   &module_, &error)) {
        error_ = "the game executable could not be loaded: " + error;
        GAMEPORT_LOG("%s", error_.c_str());
        return false;
    }

    const u32 patched = psp::patchImportStubs(memory_, module_);
    GAMEPORT_LOG("module %s at 0x%08X, entry 0x%08X, %u imports patched",
                 module_.info.name.c_str(), module_.baseAddress, module_.entryPoint,
                 patched);

    // The host side of the PSP API.
    context_.memory = &memory_;
    context_.platform = platform;
    context_.ge = &ge_;
    // The heap is the free part of the user partition, above the game's
    // own module, and the thread stacks are carved out of the kernel RAM.
    // The engine measures the largest block it can get here, so the heap
    // has to be as large as the free user memory on a real PSP.
    context_.heapBase = 0x08D00000;
    context_.heapSize = 0x01300000;
    context_.stackTop = 0x00800000;
    context_.stackLimit = 0x00400000;

    hle_.reset(new psp::HleModule(registry_, module_, context_));
    cpu_.setHleHost(hle_.get());
    context_.cpu = &cpu_;

    // The module's entry point runs on the main thread.
    auto mainThread = std::make_unique<psp::HleThread>();
    mainThread->id = 1;
    mainThread->entry = module_.entryPoint;
    mainThread->priority = 0x20;
    mainThread->stackTop = context_.allocateStack(0x40000);
    mainThread->state = psp::HleThread::kRunnable;
    context_.currentThread = mainThread.get();
    context_.threads.push_back(std::move(mainThread));

    cpu_.reset(module_.entryPoint);
    cpu_.setReg(psp::kRegSp, context_.currentThread->stackTop);

    ready_ = true;
    error_.clear();
    GAMEPORT_LOG("the game is ready");
    return true;
}

void GameRuntime::runSlice(u64 instructions) {
    if (!ready_) {
        return;
    }
    const u64 executed = cpu_.run(instructions);
    instructions_ += executed;

    // Advance the virtual clock based on instructions executed.
    // PSP CPU runs at ~333 MHz = 333,000 instructions per millisecond.
    constexpr u64 kInstructionsPerMs = 333000;
    if (executed > 0) {
        context_.clock += executed / kInstructionsPerMs;
        context_.wakeExpiredThreads();
    }

    u64 total = 0;
    for (const auto &entry : context_.callCounts) {
        total += entry.second;
    }
    apiCallTotal_ = total;
}

void GameRuntime::readFramebuffer(std::vector<u8> *out) {
    if (out == nullptr) {
        return;
    }
    ge_.readDisplayFramebuffer(out);
}

std::string GameRuntime::status() const {
    char buffer[256];
    std::snprintf(buffer, sizeof(buffer),
                  "instructions=%" PRIu64 " api-calls=%" PRIu64 " threads=%zu "
                  "display=%ux%u ge=%" PRIu64 "/%" PRIu64 "/%" PRIu64,
                  instructions_, apiCallTotal_, context_.threads.size(),
                  ge_.displayWidth(), ge_.displayHeight(), ge_.commandCount(),
                  ge_.drawCount(), ge_.unknownCount());
    return std::string(buffer);
}

std::string GameRuntime::apiSummary(size_t count) const {
    // The APIs the guest called the most. A game that is waiting for
    // something shows up here as one API called over and over.
    std::vector<std::pair<std::string, u64>> calls;
    calls.reserve(context_.callCounts.size());
    for (const auto &entry : context_.callCounts) {
        calls.emplace_back(entry.first, entry.second);
    }
    std::sort(calls.begin(), calls.end(),
              [](const std::pair<std::string, u64> &a,
                 const std::pair<std::string, u64> &b) {
                  return a.second > b.second;
              });
    std::string text;
    for (size_t i = 0; i < calls.size() && i < count; ++i) {
        char buffer[128];
        std::snprintf(buffer, sizeof(buffer), "%s=%" PRIu64 "\n",
                      calls[i].first.c_str(), calls[i].second);
        text += buffer;
    }
    return text;
}

} // namespace core
} // namespace gameport
