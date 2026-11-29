//===-- Target.cpp ----------------------------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The ARM exegesis target. Only Thumb code is supported, and the remote
// execution mode assumes an M-profile core: ARMv7-M / ARMv8-M Mainline
// (Thumb-2), or ARMv6-M / ARMv8-M Baseline (Thumb-1 only, e.g. Cortex-M0+).
// The two are told apart by the Thumb-2 subtarget feature.
//
//===----------------------------------------------------------------------===//

#include "../Target.h"
#include "ARM.h"
#include "ARMBaseRegisterInfo.h"
#include "MCTargetDesc/ARMBaseInfo.h"
#include "MCTargetDesc/ARMMCTargetDesc.h"
#include "Utils/ARMBaseInfo.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/CodeGen/TargetSubtargetInfo.h"
#include "llvm/MC/MCInstBuilder.h"

#define GET_AVAILABLE_OPCODE_CHECKER
#include "ARMGenInstrInfo.inc"

namespace llvm {
namespace exegesis {

#include "ARMGenExegesis.inc"

// R11 is the loop counter. Being unavailable to the snippets, it is also the
// temporary of the register setup on Thumb-2: the loop counter is set after
// it.
constexpr MCPhysReg kDefaultLoopCounterReg = ARM::R11;
constexpr MCPhysReg kSetupTmpReg = kDefaultLoopCounterReg;

// Temporaries of the remote counter reads: they run before the register
// setup and after the snippet, so the snippet never sees them. Neither is the
// argument register (R0), SP or LR.
constexpr MCPhysReg kCounterAddrReg = ARM::R3;
constexpr MCPhysReg kCounterValueReg = ARM::R12;

// The same on Thumb-1 only cores, where most instructions only reach the low
// registers. The setup of the high registers and of the flags, and the loop
// counter decrement, also go through kThumb1TmpReg, which they save on the
// stack and restore: snippets may use all of R0-R7.
constexpr MCPhysReg kThumb1CounterAddrReg = ARM::R3;
constexpr MCPhysReg kThumb1CounterValueReg = ARM::R2;
constexpr MCPhysReg kThumb1TmpReg = kThumb1CounterValueReg;

// "msr apsr_nzcvq, rN" and "mrs rN, apsr" on M-profile.
constexpr unsigned kAPSRNZCVQMask = 0x800;

// Debug Exception and Monitor Control Register and Data Watchpoint and Trace
// unit of ARMv7-M / ARMv8-M.
constexpr uint32_t kDEMCR = 0xE000EDFC;
constexpr uint32_t kDEMCRTraceEnable = 1u << 24;
constexpr uint32_t kDWTCtrl = 0xE0001000;
constexpr uint32_t kDWTCtrlCycCntEnable = 1u;
constexpr uint32_t kDWTCycCnt = 0xE0001004;
// Coprocessor Access Control Register: full access to CP10 and CP11 (FPU).
constexpr uint32_t kCPACR = 0xE000ED88;
constexpr uint32_t kCPACRFullFPAccess = 0xFu << 20;

// ARMv6-M and ARMv8-M Baseline: 16-bit Thumb-1 instructions, plus a few
// 32-bit ones (bl, dsb, isb, dmb, mrs, msr).
static bool isThumb1Only(const MCSubtargetInfo &STI) {
  return !STI.hasFeature(ARM::FeatureThumb2);
}

// Appends the "always" predicate.
static MCInst withPred(MCInstBuilder B) {
  return B.addImm(ARMCC::AL).addReg(0);
}

// movw (and movt if needed) Reg, Value.
static void loadImmediate32(std::vector<MCInst> &Insts, MCRegister Reg,
                            uint32_t Value) {
  Insts.push_back(withPred(
      MCInstBuilder(ARM::t2MOVi16).addReg(Reg).addImm(Value & 0xffff)));
  if (Value >> 16)
    Insts.push_back(withPred(MCInstBuilder(ARM::t2MOVTi16)
                                 .addReg(Reg)
                                 .addReg(Reg)
                                 .addImm(Value >> 16)));
}

static MCInst loadWord(MCRegister Rt, MCRegister Rn, unsigned Offset = 0) {
  return withPred(
      MCInstBuilder(ARM::t2LDRi12).addReg(Rt).addReg(Rn).addImm(Offset));
}

static MCInst storeWord(MCRegister Rt, MCRegister Rn, unsigned Offset = 0) {
  return withPred(
      MCInstBuilder(ARM::t2STRi12).addReg(Rt).addReg(Rn).addImm(Offset));
}

// Sets Bits in the 32-bit word at Address.
static void orrWord(std::vector<MCInst> &Insts, uint32_t Address,
                    uint32_t Bits) {
  loadImmediate32(Insts, kCounterAddrReg, Address);
  Insts.push_back(loadWord(kCounterValueReg, kCounterAddrReg));
  Insts.push_back(MCInstBuilder(ARM::t2ORRri)
                      .addReg(kCounterValueReg)
                      .addReg(kCounterValueReg)
                      .addImm(Bits)
                      .addImm(ARMCC::AL)
                      .addReg(0)
                      .addReg(0)); // no flags
  Insts.push_back(storeWord(kCounterValueReg, kCounterAddrReg));
}

// Stores the 32-bit value at CounterAddress in the low word of the 8-byte
// slot at Address, and zero in the high word. The barriers make sure that
// the instructions before the read have completed, which matters on dual
// issue cores such as Cortex-M7.
static void readCounterAt(std::vector<MCInst> &Insts, uint64_t Address,
                          uint32_t CounterAddress) {
  loadImmediate32(Insts, kCounterAddrReg, CounterAddress);
  Insts.push_back(withPred(MCInstBuilder(ARM::t2DSB).addImm(ARM_MB::SY)));
  Insts.push_back(withPred(MCInstBuilder(ARM::t2ISB).addImm(ARM_ISB::SY)));
  Insts.push_back(loadWord(kCounterValueReg, kCounterAddrReg));
  loadImmediate32(Insts, kCounterAddrReg, Address);
  Insts.push_back(storeWord(kCounterValueReg, kCounterAddrReg));
  loadImmediate32(Insts, kCounterValueReg, 0);
  Insts.push_back(storeWord(kCounterValueReg, kCounterAddrReg, 4));
}

// Like AArch64 does with CPACR_EL1, give the snippets access to the FPU.
// The barriers of the counter read that follows make it visible to the
// snippet.
static void enableFPU(const MCSubtargetInfo &STI, std::vector<MCInst> &Insts) {
  if (STI.hasFeature(ARM::FeatureFPRegs))
    orrWord(Insts, kCPACR, kCPACRFullFPAccess);
}

//===----------------------------------------------------------------------===//
// Thumb-1 only cores (ARMv6-M, ARMv8-M Baseline).
//
// Data processing instructions only reach the low registers and, out of an IT
// block (which these cores do not have), always set the flags: constants are
// built with movs/lsls/adds/mvns, which clobber them.
//===----------------------------------------------------------------------===//

// Opc Rd, [Rd,] Imm, with the flag-setting operand of Thumb-1 (s_cc_out).
static MCInst flagSettingThumb1(unsigned Opc, MCRegister Rd, bool HasRn,
                                int64_t Imm) {
  MCInstBuilder B(Opc);
  B.addReg(Rd).addReg(ARM::CPSR);
  if (HasRn)
    B.addReg(Rd);
  return withPred(B.addImm(Imm));
}

// Builds Value in the low register Rd with movs/mvns, or with movs of its top
// 8 bits followed by lsls/adds pairs for the next set bits (at most seven
// instructions, four or five for a typical address).
static void loadImmediate32Thumb1(std::vector<MCInst> &Insts, MCRegister Rd,
                                  uint32_t Value) {
  if (Value <= 0xff) {
    Insts.push_back(flagSettingThumb1(ARM::tMOVi8, Rd, false, Value));
    return;
  }
  if (~Value <= 0xff) {
    Insts.push_back(flagSettingThumb1(ARM::tMOVi8, Rd, false, ~Value));
    Insts.push_back(withPred(
        MCInstBuilder(ARM::tMVN).addReg(Rd).addReg(ARM::CPSR).addReg(Rd)));
    return;
  }
  // Rd holds Value >> Shift: the bits below Shift remain to be added.
  unsigned Shift = Log2_32(Value) - 7;
  Insts.push_back(flagSettingThumb1(ARM::tMOVi8, Rd, false, Value >> Shift));
  while (Shift) {
    const uint32_t Rest = Value & maskTrailingOnes<uint32_t>(Shift);
    if (!Rest) {
      Insts.push_back(flagSettingThumb1(ARM::tLSLri, Rd, true, Shift));
      return;
    }
    const unsigned TopBit = Log2_32(Rest);
    const unsigned NewShift = TopBit > 7 ? TopBit - 7 : 0;
    Insts.push_back(flagSettingThumb1(ARM::tLSLri, Rd, true, Shift - NewShift));
    Insts.push_back(flagSettingThumb1(ARM::tADDi8, Rd, true, Rest >> NewShift));
    Shift = NewShift;
  }
}

static MCInst pushThumb1(MCRegister Reg) {
  return MCInstBuilder(ARM::tPUSH).addImm(ARMCC::AL).addReg(0).addReg(Reg);
}

static MCInst popThumb1(MCRegister Reg) {
  return MCInstBuilder(ARM::tPOP).addImm(ARMCC::AL).addReg(0).addReg(Reg);
}

static MCInst mrsAPSR(MCRegister Reg) {
  return withPred(
      MCInstBuilder(ARM::t2MRS_M).addReg(Reg).addImm(kAPSRNZCVQMask));
}

static MCInst msrAPSR(MCRegister Reg) {
  return withPred(
      MCInstBuilder(ARM::t2MSR_M).addImm(kAPSRNZCVQMask).addReg(Reg));
}

// Sets the low register Rd to Value, preserving the flags: they may have been
// set up before Rd. Rd is the only register used, so the sequence does not
// depend on the setup of any other one:
//   mrs Rd, apsr; push {Rd}; <Value in Rd>; push {Rd}
//   ldr Rd, [sp, #4]; msr apsr_nzcvq, Rd; pop {Rd}; add sp, #4
static void setLowRegThumb1(std::vector<MCInst> &Insts, MCRegister Rd,
                            uint32_t Value) {
  Insts.push_back(mrsAPSR(Rd));
  Insts.push_back(pushThumb1(Rd));
  loadImmediate32Thumb1(Insts, Rd, Value);
  Insts.push_back(pushThumb1(Rd));
  // The offsets are in words.
  Insts.push_back(withPred(
      MCInstBuilder(ARM::tLDRspi).addReg(Rd).addReg(ARM::SP).addImm(1)));
  Insts.push_back(msrAPSR(Rd));
  Insts.push_back(popThumb1(Rd));
  Insts.push_back(withPred(
      MCInstBuilder(ARM::tADDspi).addReg(ARM::SP).addReg(ARM::SP).addImm(1)));
}

// Sets a high register, or the flags if Rd is CPSR, through kThumb1TmpReg.
// The temporary keeps its value, and so do the flags if Rd is a register:
//   push {tmp}; [mrs tmp, apsr; push {tmp}]; <Value in tmp>
//   mov Rd, tmp; pop {tmp}; msr apsr_nzcvq, tmp     (Rd is a register)
//   msr apsr_nzcvq, tmp                             (Rd is CPSR)
//   pop {tmp}
// The temporary must be defined for the machine verifier: the remote counter
// read writes it before the register setup.
static void setRegThroughTmpThumb1(std::vector<MCInst> &Insts, MCRegister Rd,
                                   uint32_t Value) {
  const MCRegister Tmp = kThumb1TmpReg;
  const bool IsFlags = Rd == ARM::CPSR;
  Insts.push_back(pushThumb1(Tmp));
  if (!IsFlags) {
    Insts.push_back(mrsAPSR(Tmp));
    Insts.push_back(pushThumb1(Tmp));
  }
  loadImmediate32Thumb1(Insts, Tmp, Value);
  if (IsFlags) {
    Insts.push_back(msrAPSR(Tmp));
  } else {
    Insts.push_back(withPred(MCInstBuilder(ARM::tMOVr).addReg(Rd).addReg(Tmp)));
    Insts.push_back(popThumb1(Tmp));
    Insts.push_back(msrAPSR(Tmp));
  }
  Insts.push_back(popThumb1(Tmp));
}

static std::vector<MCInst> setRegToThumb1(MCRegister Reg, const APInt &Value) {
  std::vector<MCInst> Insts;
  const uint32_t Value32 = Value.getZExtValue();
  if (ARM::tGPRRegClass.contains(Reg))
    setLowRegThumb1(Insts, Reg, Value32);
  else if (ARM::hGPRRegClass.contains(Reg) && Reg != ARM::SP && Reg != ARM::PC)
    setRegThroughTmpThumb1(Insts, Reg, Value32);
  else if (Reg == ARM::CPSR) // The flags are the top bits of APSR.
    setRegThroughTmpThumb1(Insts, Reg, Value32);
  return Insts;
}

// readCounterAt with low registers.
static void readCounterAtThumb1(std::vector<MCInst> &Insts, uint64_t Address,
                                uint32_t CounterAddress) {
  const MCRegister Addr = kThumb1CounterAddrReg;
  const MCRegister Value = kThumb1CounterValueReg;
  loadImmediate32Thumb1(Insts, Addr, CounterAddress);
  Insts.push_back(withPred(MCInstBuilder(ARM::t2DSB).addImm(ARM_MB::SY)));
  Insts.push_back(withPred(MCInstBuilder(ARM::t2ISB).addImm(ARM_ISB::SY)));
  Insts.push_back(
      withPred(MCInstBuilder(ARM::tLDRi).addReg(Value).addReg(Addr).addImm(0)));
  loadImmediate32Thumb1(Insts, Addr, Address);
  Insts.push_back(
      withPred(MCInstBuilder(ARM::tSTRi).addReg(Value).addReg(Addr).addImm(0)));
  loadImmediate32Thumb1(Insts, Value, 0);
  // The offset is in words.
  Insts.push_back(
      withPred(MCInstBuilder(ARM::tSTRi).addReg(Value).addReg(Addr).addImm(1)));
}

// Stores the 32-bit Value at Address.
static void writeWordThumb1(std::vector<MCInst> &Insts, uint32_t Address,
                            uint32_t Value) {
  const MCRegister Addr = kThumb1CounterAddrReg;
  const MCRegister Val = kThumb1CounterValueReg;
  loadImmediate32Thumb1(Insts, Addr, Address);
  loadImmediate32Thumb1(Insts, Val, Value);
  Insts.push_back(
      withPred(MCInstBuilder(ARM::tSTRi).addReg(Val).addReg(Addr).addImm(0)));
}

// subs LoopRegister, #1 for a low register. A high one goes through
// kThumb1TmpReg, saved on the stack (pop leaves the flags alone):
//   push {tmp}; mov tmp, LoopRegister; subs tmp, #1; mov LoopRegister, tmp
//   pop {tmp}
// Then "bne TargetMBB" would only reach 256 bytes back, so it is
//   beq <next block>; b TargetMBB
// which reaches 2 KiB.
static void decrementLoopCounterAndJumpThumb1(MachineBasicBlock &MBB,
                                              MachineBasicBlock &TargetMBB,
                                              const MCInstrInfo &MII,
                                              MCRegister LoopRegister) {
  const DebugLoc DL;
  auto SubsOne = [&](MCRegister Reg) {
    BuildMI(&MBB, DL, MII.get(ARM::tSUBi8))
        .addDef(Reg)
        .addReg(ARM::CPSR, RegState::Define)
        .addUse(Reg)
        .addImm(1)
        .addImm(ARMCC::AL)
        .addReg(0);
  };
  auto Mov = [&](MCRegister Dst, MCRegister Src) {
    BuildMI(&MBB, DL, MII.get(ARM::tMOVr))
        .addDef(Dst)
        .addUse(Src)
        .addImm(ARMCC::AL)
        .addReg(0);
  };
  if (ARM::tGPRRegClass.contains(LoopRegister)) {
    SubsOne(LoopRegister);
  } else {
    const MCRegister Tmp = kThumb1TmpReg;
    // The temporary may hold nothing: only the snippet could have set it.
    BuildMI(&MBB, DL, MII.get(ARM::tPUSH))
        .addImm(ARMCC::AL)
        .addReg(0)
        .addReg(Tmp, RegState::Undef);
    Mov(Tmp, LoopRegister);
    SubsOne(Tmp);
    Mov(LoopRegister, Tmp);
    BuildMI(&MBB, DL, MII.get(ARM::tPOP))
        .addImm(ARMCC::AL)
        .addReg(0)
        .addReg(Tmp, RegState::Define);
  }
  // The loop repetitor puts the exit block right after the loop.
  MachineFunction::iterator Next = std::next(MBB.getIterator());
  assert(Next != MBB.getParent()->end() && "no block after the loop");
  BuildMI(&MBB, DL, MII.get(ARM::tBcc))
      .addMBB(&*Next)
      .addImm(ARMCC::EQ)
      .addReg(ARM::CPSR);
  BuildMI(&MBB, DL, MII.get(ARM::tB))
      .addMBB(&TargetMBB)
      .addImm(ARMCC::AL)
      .addReg(0);
}

namespace {

class ExegesisARMTarget : public ExegesisTarget {
public:
  ExegesisARMTarget()
      : ExegesisTarget(ARMCpuPfmCounters, ARM_MC::isOpcodeAvailable) {}

private:
  std::vector<MCInst> setRegTo(const MCSubtargetInfo &STI, MCRegister Reg,
                               const APInt &Value) const override {
    if (isThumb1Only(STI)) {
      std::vector<MCInst> Insts = setRegToThumb1(Reg, Value);
      if (Insts.empty())
        errs() << "setRegTo is not implemented, results will be unreliable\n";
      return Insts;
    }
    std::vector<MCInst> Insts;
    if (ARM::rGPRRegClass.contains(Reg)) {
      loadImmediate32(Insts, Reg, Value.getZExtValue());
      return Insts;
    }
    if (ARM::SPRRegClass.contains(Reg)) {
      loadImmediate32(Insts, kSetupTmpReg, Value.getZExtValue());
      Insts.push_back(withPred(
          MCInstBuilder(ARM::VMOVSR).addReg(Reg).addReg(kSetupTmpReg)));
      return Insts;
    }
    if (Reg >= ARM::D0 && Reg <= ARM::D15) {
      // Through the two aliasing S registers.
      const MCRegister Low = ARM::S0 + 2 * (Reg - ARM::D0);
      const APInt Value64 = Value.zextOrTrunc(64);
      for (unsigned Half = 0; Half < 2; ++Half) {
        loadImmediate32(Insts, kSetupTmpReg,
                        Value64.extractBitsAsZExtValue(32, 32 * Half));
        Insts.push_back(withPred(MCInstBuilder(ARM::VMOVSR)
                                     .addReg(Low + Half)
                                     .addReg(kSetupTmpReg)));
      }
      return Insts;
    }
    if (Reg == ARM::CPSR) {
      // The flags are the top bits of APSR.
      loadImmediate32(Insts, kSetupTmpReg, Value.getZExtValue());
      Insts.push_back(withPred(MCInstBuilder(ARM::t2MSR_M)
                                   .addImm(kAPSRNZCVQMask)
                                   .addReg(kSetupTmpReg)));
      return Insts;
    }
    if (Reg == ARM::FPSCR || Reg == ARM::FPSCR_RM || Reg == ARM::FPSCR_NZCV) {
      // The whole FPSCR, with the value in the field of the register.
      const unsigned Shift =
          Reg == ARM::FPSCR_RM ? 22 : (Reg == ARM::FPSCR_NZCV ? 28 : 0);
      loadImmediate32(Insts, kSetupTmpReg, Value.getZExtValue() << Shift);
      Insts.push_back(withPred(MCInstBuilder(ARM::VMSR).addReg(kSetupTmpReg)));
      return Insts;
    }
    errs() << "setRegTo is not implemented, results will be unreliable\n";
    return {};
  }

