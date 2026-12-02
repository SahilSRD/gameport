// cpu.h - the Allegrex CPU core.
//
// The PSP's CPU is an Allegrex core: a MIPS R4000 derivative with 64-bit
// integer extensions and a vector unit (the VFPU). The game module only
// uses a small, well defined slice of the instruction set, which this file
// implements in full:
//
//   * the integer ALU, including the Allegrex additions (rotr, clz, max,
//     min, madd, msub),
//   * the branches, with their delay slots and the "likely" variants,
//   * the load and store instructions, including the unaligned lwl/lwr/
//     swl/swr pairs,
//   * the single precision FPU,
//   * the Allegrex bit operations (ext, ins, seb, seh, wsbh, wsbw, bitrev),
//   * the VFPU, in vfpu.h.
//
// The PSP's own API is reached through the `syscall` instruction: the module
// loader replaces every import stub with a syscall trap carrying the index
// of the imported symbol, and the CPU hands that index to the HLE host.
//
// The behaviour follows the reference implementation in PPSSPP's
// Core/MIPS/Interpreter.cpp, which is what the game's own code was written
// against.

#ifndef GAMEPORT_PSP_CPU_H
#define GAMEPORT_PSP_CPU_H

#include <cstring>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "psp/memory.h"
#include "psp/types.h"
#include "psp/vfpu.h"

namespace gameport {
namespace psp {

// General purpose registers.
enum Register : u32 {
    kRegZero = 0,
    kRegAt = 1,
    kRegV0 = 2,
    kRegV1 = 3,
    kRegA0 = 4,
    kRegA1 = 5,
    kRegA2 = 6,
    kRegA3 = 7,
    kRegT0 = 8,
    kRegT1 = 9,
    kRegT2 = 10,
    kRegT3 = 11,
    kRegT4 = 12,
    kRegT5 = 13,
    kRegT6 = 14,
    kRegT7 = 15,
    kRegS0 = 16,
    kRegS1 = 17,
    kRegS2 = 18,
    kRegS3 = 19,
    kRegS4 = 20,
    kRegS5 = 21,
    kRegS6 = 22,
    kRegS7 = 23,
    kRegT8 = 24,
    kRegT9 = 25,
    kRegK0 = 26,
    kRegK1 = 27,
    kRegGp = 28,
    kRegSp = 29,
    kRegFp = 30,
    kRegRa = 31,
};

// The floating point control and status register's reset value. Bit 23 is
// the condition flag, bits 10 and 11 enable the traps the PSP leaves
// enabled at reset.
constexpr u32 kFcr31Reset = 0x00000E00;

// The value the FPU reports for FCR0.
constexpr u32 kFcr0Value = 0x00003351;

class Cpu;

// The host side of the PSP API.
//
// The CPU calls into this when the module calls an imported PSP function.
// The implementation reads its arguments from the CPU's registers and the
// guest stack, and leaves its result in $v0.
class HleHost {
  public:
    virtual ~HleHost() = default;

    // Runs the PSP API with the given import index. Returns false when the
    // index is unknown, which makes the CPU stop with a diagnostic.
    virtual bool call(u32 index, Cpu &cpu) = 0;

    // Called when the guest's current thread returns to the kernel, which
    // on the PSP is a `jr $ra` with $ra holding the kernel's return
    // address. The host decides what runs next; returning false leaves the
    // core stopped.
    virtual bool threadReturned(Cpu &cpu) { (void)cpu; return false; }
};

// Called for every executed instruction when tracing is enabled.
using TraceCallback = std::function<void(u32 pc, u32 instruction)>;

// The part of the CPU's state a thread switch has to save and restore.
struct ThreadState {
    u32 gpr[32] = {};
    u32 fpr[32] = {};
    u32 hi = 0;
    u32 lo = 0;
    u32 pc = 0;
    u32 fcr31 = kFcr31Reset;
    u32 fpCondition = 0;
    u32 branchTarget = 0;
    bool delaySlot = false;
};

// One place where the guest touched memory that is not mapped. The host
// test prints these to show where the port's address map is still wrong.
struct FaultSite {
    u32 pc = 0;
    u32 instruction = 0;
    u32 address = 0;
    bool write = false;
    // The register that held the base address, and the return addresses of
    // the calls the guest is in.
    u32 baseRegister = 0;
    u32 baseValue = 0;
    std::vector<u32> callStack;
    // The instructions that ran just before the fault.
    std::vector<std::pair<u32, u32>> recent;
};

// A place where the watched value showed up in a register, together with
// the state of the general purpose registers at that moment.
struct ValueWatchHit {
    u32 pc = 0;
    u32 instruction = 0;
    u32 registers[32] = {};
};

class Cpu {
  public:
    explicit Cpu(Memory &memory);

