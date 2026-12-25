// game_runtime.h - the guest, running inside the app.
//
// The runtime owns everything the game needs: the PSP's memory, the
// loaded module, the host side of the PSP API and the processor that
// runs the guest's code. The app asks it to run a slice of the guest's
// instructions and then reads the framebuffer the game drew into.

#pragma once

#include <memory>
#include <string>
#include <vector>

#include "psp/cpu.h"
#include "psp/ge.h"
#include "psp/hle.h"
#include "psp/memory.h"
#include "psp/module.h"

namespace gameport {
namespace core {

using psp::u32;
using psp::u64;
using psp::u8;

/** The PSP game, running on the emulated processor. */
class GameRuntime {
  public:
    GameRuntime();
    ~GameRuntime();

    GameRuntime(const GameRuntime &) = delete;
    GameRuntime &operator=(const GameRuntime &) = delete;

    /**
     * Loads the game and starts its first thread.
     *
     * @param platform the file system the game sees.
     * @param moduleImage the decrypted main module.
     * @return false when the game could not be loaded; lastError() then
     *         says why.
     */
    bool initialize(psp::HlePlatform *platform, const std::vector<uint8_t> &moduleImage);

    /**
     * Runs the guest for at most `instructions` instructions.
     *
     * The guest's threads take turns, so this returns when the budget is
     * used up or when every thread is waiting for something that will
     * never happen.
     */
    void runSlice(u64 instructions);

    /** True once the guest has been loaded. */
    bool ready() const { return ready_; }

    /** The reason the last failure happened. */
    const std::string &lastError() const { return error_; }

    /** The number of guest instructions that have been executed. */
    u64 instructionsExecuted() const { return instructions_; }

    /** The number of PSP API calls the guest has made. */
    u64 apiCalls() const { return context_.callCounts.empty() ? 0 : apiCallTotal_; }

    /** The size of the picture the game draws. */
    u32 displayWidth() const { return ge_.displayWidth(); }
    u32 displayHeight() const { return ge_.displayHeight(); }

    // --- Diagnostics (instrumentation only) ---
    u32 geDisplayWidth() const { return ge_.displayWidth(); }
    u32 geDisplayHeight() const { return ge_.displayHeight(); }
    u32 geDisplayStride() const { return ge_.displayFramebufferStride(); }
    u64 geCommandCount() const { return ge_.commandCount(); }
    u64 geDrawCount() const { return ge_.drawCount(); }
    u64 geUnknownCount() const { return ge_.unknownCount(); }
    u32 geStalledListCount() const { return ge_.stalledListCount(); }
    u32 displayFramebuffer() const { return ge_.displayFramebuffer(); }
    u32 renderFramebuffer() const { return ge_.renderFramebuffer(); }
    u32 renderFramebufferStride() const { return ge_.renderFramebufferStride(); }
    u32 lastNonBlackPixels() const { return ge_.lastNonBlackPixels(); }
    u32 lastTotalPixels() const { return ge_.lastTotalPixels(); }
    u32 lastDisplayNonBlackPixels() const { return ge_.lastDisplayNonBlackPixels(); }
    u32 lastRenderNonBlackPixels() const { return ge_.lastRenderNonBlackPixels(); }
    u32 lastReadSource() const { return ge_.lastReadSource(); }
    u32 displaySetFrameBufCalls() const { return ge_.displaySetFrameBufCalls(); }
    u32 displaySetModeCalls() const { return ge_.displaySetModeCalls(); }
    u64 clockMs() const { return context_.clock; }
    size_t threadCount() const { return context_.threads.size(); }
    u32 runnableThreadCount() const;
    u32 sleepingThreadCount() const;
    u32 waitingThreadCount() const;
    std::string topApiCall() const;

    /**
     * Copies the picture the game drew into an RGBA buffer, one row
     * after the other. The buffer is resized as needed.
     */
    void readFramebuffer(std::vector<u8> *out);

    /** A one line summary of how the guest is doing. */
    std::string status() const;

    /**
     * The APIs the guest called the most, one per line, most called
     * first. It shows what the game is waiting for.
     */
    std::string apiSummary(size_t count = 20) const;

  private:
    psp::Memory memory_;
    psp::LoadedModule module_;
    psp::GeContext ge_;
    psp::HleContext context_;
    psp::HleRegistry registry_;
    std::unique_ptr<psp::HleModule> hle_;
    psp::Cpu cpu_;

    bool ready_ = false;
    std::string error_;
    u64 instructions_ = 0;
    u64 clockRemainder_ = 0;
    u64 apiCallTotal_ = 0;
};

} // namespace core
} // namespace gameport
