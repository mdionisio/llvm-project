//===-- ARMCustomBehaviour.cpp - ARM Custom Behaviour for MCA ---*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
/// \file
/// This file implements methods from the ARMCustomBehaviour class.
//
//===----------------------------------------------------------------------===//

#include "ARMCustomBehaviour.h"
#include "MCTargetDesc/ARMMCTargetDesc.h"
#include "TargetInfo/ARMTargetInfo.h"
#include "llvm/MC/TargetRegistry.h"

namespace llvm {
namespace mca {

// Return true if Inst writes Reg.
static bool writes(const Instruction &Inst, MCRegister Reg) {
  return any_of(Inst.getDefs(),
                [&](const WriteState &D) { return D.getRegisterID() == Reg; });
}

// Return true if First is a multiply-accumulate and Second writes its result
// without reading it: measured on the board, it does not issue in the same
// cycle and waits for the multiply-accumulate.
static bool writesMACResult(const Instruction &First,
                            const Instruction &Second) {
  if (!ARM_MC::isM7FPMAC(First.getOpcode()))
    return false;
  return any_of(First.getDefs(), [&](const WriteState &D) {
    MCRegister Reg = D.getRegisterID();
    return Reg && writes(Second, Reg) &&
           none_of(Second.getUses(), [&](const ReadState &U) {
             return U.getRegisterID() == Reg;
           });
  });
}

void ARMCustomBehaviour::cycleStart() { ++Cycle; }

void ARMCustomBehaviour::recordM7Issue(unsigned Index) {
  IssueIndex[Index % M7IssueHistory] = Index;
  IssueCycle[Index % M7IssueHistory] = Cycle;
}

bool ARMCustomBehaviour::issuedAloneInPreviousCycle(unsigned Index) const {
  auto IssuedIn = [&](unsigned I, unsigned C) {
    return IssueIndex[I % M7IssueHistory] == I &&
           IssueCycle[I % M7IssueHistory] == C;
  };
  return Cycle && IssuedIn(Index, Cycle - 1) &&
         !IssuedIn(Index + 1, Cycle - 1) &&
         !(Index && IssuedIn(Index - 1, Cycle - 1));
}

MCRegister
ARMCustomBehaviour::getM7LoadedRegister(unsigned Index,
                                        const Instruction &Inst) const {
  ArrayRef<SourceMgr::UniqueInst> Code = SrcMgr.getInstructions();
  for (const ReadState &Use : Inst.getUses()) {
    MCRegister Reg = Use.getRegisterID();
    if (!Reg)
      continue;
    // The last writer of the register, if it is recent.
    for (unsigned K = 1; K <= 8 && K <= Index; ++K) {
      const Instruction &Def = *Code[(Index - K) % Code.size()];
      if (!writes(Def, Reg))
        continue;
      if (MCII.get(Def.getOpcode()).mayLoad() &&
          issuedAloneInPreviousCycle(Index - K))
        return Reg;
      break;
    }
  }
  return MCRegister();
}

bool ARMCustomBehaviour::canPairOnM7(const Instruction &First,
                                     const Instruction &Second) const {
  if (First.getEndGroup() || Second.getBeginGroup() ||
      First.getNumMicroOps() + Second.getNumMicroOps() > 2)
    return false;

  const MCInstrDesc &FirstDesc = MCII.get(First.getOpcode());
  const MCInstrDesc &SecondDesc = MCII.get(Second.getOpcode());
  // There is one FP pipeline and one store per cycle.
  if (ARM_MC::usesM7FPPipeline(FirstDesc) &&
      ARM_MC::usesM7FPPipeline(SecondDesc))
    return false;
  if (FirstDesc.mayStore() && SecondDesc.mayStore())
    return false;

  // Second must not read a result of First.
  for (const WriteState &Def : First.getDefs())
    for (const ReadState &Use : Second.getUses())
      if (Def.getRegisterID() && Def.getRegisterID() == Use.getRegisterID())
        return false;
  // Nor write the result of a multiply-accumulate.
  return !writesMACResult(First, Second);
}

bool ARMCustomBehaviour::hasOperandsReady(ArrayRef<InstRef> IssuedInst,
                                          const Instruction &Inst) const {
  const MCSchedModel &SM = STI.getSchedModel();
  for (const ReadState &Use : Inst.getUses()) {
    if (!Use.getRegisterID())
      continue;

    // Find the last write of the register that is still in flight. IssuedInst
    // is not in program order.
    const WriteState *LastDef = nullptr;
    unsigned LastIndex = 0;
    for (const InstRef &Issued : IssuedInst)
      for (const WriteState &Def : Issued.getInstruction()->getDefs())
        if (Def.getRegisterID() == Use.getRegisterID() &&
            (!LastDef || Issued.getSourceIndex() > LastIndex)) {
          LastDef = &Def;
          LastIndex = Issued.getSourceIndex();
        }
    if (!LastDef)
      continue;

    const ReadDescriptor &RD = Use.getDescriptor();
    int ReadAdvance =
        STI.getReadAdvanceCycles(SM.getSchedClassDesc(RD.SchedClassID),
                                 RD.UseIndex, LastDef->getWriteResourceID());
    if (LastDef->getCyclesLeft() > ReadAdvance)
      return false;
  }
  return true;
}

// After a multiply-accumulate, the other FP instructions wait until it is
// almost complete, unless they issue in the same cycle or go through the
// multiplier. After a single-precision one, the instructions that do not go
// through the FP pipeline (loads, stores and moves) only wait if they cannot be
// paired at all, if they are the second instruction of a pair, or if they are
// paired with another FP instruction. The two instructions of a pair issue
// together, so both wait. An instruction whose operands are not ready does not
// form a pair: the previous one issues alone.
unsigned ARMCustomBehaviour::checkM7Hazard(ArrayRef<InstRef> IssuedInst,
                                           const InstRef &IR) {
  const Instruction &Inst = *IR.getInstruction();
  const MCInstrDesc &Desc = MCII.get(Inst.getOpcode());

  auto ElapsedCycles = [](const InstRef &Issued) {
    const Instruction &I = *Issued.getInstruction();
    return I.getLatency() - I.getCyclesLeft();
  };
  auto IssuedInThisCycle = [&](const InstRef &Issued) {
    return !ElapsedCycles(Issued);
  };

  // Divisions and double-precision multiplications stall the pipeline.
  for (const InstRef &Issued : IssuedInst) {
    const Instruction &I = *Issued.getInstruction();
    unsigned Stall = ARM_MC::getM7StallCycles(I.getOpcode(), I.getLatency());
    if (unsigned Elapsed = ElapsedCycles(Issued); Elapsed && Elapsed < Stall)
      return Stall - Elapsed;
  }

  // The second instruction of a pair has been checked with the first one,
  // except for the instructions that cannot follow it in the same cycle.
  if (any_of(IssuedInst, IssuedInThisCycle)) {
    for (const InstRef &Issued : IssuedInst)
      if (IssuedInThisCycle(Issued) &&
          (writesMACResult(*Issued.getInstruction(), Inst) ||
           (Issued.getSourceIndex() == NoPairIndex && writes(Inst, NoPairReg))))
        return 1;
    recordM7Issue(IR.getSourceIndex());
    return 0;
  }

  // Whether an instruction of the pair waits, after a single-precision and
  // after a double-precision multiply-accumulate.
  auto WaitsForDP = [](const MCInstrDesc &D) {
    return ARM_MC::isM7FP(D) && !ARM_MC::isM7FPMACDP(D.getOpcode());
  };
  bool WaitsDP = WaitsForDP(Desc);
  bool Waits = ARM_MC::waitsForM7FPMAC(Desc) &&
               (ARM_MC::usesM7FPPipeline(Desc) ||
                (Inst.getBeginGroup() && Inst.getEndGroup()));

  // A multiply-accumulate that receives the result of a load issued alone in
  // the previous cycle does not pair with the next instruction if it writes the
  // same register, usually the next load. Measured on an STM32F767, such a
  // sequence of VLDR and VFMA issues one instruction per cycle, without waiting
  // for the multiply-accumulates, instead of one pair every 4 cycles.
  MCRegister LoadedReg;
  if (ARM_MC::isM7FPMAC(Inst.getOpcode()))
    LoadedReg = getM7LoadedRegister(IR.getSourceIndex(), Inst);

  ArrayRef<SourceMgr::UniqueInst> Code = SrcMgr.getInstructions();
  const Instruction &Next = *Code[(IR.getSourceIndex() + 1) % Code.size()];
  const MCInstrDesc &NextDesc = MCII.get(Next.getOpcode());
  if (!(LoadedReg && writes(Next, LoadedReg)) && ARM_MC::isM7FP(NextDesc) &&
      canPairOnM7(Inst, Next) && hasOperandsReady(IssuedInst, Next)) {
    WaitsDP |= WaitsForDP(NextDesc);
    Waits |= ARM_MC::waitsForM7FPMAC(NextDesc) || ARM_MC::waitsForM7FPMAC(Desc);
  }

  unsigned Wait = 0;
  for (const InstRef &Issued : IssuedInst) {
    unsigned Opcode = Issued.getInstruction()->getOpcode(), MACWait = 0;
    // An instruction that writes the result of a multiply-accumulate waits for
    // it too.
    if ((Waits || writesMACResult(*Issued.getInstruction(), Inst)) &&
        ARM_MC::isM7FPMAC(Opcode))
      MACWait = ARM_MC::M7FPMACWait;
    else if (WaitsDP && ARM_MC::isM7FPMACDP(Opcode))
      MACWait = ARM_MC::M7FPMACWaitDP;
    if (ElapsedCycles(Issued) < MACWait)
      Wait = std::max(Wait, MACWait - ElapsedCycles(Issued));
  }
  if (!Wait) {
    if (LoadedReg) {
      NoPairIndex = IR.getSourceIndex();
      NoPairReg = LoadedReg;
    }
    recordM7Issue(IR.getSourceIndex());
  }
  return Wait;
}

unsigned ARMCustomBehaviour::checkCustomHazard(ArrayRef<InstRef> IssuedInst,
                                               const InstRef &IR) {
  if (STI.hasFeature(ARM::ProcM7))
    return checkM7Hazard(IssuedInst, IR);
  return 0;
}

} // namespace mca
} // namespace llvm

using namespace llvm;
using namespace mca;

static CustomBehaviour *createARMCustomBehaviour(const MCSubtargetInfo &STI,
                                                 const mca::SourceMgr &SrcMgr,
                                                 const MCInstrInfo &MCII) {
  return new ARMCustomBehaviour(STI, SrcMgr, MCII);
}

/// Extern function to initialize the targets for the ARM backend

extern "C" LLVM_C_ABI void LLVMInitializeARMTargetMCA() {
  for (Target *T : {&getTheARMLETarget(), &getTheARMBETarget(),
                    &getTheThumbLETarget(), &getTheThumbBETarget()})
    TargetRegistry::RegisterCustomBehaviour(*T, createARMCustomBehaviour);
}