    // Prepares the core to run the module at `entryPoint`.
    void reset(u32 entryPoint);

    // Runs at most `maxInstructions` instructions. Returns the number of
    // instructions that were actually executed.
    u64 run(u64 maxInstructions);

    // Runs a single instruction.
    void step();

    // True when the core stopped because of an error rather than because
    // the instruction budget ran out.
    bool halted() const { return halted_; }
    const std::string &haltReason() const { return haltReason_; }
    u32 haltAddress() const { return haltAddress_; }

    // Stops the core with a reason. The HLE layer uses this when the guest
    // cannot make any more progress.
    void halt(const std::string &reason, u32 address);

    // Asks the core to stop at the next instruction boundary. The thread
    // manager uses this to hand the processor over to another thread.
    void requestStop() { stopRequested_ = true; }
    bool stopRequested() const { return stopRequested_; }
    void clearStopRequest() { stopRequested_ = false; }

    void setHleHost(HleHost *host) { host_ = host; }
    HleHost *hleHost() const { return host_; }

    void setTraceCallback(TraceCallback callback) { trace_ = std::move(callback); }

    // Register access, used by the HLE layer.
    u32 reg(u32 index) const { return index == kRegZero ? 0 : gpr_[index]; }
    void setReg(u32 index, u32 value) {
        if (index == kRegZero) {
            return;
        }
        if (valueWatch_ != 0 && value == valueWatch_ &&
            valueWatchHits_.size() < 32) {
            ValueWatchHit hit;
            hit.pc = currentAddress_;
            hit.instruction = currentInstruction_;
            for (u32 i = 0; i < 32; ++i) {
                hit.registers[i] = gpr_[i];
            }
            valueWatchHits_.push_back(hit);
        }
        gpr_[index] = value;
    }

    u32 pc() const { return pc_; }
    void setPc(u32 value) { pc_ = value; }

    // Branches to a target, with the delay slot that follows. The vector
    // unit's conditional branches use this too.
    void branchTo(u32 target) {
        branchTarget_ = target;
        delaySlot_ = true;
    }

    u32 hi() const { return hi_; }
    void setHi(u32 value) { hi_ = value; }
    u32 lo() const { return lo_; }
    void setLo(u32 value) { lo_ = value; }

    // The FPU's single precision registers, as raw bits.
    u32 fprBits(u32 index) const { return fpr_[index & 31]; }
    void setFprBits(u32 index, u32 value) { fpr_[index & 31] = value; }

    // The floating point control and status register.
    u32 fcr31() const { return fcr31_; }
    void setFcr31(u32 value);

    // The condition flag left behind by the last floating point comparison.
    // The Allegrex has a single flag, not the four condition codes of the
    // standard MIPS FPU.
    u32 fpCondition() const { return fpCondition_; }
    void setFpCondition(bool condition) { fpCondition_ = condition ? 1 : 0; }

    Memory &memory() { return memory_; }
    const Memory &memory() const { return memory_; }

    // The vector unit.
    Vfpu &vfpu() { return vfpu_; }
    const Vfpu &vfpu() const { return vfpu_; }

    // Saves and restores the part of the state a thread switch needs.
    void saveState(ThreadState *out) const;
    void restoreState(const ThreadState &in);

    // True when the last restoreState switched to a different thread. The
    // HLE layer sets this when it hands the processor over, so that the
    // syscall handler does not overwrite the new thread's program counter.
    bool contextSwitched() const { return contextSwitched_; }

    // The fifth and later arguments of a PSP call live on the guest stack.
    // `index` 0 is the first stack argument.
    u32 stackArgument(u32 index) const;

    // The address a PSP call should return to.
    u32 returnAddress() const { return gpr_[kRegRa]; }

    // Diagnostics.
    u64 instructionCount() const { return instructions_; }
    u64 syscallCount() const { return syscalls_; }
    u64 branchInDelaySlotCount() const { return branchInDelaySlotCount_; }
    u64 unhandledInstructionCount() const { return unhandled_; }
    u32 lastUnhandledInstruction() const { return lastUnhandled_; }
    u32 lastUnhandledAddress() const { return lastUnhandledAddress_; }

    // The chain of return addresses of the calls the guest is in. The
    // tracker is a hint for diagnostics, not an exact model of the
    // hardware: a tail call leaves an entry behind.
    const std::vector<u32> &callStack() const { return callStack_; }