  Error
  randomizeTargetMCOperand(const Instruction &Instr, const Variable &Var,
                           MCOperand &AssignedValue,
                           const BitVector &ForbiddenRegs) const override {
    const Operand &Op = Instr.getPrimaryOperand(Var);
    const MCOperandInfo &OpInfo = Op.getExplicitOperandInfo();
    // Unconditional execution: the AL condition code and no CPSR operand.
    if (OpInfo.isPredicate()) {
      AssignedValue = OpInfo.RegClass < 0 ? MCOperand::createImm(ARMCC::AL)
                                          : MCOperand::createReg(0);
      return Error::success();
    }
    if (OpInfo.isOptionalDef()) {
      // The 16-bit Thumb-1 encodings have the flag-setting operand among the
      // definitions (s_cc_out): out of an IT block, where the snippets always
      // are, they set the flags. Otherwise (cc_out), leave the flags alone:
      // the non flag-setting form.
      const bool SetsFlags = Op.getIndex() < Instr.Description.getNumDefs();
      AssignedValue = MCOperand::createReg(SetsFlags ? ARM::CPSR : 0);
      return Error::success();
    }
    return make_error<Failure>(
        Twine("unimplemented operand type ").concat(Twine(OpInfo.OperandType)));
  }

  MCRegister getDefaultLoopCounterRegister(const Triple &) const override {
    return kDefaultLoopCounterReg;
  }

