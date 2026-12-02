// cpu.cpp - the Allegrex CPU core.
//
// The semantics follow PPSSPP's Core/MIPS/Interpreter.cpp, which is the
// reference the game's own code was written against.

#include "psp/cpu.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace gameport {
namespace psp {

namespace {

inline s32 signExtend16(u32 value) {
    return static_cast<s32>(static_cast<s16>(value & 0xFFFF));
}

inline u32 rotateRight(u32 value, u32 amount) {
    amount &= 31;
    if (amount == 0) {
        return value;
    }
    return (value >> amount) | (value << (32 - amount));
}

inline u32 countLeadingZeros(u32 value) {
    if (value == 0) {
        return 32;
    }
    u32 count = 0;
    while ((value & 0x80000000u) == 0) {
        value <<= 1;
        ++count;
    }
    return count;
}

inline u32 countLeadingOnes(u32 value) {
    if (value == 0xFFFFFFFFu) {
        return 32;
    }
    u32 count = 0;
    while ((value & 0x80000000u) == 0) {
        value <<= 1;
        ++count;
    }
    return count;
}

// Reverses the order of the bits in a word. The compiler builtins differ
// between tool chains, so the swap is done by hand.
inline u32 reverseBits(u32 value) {
    value = ((value & 0x55555555u) << 1) | ((value >> 1) & 0x55555555u);
    value = ((value & 0x33333333u) << 2) | ((value >> 2) & 0x33333333u);
    value = ((value & 0x0F0F0F0Fu) << 4) | ((value >> 4) & 0x0F0F0F0Fu);
    value = ((value & 0x00FF00FFu) << 8) | ((value >> 8) & 0x00FF00FFu);
    return (value << 16) | (value >> 16);
}

// The Allegrex rounds a float to an integer in the mode the FPU control
// register selects. The default is "round to nearest, ties to even".
inline s32 convertToInteger(float value, u32 roundingMode) {
    switch (roundingMode & 3) {
    case 0: {
        // Round to nearest, ties to even.
        const float floorValue = std::floor(value);
        const float difference = value - floorValue;
        if (difference > 0.5f) {
            return static_cast<s32>(floorValue) + 1;
        }
        if (difference < 0.5f) {
            return static_cast<s32>(floorValue);
        }
        const s32 lower = static_cast<s32>(floorValue);
        return (lower & 1) != 0 ? lower + 1 : lower;
    }
    case 1:
        return static_cast<s32>(std::trunc(value));
    case 2:
        return static_cast<s32>(std::ceil(value));
    default:
        return static_cast<s32>(std::floor(value));
    }
}

inline s32 saturateToInteger(float value) {
    if (std::isnan(value)) {
        return 0;
    }
    if (value >= 2147483647.0f) {
        return 2147483647;
    }
    if (value <= -2147483648.0f) {
        return static_cast<s32>(-2147483647 - 1);
    }
    return static_cast<s32>(value);
}

} // namespace

Cpu::Cpu(Memory &memory) : memory_(memory) {
    reset(0);
}

void Cpu::reset(u32 entryPoint) {
    std::memset(gpr_, 0, sizeof(gpr_));
    std::memset(fpr_, 0, sizeof(fpr_));
    hi_ = 0;
    lo_ = 0;
    pc_ = entryPoint;
    fcr31_ = kFcr31Reset;
    fpCondition_ = 0;
    branchTarget_ = 0;
    delaySlot_ = false;
    callReturned_ = false;
    contextSwitched_ = false;
    threadReturnPending_ = false;
    halted_ = false;
    haltReason_.clear();
    haltAddress_ = 0;
    instructions_ = 0;
    syscalls_ = 0;
    branchInDelaySlotCount_ = 0;
    unhandled_ = 0;
    lastUnhandled_ = 0;
    lastUnhandledAddress_ = 0;
    std::memset(opcodeCounts_, 0, sizeof(opcodeCounts_));
    std::memset(specialCounts_, 0, sizeof(specialCounts_));
    std::memset(cop1Counts_, 0, sizeof(cop1Counts_));
    callStack_.clear();
    vfpu_ = Vfpu();
}

void Cpu::setFcr31(u32 value) {
    fcr31_ = value & 0x0181FFFF;
    fpCondition_ = (value >> 23) & 1;
}

u32 Cpu::stackArgument(u32 index) const {
    // The ninth argument of a PSP call and beyond are passed on the stack,
    // above the sixteen byte area the caller reserves for the arguments
    // that travel in registers.
    return memory_.read32(gpr_[kRegSp] + 0x10 + index * 4);
}

void Cpu::saveState(ThreadState *out) const {
    std::memcpy(out->gpr, gpr_, sizeof(gpr_));
    std::memcpy(out->fpr, fpr_, sizeof(fpr_));
    out->hi = hi_;
    out->lo = lo_;
    out->pc = pc_;
    out->fcr31 = fcr31_;
    out->fpCondition = fpCondition_;
    out->branchTarget = branchTarget_;
    out->delaySlot = delaySlot_;
}

void Cpu::restoreState(const ThreadState &in) {
    std::memcpy(gpr_, in.gpr, sizeof(gpr_));
    std::memcpy(fpr_, in.fpr, sizeof(fpr_));
    hi_ = in.hi;
    lo_ = in.lo;
    pc_ = in.pc;
    fcr31_ = in.fcr31;
    fpCondition_ = in.fpCondition;
    branchTarget_ = in.branchTarget;
    delaySlot_ = in.delaySlot;
    halted_ = false;
    stopRequested_ = false;
    contextSwitched_ = true;
}

void Cpu::halt(const std::string &reason, u32 address) {
    if (halted_) {
        return;
    }
    halted_ = true;
    haltReason_ = reason;
    haltAddress_ = address;
}

void Cpu::unhandled(u32 instruction, u32 address, const char *what) {
    ++unhandled_;
    lastUnhandled_ = instruction;
    lastUnhandledAddress_ = address;
    char buffer[128];
    std::snprintf(buffer, sizeof(buffer), "%s (instruction 0x%08x)", what,
                  instruction);
    halt(buffer, address);
}

u64 Cpu::run(u64 maxInstructions) {
    u64 executed = 0;
    while (executed < maxInstructions && !halted_ && !stopRequested_) {
        if (pcSampling_ && (executed & 63) == 0) {
            ++pcSamples_[pc_];
        }
        step();
        ++executed;
    }
    return executed;
}

void Cpu::step() {
    if (halted_) {
        return;
    }

    const u32 instruction = fetch(pc_);
    const u32 address = pc_;
    const u32 savedTarget = branchTarget_;
    const bool wasDelaySlot = delaySlot_;

    delaySlot_ = false;
    branchTarget_ = 0;
    callReturned_ = false;
    contextSwitched_ = false;
    pc_ = address + 4;

    execute(instruction, address, wasDelaySlot);

    if (halted_ || callReturned_ || contextSwitched_) {
        return;
    }

    if (wasDelaySlot) {
        // The branch we came from takes effect now. A branch inside the
        // delay slot replaces the target, which the hardware leaves
        // undefined but which never happens in this game.
        if (threadReturnPending_) {
            threadReturnPending_ = false;
            if (host_ != nullptr && host_->threadReturned(*this)) {
                return;
            }
            halt("the guest thread returned but no other thread can run",
                 address);
            return;
        }
        pc_ = delaySlot_ ? branchTarget_ : savedTarget;
        delaySlot_ = false;
    }
}

u32 Cpu::fetch(u32 address) {
    bool fault = false;
    const u32 value = memory_.read32(address, &fault);
    if (fault) {
        halt("instruction fetch from unmapped memory", address);
        return 0;
    }
    return value;
}

void Cpu::noteFaultSite(u32 instruction, u32 address, u32 target,
                        bool write) {
    for (const FaultSite &site : faultSites_) {
        if (site.pc == address && site.address == target) {
            return;
        }
    }
    if (faultSites_.size() >= 64) {
        return;
    }
    FaultSite site;
    site.pc = address;
    site.instruction = instruction;
    site.address = target;
    site.write = write;
    // The base register of the access is the "rs" field.
    const u32 rs = (instruction >> 21) & 31;
    site.baseRegister = rs;
    site.baseValue = gpr_[rs];
    site.callStack = callStack_;
    // Keep the instructions that ran just before the fault, so that the
    // host test can show how the bad address came about.
    const size_t shown = recent_.size() < 32 ? recent_.size() : 32;
    site.recent.assign(recent_.end() - static_cast<ptrdiff_t>(shown),
                        recent_.end());
    faultSites_.push_back(site);
}

void Cpu::execute(u32 instruction, u32 address, bool inDelaySlot) {
    const u32 opcode = instruction >> 26;
    ++opcodeCounts_[opcode];
    ++instructions_;
    if (trace_) {
        trace_(address, instruction);
    }

    currentInstruction_ = instruction;
    currentAddress_ = address;

    // Keep the last instructions around so that the HLE layer can explain
    // where a guest thread went.
    if (recent_.size() >= 128) {
        recent_.erase(recent_.begin());
    }
    recent_.push_back({address, instruction});

    const u32 rs = (instruction >> 21) & 31;
    const u32 rt = (instruction >> 16) & 31;
    const s32 immediate = signExtend16(instruction);
    const u32 uimmediate = instruction & 0xFFFF;

    switch (opcode) {
    case 0x00: // SPECIAL
        executeSpecial(instruction, address);
        return;

    case 0x01: { // REGIMM
        const s32 value = static_cast<s32>(gpr_[rs]);
        bool taken = false;
        bool link = false;
        bool likely = false;
        switch (rt) {
        case 0x00: taken = value < 0; break;                  // bltz
        case 0x01: taken = value >= 0; break;                 // bgez
        case 0x02: taken = value < 0; likely = true; break;   // bltzl
        case 0x03: taken = value >= 0; likely = true; break;  // bgezl
        case 0x10: taken = value < 0; link = true; break;     // bltzal
        case 0x11: taken = value >= 0; link = true; break;    // bgezal
        case 0x12: taken = value < 0; link = true; likely = true; break;
        case 0x13: taken = value >= 0; link = true; likely = true; break;
        default:
            unhandled(instruction, address, "unimplemented REGIMM instruction");
            return;
        }
        if (link) {
            gpr_[kRegRa] = address + 8;
        }
        if (taken) {
            branchTo(address + 4 + (static_cast<u32>(immediate) << 2));
        } else if (likely) {
            // The delay slot is nullified.
            pc_ = address + 8;
        }
        return;
    }

    case 0x02: // j
    case 0x03: { // jal
        // The target is the 26 bit field, rebased by the loader so that it
        // already holds the absolute address.
        const u32 target = (address & 0xF0000000u) | ((instruction & 0x03FFFFFFu) << 2);
        if (opcode == 0x03) {
            gpr_[kRegRa] = address + 8;
            if (callStack_.size() < 256) {
                callStack_.push_back(address + 8);
            }
        }
        branchTo(target);
        return;
    }

    case 0x04: // beq
    case 0x05: // bne
    case 0x06: // blez
    case 0x07: // bgtz
    case 0x14: // beql
    case 0x15: // bnel
    case 0x16: // blezl
    case 0x17: { // bgtzl
        bool taken = false;
        switch (opcode) {
        case 0x04: taken = gpr_[rs] == gpr_[rt]; break;
        case 0x05: taken = gpr_[rs] != gpr_[rt]; break;
        case 0x06: taken = static_cast<s32>(gpr_[rs]) <= 0; break;
        case 0x07: taken = static_cast<s32>(gpr_[rs]) > 0; break;
        case 0x14: taken = gpr_[rs] == gpr_[rt]; break;
        case 0x15: taken = gpr_[rs] != gpr_[rt]; break;
        case 0x16: taken = static_cast<s32>(gpr_[rs]) <= 0; break;
        default: taken = static_cast<s32>(gpr_[rs]) > 0; break;
        }
        const bool likely = opcode >= 0x14;
        if (taken) {
            branchTo(address + 4 + (static_cast<u32>(immediate) << 2));
        } else if (likely) {
            // The delay slot is nullified.
            pc_ = address + 8;
        }
        return;
    }

    case 0x08: // addi
    case 0x09: // addiu
        setReg(rt, gpr_[rs] + static_cast<u32>(immediate));
        return;
    case 0x0A: // slti
        setReg(rt, static_cast<s32>(gpr_[rs]) < immediate ? 1 : 0);
        return;
    case 0x0B: // sltiu
        setReg(rt, gpr_[rs] < static_cast<u32>(immediate) ? 1 : 0);
        return;
    case 0x0C: // andi
        setReg(rt, gpr_[rs] & uimmediate);
        return;
    case 0x0D: // ori
        setReg(rt, gpr_[rs] | uimmediate);
        return;
    case 0x0E: // xori
        setReg(rt, gpr_[rs] ^ uimmediate);
        return;
    case 0x0F: // lui
        setReg(rt, uimmediate << 16);
        return;

    case 0x10: { // COP0
        switch (rs) {
        case 0x00: // mfc0
            setReg(rt, 0);
            return;
        case 0x04: // mtc0
            return;
        case 0x02: // cfc0
            setReg(rt, 0);
            return;
        case 0x06: // ctc0
            return;
        default:
            break;
        }
        unhandled(instruction, address, "unimplemented COP0 instruction");
        return;
    }

    case 0x11: // COP1
        executeCop1(instruction, address);
        return;

    case 0x12: // COP2, the vector unit
    case 0x18: // vadd, vsub, vdiv
    case 0x19: // vmul, vdot, vscl, vhdp
    case 0x1B: // vcmp, vmin, vmax, vscmp, vsge, vslt
    case 0x32: // lv.s
    case 0x34: // the vector arithmetic group
    case 0x35: // lvl.q, lvr.q
    case 0x36: // lv.q
    case 0x37: // vpfx, viim
    case 0x3A: // sv.s
    case 0x3C: // vrot
    case 0x3D: // svl.q, svr.q
    case 0x3E: // sv.q
    case 0x3F: // vflush
        if (!vfpu_.execute(*this, instruction, address)) {
            unhandled(instruction, address, "unimplemented vector instruction");
        }
        return;

    case 0x1C: { // the media engine's halt, mfic and mtic
        const u32 function = instruction & 0x3F;
        switch (function) {
        case 0x00: // halt
            halt("the module executed a halt instruction", address);
            return;
        case 0x24: // mfic
            setReg(rt, 1);
            return;
        case 0x26: // mtic
            return;
        default:
            break;
        }
        unhandled(instruction, address, "unimplemented media engine instruction");
        return;
    }

    case 0x1F: // the Allegrex bit operations
        executeSpecial3(instruction, address);
        return;

    case 0x20: // lb
    case 0x21: // lh
    case 0x22: // lwl
    case 0x23: // lw
    case 0x24: // lbu
    case 0x25: // lhu
    case 0x26: // lwr
    case 0x28: // sb
    case 0x29: // sh
    case 0x2A: // swl
    case 0x2B: // sw
    case 0x2E: { // swr
        const u32 addressValue = gpr_[rs] + static_cast<u32>(immediate);
        bool fault = false;
        switch (opcode) {
        case 0x20: // lb
            setReg(rt, static_cast<u32>(static_cast<s32>(
                            static_cast<s8>(memory_.read8(addressValue, &fault)))));
            break;
        case 0x21: // lh
            setReg(rt, static_cast<u32>(static_cast<s32>(
                            static_cast<s16>(memory_.read16(addressValue, &fault)))));
            break;
        case 0x22: { // lwl
            const u32 aligned = addressValue & ~3u;
            const u32 shift = (addressValue & 3) * 8;
            const u32 value = memory_.read32(aligned, &fault);
            setReg(rt, (gpr_[rt] & (0x00FFFFFFu >> shift)) | (value << (24 - shift)));
            break;
        }
        case 0x23: // lw
            setReg(rt, memory_.read32(addressValue, &fault));
            break;
        case 0x24: // lbu
            setReg(rt, memory_.read8(addressValue, &fault));
            break;
        case 0x25: // lhu
            setReg(rt, memory_.read16(addressValue, &fault));
            break;
        case 0x26: { // lwr
            const u32 aligned = addressValue & ~3u;
            const u32 shift = (addressValue & 3) * 8;
            const u32 value = memory_.read32(aligned, &fault);
            setReg(rt, (gpr_[rt] & (0xFFFFFF00u << (24 - shift))) | (value >> shift));
            break;
        }
        case 0x28: // sb
            memory_.write8(addressValue, static_cast<u8>(gpr_[rt]), &fault);
            break;
        case 0x29: // sh
            memory_.write16(addressValue, static_cast<u16>(gpr_[rt]), &fault);
            break;
        case 0x2A: { // swl
            const u32 aligned = addressValue & ~3u;
            const u32 shift = (addressValue & 3) * 8;
            const u32 value = memory_.read32(aligned, &fault);
            const u32 result = (gpr_[rt] >> (24 - shift)) | (value & (0xFFFFFF00u << shift));
            memory_.write32(aligned, result, &fault);
            break;
        }
        case 0x2B: // sw
            memory_.write32(addressValue, gpr_[rt], &fault);
            break;
        default: { // swr
            const u32 aligned = addressValue & ~3u;
            const u32 shift = (addressValue & 3) << 3;
            const u32 value = memory_.read32(aligned, &fault);
            const u32 result = (gpr_[rt] << shift) | (value & (0x00FFFFFFu >> (24 - shift)));
            memory_.write32(aligned, result, &fault);
            break;
        }
        }
        if (fault) {
            noteFaultSite(instruction, address, addressValue,
                          opcode == 0x28 || opcode == 0x29 || opcode == 0x2A ||
                              opcode == 0x2B || opcode == 0x2E);
        }
        return;
    }

    case 0x2F: // cache
        // The PSP's cache instructions only affect the hardware caches,
        // which the emulator does not model.
        return;

    case 0x31: // lwc1
    case 0x39: { // swc1
        const u32 addressValue = gpr_[rs] + static_cast<u32>(immediate);
        bool fault = false;
        if (opcode == 0x31) {
            fpr_[rt & 31] = memory_.read32(addressValue, &fault);
        } else {
            memory_.write32(addressValue, fpr_[rt & 31], &fault);
        }
        if (fault) {
            noteFaultSite(instruction, address, addressValue, opcode == 0x39);
        }
        return;
    }

    default:
        break;
    }

    if (inDelaySlot) {
        ++branchInDelaySlotCount_;
    }
    unhandled(instruction, address, "unimplemented instruction");
}

void Cpu::executeSpecial(u32 instruction, u32 address) {
    const u32 function = instruction & 0x3F;
    const u32 rs = (instruction >> 21) & 31;
    const u32 rt = (instruction >> 16) & 31;
    const u32 rd = (instruction >> 11) & 31;
    const u32 sa = (instruction >> 6) & 31;
    ++specialCounts_[function];

    switch (function) {
    case 0x00: // sll (also the canonical nop)
        setReg(rd, gpr_[rt] << sa);
        return;
    case 0x02: // srl, and rotr when bit 21 is set
        if (rs & 1) {
            setReg(rd, rotateRight(gpr_[rt], sa));
        } else {
            setReg(rd, gpr_[rt] >> sa);
        }
        return;
    case 0x03: // sra
        setReg(rd, static_cast<u32>(static_cast<s32>(gpr_[rt]) >> sa));
        return;
    case 0x04: // sllv
        setReg(rd, gpr_[rt] << (gpr_[rs] & 31));
        return;
    case 0x06: // srlv, and rotrv when bit 6 is set
        if (sa & 1) {
            setReg(rd, rotateRight(gpr_[rt], gpr_[rs] & 31));
        } else {
            setReg(rd, gpr_[rt] >> (gpr_[rs] & 31));
        }
        return;
    case 0x07: // srav
        setReg(rd, static_cast<u32>(static_cast<s32>(gpr_[rt]) >> (gpr_[rs] & 31)));
        return;
    case 0x08: { // jr
        const u32 target = gpr_[rs] & ~3u;
        if (rs == kRegRa) {
            if (!callStack_.empty()) {
                callStack_.pop_back();
            }
            if (target == 0) {
                // The thread's entry function returned to the kernel. The
                // delay slot still runs before the host takes over.
                threadReturnPending_ = true;
            }
        }
        branchTo(target);
        return;
    }
    case 0x09: { // jalr
        if (rd != 0) {
            gpr_[rd] = address + 8;
            if (rd == kRegRa && callStack_.size() < 256) {
                callStack_.push_back(address + 8);
            }
        }
        branchTo(gpr_[rs] & ~3u);
        return;
    }
    case 0x0A: // movz
        if (gpr_[rt] == 0) {
            setReg(rd, gpr_[rs]);
        }
        return;
    case 0x0B: // movn
        if (gpr_[rt] != 0) {
            setReg(rd, gpr_[rs]);
        }
        return;
    case 0x0C: { // syscall
        const u32 code = (instruction >> 6) & 0xFFFFF;
        ++syscalls_;
        if (code >= kHleSyscallBase && host_ != nullptr) {
            const u32 index = code - kHleSyscallBase;
            const u32 returnAddress = gpr_[kRegRa];
            // The PSP API returns to the caller. The program counter is
            // set before the call, so that a thread that blocks inside
            // the call resumes at the right place.
            pc_ = returnAddress;
            if (host_->call(index, *this)) {
                if (contextSwitched_) {
                    // The HLE layer handed the processor to another thread.
                    return;
                }
                callReturned_ = true;
                return;
            }
        }
        char buffer[96];
        std::snprintf(buffer, sizeof(buffer),
                      "unhandled PSP API call (syscall 0x%05x)", code);
        halt(buffer, address);
        return;
    }
    case 0x0D: { // break
        // The game's own break instructions sit in its assertion paths.
        char buffer[96];
        std::snprintf(buffer, sizeof(buffer), "the module executed a break (code 0x%x)",
                      (instruction >> 6) & 0xFFFFF);
        halt(buffer, address);
        return;
    }
    case 0x0F: // sync
        return;
    case 0x10: // mfhi
        setReg(rd, hi_);
        return;
    case 0x11: // mthi
        hi_ = gpr_[rs];
        return;
    case 0x12: // mflo
        setReg(rd, lo_);
        return;
    case 0x13: // mtlo
        lo_ = gpr_[rs];
        return;
    case 0x16: // clz
        setReg(rd, countLeadingZeros(gpr_[rs]));
        return;
    case 0x17: // clo
        setReg(rd, countLeadingOnes(gpr_[rs]));
        return;
    case 0x18: { // mult
        const s64 product = static_cast<s64>(static_cast<s32>(gpr_[rs])) *
                            static_cast<s64>(static_cast<s32>(gpr_[rt]));
        const u64 bits = static_cast<u64>(product);
        lo_ = static_cast<u32>(bits);
        hi_ = static_cast<u32>(bits >> 32);
        return;
    }
    case 0x19: { // multu
        const u64 bits = static_cast<u64>(gpr_[rs]) * static_cast<u64>(gpr_[rt]);
        lo_ = static_cast<u32>(bits);
        hi_ = static_cast<u32>(bits >> 32);
        return;
    }
    case 0x1A: { // div
        const s32 dividend = static_cast<s32>(gpr_[rs]);
        const s32 divisor = static_cast<s32>(gpr_[rt]);
        if (dividend == static_cast<s32>(0x80000000u) && divisor == -1) {
            // The one overflow: the remainder stays at zero.
            lo_ = 0x80000000u;
            hi_ = 0;
        } else if (divisor != 0) {
            lo_ = static_cast<u32>(dividend / divisor);
            hi_ = static_cast<u32>(dividend % divisor);
        } else {
            lo_ = dividend < 0 ? 1u : static_cast<u32>(-1);
            hi_ = static_cast<u32>(dividend);
        }
        return;
    }
    case 0x1B: { // divu
        const u32 dividend = gpr_[rs];
        const u32 divisor = gpr_[rt];
        if (divisor != 0) {
            lo_ = dividend / divisor;
            hi_ = dividend % divisor;
        } else {
            lo_ = dividend <= 0xFFFF ? 0xFFFFu : static_cast<u32>(-1);
            hi_ = dividend;
        }
        return;
    }
    case 0x1C:   // madd
    case 0x1D: { // maddu
        const u64 accumulator = static_cast<u64>(lo_) | (static_cast<u64>(hi_) << 32);
        u64 result = 0;
        if (function == 0x1C) {
            const s64 signedAccumulator = static_cast<s64>(accumulator);
            const s64 product = static_cast<s64>(static_cast<s32>(gpr_[rs])) *
                                static_cast<s64>(static_cast<s32>(gpr_[rt]));
            result = static_cast<u64>(signedAccumulator + product);
        } else {
            result = accumulator + static_cast<u64>(gpr_[rs]) * static_cast<u64>(gpr_[rt]);
        }
        lo_ = static_cast<u32>(result);
        hi_ = static_cast<u32>(result >> 32);
        return;
    }
    case 0x20: // add
    case 0x21: // addu
        setReg(rd, gpr_[rs] + gpr_[rt]);
        return;
    case 0x22: // sub
    case 0x23: // subu
        setReg(rd, gpr_[rs] - gpr_[rt]);
        return;
    case 0x24: // and
        setReg(rd, gpr_[rs] & gpr_[rt]);
        return;
    case 0x25: // or
        setReg(rd, gpr_[rs] | gpr_[rt]);
        return;
    case 0x26: // xor
        setReg(rd, gpr_[rs] ^ gpr_[rt]);
        return;
    case 0x27: // nor
        setReg(rd, ~(gpr_[rs] | gpr_[rt]));
        return;
    case 0x2A: // slt
        setReg(rd, static_cast<s32>(gpr_[rs]) < static_cast<s32>(gpr_[rt]) ? 1 : 0);
        return;
    case 0x2B: // sltu
        setReg(rd, gpr_[rs] < gpr_[rt] ? 1 : 0);
        return;
    case 0x2C: // max
        setReg(rd, static_cast<s32>(gpr_[rs]) > static_cast<s32>(gpr_[rt]) ? gpr_[rs]
                                                                         : gpr_[rt]);
        return;
    case 0x2D: // min
        setReg(rd, static_cast<s32>(gpr_[rs]) < static_cast<s32>(gpr_[rt]) ? gpr_[rs]
                                                                         : gpr_[rt]);
        return;
    case 0x2E:   // msub
    case 0x2F: { // msubu
        const u64 accumulator = static_cast<u64>(lo_) | (static_cast<u64>(hi_) << 32);
        u64 result = 0;
        if (function == 0x2E) {
            const s64 signedAccumulator = static_cast<s64>(accumulator);
            const s64 product = static_cast<s64>(static_cast<s32>(gpr_[rs])) *
                                static_cast<s64>(static_cast<s32>(gpr_[rt]));
            result = static_cast<u64>(signedAccumulator - product);
        } else {
            result = accumulator - static_cast<u64>(gpr_[rs]) * static_cast<u64>(gpr_[rt]);
        }
        lo_ = static_cast<u32>(result);
        hi_ = static_cast<u32>(result >> 32);
        return;
    }
    default:
        break;
    }

    unhandled(instruction, address, "unimplemented SPECIAL function");
}

void Cpu::executeSpecial3(u32 instruction, u32 address) {
    const u32 function = instruction & 0x3F;
    const u32 rs = (instruction >> 21) & 31;
    const u32 rt = (instruction >> 16) & 31;
    const u32 rd = (instruction >> 11) & 31;
    const u32 position = (instruction >> 6) & 0x1F;
    const u32 size = (instruction >> 11) & 0x1F;

    switch (function) {
    case 0x00: { // ext
        const u32 width = size + 1;
        const u32 mask = 0xFFFFFFFFu >> (32 - width);
        setReg(rt, (gpr_[rs] >> position) & mask);
        return;
    }
    case 0x04: { // ins
        // The field runs from the "lsb" field (bits 6..10) up to the
        // "msbd" field (bits 11..15), so its width is msbd - lsb + 1.
        // The source bits are masked with that width and then moved up to
        // the field's place.
        const u32 width = size - position + 1;
        const u32 mask = 0xFFFFFFFFu >> (32 - width);
        const u32 destinationMask = mask << position;
        setReg(rt, (gpr_[rt] & ~destinationMask) |
                     ((gpr_[rs] & mask) << position));
        return;
    }
    case 0x20: { // the Allegrex bit operations
        // The sub function is in bits 6..10.
        const u32 sub = (instruction >> 6) & 0x1F;
        switch (sub) {
        case 0x02: // wsbh
            setReg(rd, ((gpr_[rt] & 0xFF00FF00u) >> 8) | ((gpr_[rt] & 0x00FF00FFu) << 8));
            return;
        case 0x03: // wsbw
            setReg(rd, __builtin_bswap32(gpr_[rt]));
            return;
        case 0x10: // seb
            setReg(rd, static_cast<u32>(static_cast<s32>(static_cast<s8>(gpr_[rt]))));
            return;
        case 0x14: // bitrev
            setReg(rd, reverseBits(gpr_[rt]));
            return;
        case 0x18: // seh
            setReg(rd, static_cast<u32>(static_cast<s32>(static_cast<s16>(gpr_[rt]))));
            return;
        default:
            break;
        }
        unhandled(instruction, address, "unimplemented Allegrex bit operation");
        return;
    }
    default:
        break;
    }

    unhandled(instruction, address, "unimplemented SPECIAL3 function");
}

void Cpu::executeCop1(u32 instruction, u32 address) {
    const u32 copOperation = (instruction >> 21) & 0x1F;
    const u32 ft = (instruction >> 16) & 0x1F;
    const u32 fs = (instruction >> 11) & 0x1F;
    const u32 fd = (instruction >> 6) & 0x1F;
    const u32 function = instruction & 0x3F;
    ++cop1Counts_[copOperation];

    switch (copOperation) {
    case 0x00: // mfc1
        setReg(ft, fpr_[fs]);
        return;
    case 0x02: // cfc1
        if (fs == 31) {
            setReg(ft, (fcr31_ & ~(1u << 23)) | ((fpCondition_ & 1) << 23));
        } else if (fs == 0) {
            setReg(ft, kFcr0Value);
        } else {
            setReg(ft, 0);
        }
        return;
    case 0x04: // mtc1
        fpr_[fs] = gpr_[ft];
        return;
    case 0x06: // ctc1
        if (fs == 31) {
            setFcr31(gpr_[ft]);
        }
        return;
    case 0x08: { // bc1f, bc1t, bc1fl, bc1tl
        const u32 mode = (instruction >> 16) & 0x1F;
        const s32 offset = signExtend16(instruction);
        const bool conditionTrue = fpCondition_ != 0;
        const bool taken = (mode & 1) ? conditionTrue : !conditionTrue;
        if (taken) {
            branchTo(address + 4 + (static_cast<u32>(offset) << 2));
        } else if (mode >= 2) {
            // A "likely" branch whose condition fails nullifies the delay
            // slot.
            pc_ = address + 8;
        }
        return;
    }
    default:
        break;
    }

    // The format field selects between the single and the double
    // precision encodings.
    if (copOperation == 0x14) {
        // The word format. The game only uses cvt.s.w.
        if (function == 0x20) {
            setFprFloat(fd, static_cast<float>(fprInt(fs)));
            return;
        }
        unhandled(instruction, address, "unimplemented word format floating point instruction");
        return;
    }
    if (copOperation != 0x10) {
        unhandled(instruction, address, "unimplemented floating point format");
        return;
    }

    switch (function) {
    case 0x00: // add.s
        setFprFloat(fd, fprFloat(fs) + fprFloat(ft));
        return;
    case 0x01: // sub.s
        setFprFloat(fd, fprFloat(fs) - fprFloat(ft));
        return;
    case 0x02: { // mul.s
        const float a = fprFloat(fs);
        const float b = fprFloat(ft);
        if ((std::isinf(a) && b == 0.0f) || (std::isinf(b) && a == 0.0f)) {
            fpr_[fd] = 0x7FC00000u;
        } else {
            setFprFloat(fd, a * b);
        }
        return;
    }
    case 0x03: { // div.s
        const float a = fprFloat(fs);
        const float b = fprFloat(ft);
        setFprFloat(fd, a / b);
        return;
    }
    case 0x04: { // sqrt.s
        const float value = fprFloat(fs);
        if (value < 0.0f) {
            fpr_[fd] = 0x7FC00000u;
        } else {
            setFprFloat(fd, std::sqrt(value));
        }
        return;
    }
    case 0x05: // abs.s
        fpr_[fd] = fpr_[fs] & 0x7FFFFFFFu;
        return;
    case 0x06: // mov.s
        fpr_[fd] = fpr_[fs];
        return;
    case 0x07: // neg.s
        fpr_[fd] = fpr_[fs] ^ 0x80000000u;
        return;
    case 0x0C: // round.w.s, round half to even
        setFprInt(fd, saturateToInteger(convertToInteger(fprFloat(fs), 0)));
        return;
    case 0x0D: // trunc.w.s
        setFprInt(fd, saturateToInteger(std::trunc(fprFloat(fs))));
        return;
    case 0x0E: // ceil.w.s
        setFprInt(fd, saturateToInteger(std::ceil(fprFloat(fs))));
        return;
    case 0x0F: // floor.w.s
        setFprInt(fd, saturateToInteger(std::floor(fprFloat(fs))));
        return;
    case 0x24: { // cvt.w.s
        const float value = fprFloat(fs);
        s32 result = 0;
        switch (fcr31_ & 3) {
        case 0: result = saturateToInteger(convertToInteger(value, 0)); break;
        case 1: result = saturateToInteger(std::trunc(value)); break;
        case 2: result = saturateToInteger(std::ceil(value)); break;
        default: result = saturateToInteger(std::floor(value)); break;
        }
        setFprInt(fd, result);
        return;
    }
    default:
        break;
    }

    // The comparison instructions are encoded in the same group.
    if (function >= 0x30 && function <= 0x3F) {
        const float a = fprFloat(fs);
        const float b = fprFloat(ft);
        const bool aIsNan = std::isnan(a);
        const bool bIsNan = std::isnan(b);
        bool condition = false;
        switch (function & 0x0F) {
        case 0x0: // f
            condition = false;
            break;
        case 0x1: // un
            condition = aIsNan || bIsNan;
            break;
        case 0x2: // eq
            condition = !aIsNan && !bIsNan && a == b;
            break;
        case 0x3: // ueq
            condition = a == b || aIsNan || bIsNan;
            break;
        case 0x4: // olt
            condition = a < b;
            break;
        case 0x5: // ult
            condition = a < b || aIsNan || bIsNan;
            break;
        case 0x6: // ole
            condition = a <= b;
            break;
        case 0x7: // ule
            condition = a <= b || aIsNan || bIsNan;
            break;
        case 0x8: // sf
            condition = false;
            break;
        case 0x9: // ngle
            condition = aIsNan || bIsNan;
            break;
        case 0xA: // seq
            condition = !aIsNan && !bIsNan && a == b;
            break;
        case 0xB: // ngl
            condition = a == b || aIsNan || bIsNan;
            break;
        case 0xC: // lt
            condition = a < b;
            break;
        case 0xD: // nge
            condition = a < b || aIsNan || bIsNan;
            break;
        case 0xE: // le
            condition = a <= b;
            break;
        default: // ngt
            condition = a <= b || aIsNan || bIsNan;
            break;
        }
        fpCondition_ = condition ? 1 : 0;
        return;
    }

    unhandled(instruction, address, "unimplemented floating point instruction");
}

} // namespace psp
} // namespace gameport