    // The last instructions the core executed, oldest first. The HLE
    // layer uses this to explain where a guest thread went.
    const std::vector<std::pair<u32, u32>> &recentInstructions() const {
        return recent_;
    }

    // Counts of the executed instructions, by primary opcode and by the
    // function field of the special encodings. The host test uses these to
    // show which parts of the instruction set the game relies on.
    const u64 *opcodeCounts() const { return opcodeCounts_; }
    const u64 *specialCounts() const { return specialCounts_; }
    const u64 *cop1Counts() const { return cop1Counts_; }

    // The places where the guest walked off into memory that is not
    // mapped. The same site is only recorded once.
    const std::vector<FaultSite> &faultSites() const { return faultSites_; }

    // Watches for a particular 32-bit value appearing in a general
    // purpose register. The host test uses it to find the instruction that
    // produced a bogus pointer.
    void setValueWatch(u32 value) { valueWatch_ = value; }
    const std::vector<ValueWatchHit> &valueWatchHits() const {
        return valueWatchHits_;
    }

    // Counts how often the core was at each program counter, with one
    // sample every sixty-four instructions. The host test uses it to show
    // where the guest spends its time.
    void setPcSampling(bool enabled) { pcSampling_ = enabled; }
    const std::unordered_map<u32, u64> &pcSamples() const { return pcSamples_; }

  private:
    u32 fetch(u32 address);
    void execute(u32 instruction, u32 address, bool inDelaySlot);
    void executeSpecial(u32 instruction, u32 address);
    void executeCop1(u32 instruction, u32 address);
    void executeSpecial3(u32 instruction, u32 address);

    void unhandled(u32 instruction, u32 address, const char *what);
    void noteFaultSite(u32 instruction, u32 address, u32 target, bool write);

    // Floating point helpers.
    float fprFloat(u32 index) const {
        float value;
        const u32 bits = fpr_[index & 31];
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }
    void setFprFloat(u32 index, float value) {
        u32 bits;
        std::memcpy(&bits, &value, sizeof(bits));
        fpr_[index & 31] = bits;
    }
    void setFprInt(u32 index, s32 value) {
        fpr_[index & 31] = static_cast<u32>(value);
    }
    s32 fprInt(u32 index) const { return static_cast<s32>(fpr_[index & 31]); }

    Memory &memory_;
    HleHost *host_ = nullptr;

    u32 gpr_[32] = {};
    u32 fpr_[32] = {};
    u32 hi_ = 0;
    u32 lo_ = 0;
    u32 pc_ = 0;

    // The FPU control and status register and the condition flag.
    u32 fcr31_ = kFcr31Reset;
    u32 fpCondition_ = 0;

    // Branch state.
    u32 branchTarget_ = 0;
    bool delaySlot_ = false;

    // Set when a PSP API call returned, so that the branch bookkeeping does
    // not overwrite the return address.
    bool callReturned_ = false;

    // Set when the HLE layer handed the processor to another thread.
    bool contextSwitched_ = false;

    // Set when the guest jumped to the kernel's return address, which
    // means the current thread's entry function has finished.
    bool threadReturnPending_ = false;

    // The vector unit.
    Vfpu vfpu_;

    bool halted_ = false;
    bool stopRequested_ = false;
    std::string haltReason_;
    u32 haltAddress_ = 0;

    u64 instructions_ = 0;
    u64 syscalls_ = 0;
    u64 branchInDelaySlotCount_ = 0;
    u64 unhandled_ = 0;
    u32 lastUnhandled_ = 0;
    u32 lastUnhandledAddress_ = 0;

    u64 opcodeCounts_[64] = {};
    u64 specialCounts_[64] = {};
    u64 cop1Counts_[64] = {};

    // The return addresses of the calls the guest is in.
    std::vector<u32> callStack_;

    // The last instructions the core executed.
    std::vector<std::pair<u32, u32>> recent_;

    // Where the guest touched unmapped memory.
    std::vector<FaultSite> faultSites_;

    // The value the general purpose registers are watched for, and the
    // places where it showed up.
    u32 valueWatch_ = 0;
    std::vector<ValueWatchHit> valueWatchHits_;

    // The instruction that is running, so that the watch can report where
    // a value came from.
    u32 currentAddress_ = 0;
    u32 currentInstruction_ = 0;

    // Whether the core counts the program counters it visits, and the
    // counts themselves.
    bool pcSampling_ = false;
    std::unordered_map<u32, u64> pcSamples_;

    TraceCallback trace_;
};

} // namespace psp
} // namespace gameport

#endif // GAMEPORT_PSP_CPU_H