  void decrementLoopCounterAndJump(MachineBasicBlock &MBB,
                                   MachineBasicBlock &TargetMBB,
                                   const MCInstrInfo &MII,
                                   MCRegister LoopRegister) const override {
    if (isThumb1Only(MBB.getParent()->getSubtarget())) {
      decrementLoopCounterAndJumpThumb1(MBB, TargetMBB, MII, LoopRegister);
      return;
    }
    // subs.w LoopRegister, LoopRegister, #1
    BuildMI(&MBB, DebugLoc(), MII.get(ARM::t2SUBri))
        .addDef(LoopRegister)
        .addUse(LoopRegister)
        .addImm(1)
        .addImm(ARMCC::AL)
        .addReg(0)
        .addReg(ARM::CPSR, RegState::Define);
    // bne TargetMBB
    BuildMI(&MBB, DebugLoc(), MII.get(ARM::t2Bcc))
        .addMBB(&TargetMBB)
        .addImm(ARMCC::NE)
        .addReg(ARM::CPSR);
  }

  // Registers that should not be selected for use in snippets: the loop
  // counter, and LR, which holds the return address (tADDhirr and the other
  // high register forms of Thumb-1 accept it).
  const MCPhysReg UnavailableRegisters[2] = {kDefaultLoopCounterReg, ARM::LR};
  ArrayRef<MCPhysReg> getUnavailableRegisters() const override {
    return UnavailableRegisters;
  }

