//===-- ARMCustomBehaviour.h - ARM Custom Behaviour for MCA -----*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
/// \file
/// This file defines the ARMCustomBehaviour class, which inherits from
/// CustomBehaviour. It is used by llvm-mca for the hazards that the scheduling
/// model cannot express.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TARGET_ARM_MCA_ARMCUSTOMBEHAVIOUR_H
#define LLVM_LIB_TARGET_ARM_MCA_ARMCUSTOMBEHAVIOUR_H

#include "llvm/MCA/CustomBehaviour.h"

namespace llvm {
namespace mca {

class ARMCustomBehaviour : public CustomBehaviour {
  // The cycle and the issue cycle of the recent instructions, by index.
  static constexpr unsigned M7IssueHistory = 64;
  unsigned Cycle = 0;
  unsigned IssueIndex[M7IssueHistory] = {};
  unsigned IssueCycle[M7IssueHistory] = {};
  // A multiply-accumulate fed by a lone load, which does not pair with the
  // following instruction that writes NoPairReg.
  unsigned NoPairIndex = ~0u;
  MCRegister NoPairReg;

  unsigned checkM7Hazard(ArrayRef<InstRef> IssuedInst, const InstRef &IR);

  void recordM7Issue(unsigned Index);

  // Return true if the instruction at Index issued alone in the previous
  // cycle.
  bool issuedAloneInPreviousCycle(unsigned Index) const;

  // Return the register read by Inst, at Index, that was written by a load
  // issued alone in the previous cycle.
  MCRegister getM7LoadedRegister(unsigned Index, const Instruction &Inst) const;

  // Return true if the operands of Inst are ready in this cycle.
  bool hasOperandsReady(ArrayRef<InstRef> IssuedInst,
                        const Instruction &Inst) const;

  // Return true if Second can issue in the same cycle as First, just before it
  // in program order, on the Cortex-M7. Only used if one of them is an FP
  // instruction.
  bool canPairOnM7(const Instruction &First, const Instruction &Second) const;

public:
  ARMCustomBehaviour(const MCSubtargetInfo &STI, const mca::SourceMgr &SrcMgr,
                     const MCInstrInfo &MCII)
      : CustomBehaviour(STI, SrcMgr, MCII) {}

  void cycleStart() override;
  unsigned checkCustomHazard(ArrayRef<InstRef> IssuedInst,
                             const InstRef &IR) override;
};

} // namespace mca
} // namespace llvm

#endif
