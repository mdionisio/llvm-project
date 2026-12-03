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
  return true;
}

// After a multiply-accumulate, the other FP instructions wait until it is
// almost complete, unless they issue in the same cycle or go through the
// multiplier. After a single-precision one, the instructions that do not go
// through the FP pipeline (loads, stores and moves) only wait if they cannot be
// paired at all, if they are the second instruction of a pair, or if they are
// paired with another FP instruction. The two instructions of a pair issue
// together, so both wait.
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

  // The second instruction of a pair has been checked with the first one.
  if (any_of(IssuedInst, IssuedInThisCycle))
    return 0;

  // Whether an instruction of the pair waits, after a single-precision and
  // after a double-precision multiply-accumulate.
  auto WaitsForDP = [](const MCInstrDesc &D) {
    return ARM_MC::isM7FP(D) && !ARM_MC::isM7FPMACDP(D.getOpcode());
  };
  bool WaitsDP = WaitsForDP(Desc);
  bool Waits = ARM_MC::waitsForM7FPMAC(Desc) &&
               (ARM_MC::usesM7FPPipeline(Desc) ||
                (Inst.getBeginGroup() && Inst.getEndGroup()));

  ArrayRef<SourceMgr::UniqueInst> Code = SrcMgr.getInstructions();
  const Instruction &Next = *Code[(IR.getSourceIndex() + 1) % Code.size()];
  const MCInstrDesc &NextDesc = MCII.get(Next.getOpcode());
  if (ARM_MC::isM7FP(NextDesc) && canPairOnM7(Inst, Next)) {
    WaitsDP |= WaitsForDP(NextDesc);
    Waits |= ARM_MC::waitsForM7FPMAC(NextDesc) || ARM_MC::waitsForM7FPMAC(Desc);
  }

  unsigned Wait = 0;
  for (const InstRef &Issued : IssuedInst) {
    unsigned Opcode = Issued.getInstruction()->getOpcode(), MACWait = 0;
    if (Waits && ARM_MC::isM7FPMAC(Opcode))
      MACWait = ARM_MC::M7FPMACWait;
    else if (WaitsDP && ARM_MC::isM7FPMACDP(Opcode))
      MACWait = ARM_MC::M7FPMACWaitDP;
    if (ElapsedCycles(Issued) < MACWait)
      Wait = std::max(Wait, MACWait - ElapsedCycles(Issued));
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