  bool matchesArch(Triple::ArchType Arch) const override {
    return Arch == Triple::thumb || Arch == Triple::thumbeb;
  }

  std::optional<RemoteABI> getRemoteABI() const override {
    // M-profile: "b ." is 0xe7fe. The return address in LR has bit 0 set,
    // otherwise `bx lr` leaves Thumb state and faults, and xPSR.T must be set
    // when the debugger starts the core at the benchmark function.
    return RemoteABI{"r0",
                     "sp",
                     "lr",
                     32,
                     {0xfe, 0xe7},
                     /*LinkRegisterTag=*/1,
                     {{"xpsr", 0x01000000}}};
  }

  // DWT CYCCNT. The first read also enables it (DEMCR.TRCENA and
  // DWT_CTRL.CYCCNTENA): cheap enough to repeat before each run, and it does
  // not depend on the debugger being able to write the System Control Space
  // (QEMU ignores such writes). ARMv6-M and ARMv8-M Baseline have no CYCCNT:
  // the remote target description must give a counter, such as SysTick.
  std::vector<MCInst> readRemoteCycleCounter(const MCSubtargetInfo &STI,
                                             uint64_t Address,
                                             bool Start) const override {
    if (isThumb1Only(STI))
      return {};
    std::vector<MCInst> Insts;
    if (Start) {
      enableFPU(STI, Insts);
      orrWord(Insts, kDEMCR, kDEMCRTraceEnable);
      orrWord(Insts, kDWTCtrl, kDWTCtrlCycCntEnable);
    }
    readCounterAt(Insts, Address, kDWTCycCnt);
    return Insts;
  }

  std::vector<MCInst> readRemoteMemoryCounter(
      const MCSubtargetInfo &STI, uint64_t Address, bool Start,
      uint64_t CounterAddress,
      ArrayRef<std::pair<uint64_t, uint32_t>> Setup) const override {
    std::vector<MCInst> Insts;
    if (isThumb1Only(STI)) {
      if (Start)
        for (auto [Addr, Value] : Setup)
          writeWordThumb1(Insts, Addr, Value);
      readCounterAtThumb1(Insts, Address, CounterAddress);
      return Insts;
    }
    if (Start) {
      enableFPU(STI, Insts);
      for (auto [Addr, Value] : Setup) {
        loadImmediate32(Insts, kCounterAddrReg, Addr);
        loadImmediate32(Insts, kCounterValueReg, Value);
        Insts.push_back(storeWord(kCounterValueReg, kCounterAddrReg));
      }
    }
    readCounterAt(Insts, Address, CounterAddress);
    return Insts;
  }
};

} // namespace

static ExegesisTarget *getTheExegesisARMTarget() {
  static ExegesisARMTarget Target;
  return &Target;
}

void InitializeARMExegesisTarget() {
  ExegesisTarget::registerTarget(getTheExegesisARMTarget());
}

} // namespace exegesis
} // namespace llvm
