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
  // The instructions are fetched in aligned blocks of 8 bytes, one per cycle,
  // and they can issue in the cycle after. These are source indices.
  static constexpr int M7FetchBytes = 8;
  static constexpr unsigned M7FetchQueueSize = 8;
  unsigned NumFetched = 0;
  unsigned NumAvailable = 0;
  // The first instruction that has not issued yet.
  unsigned NextToIssue = 0;
  // Offset of the next instruction to fetch from the start of the next block.
  // It is negative if the instruction starts in the previous one.
  int FetchOffset = 0;

  void fetchM7Block();

  unsigned checkM7Hazard(ArrayRef<InstRef> IssuedInst, const InstRef &IR);

  // Return true if Second can issue in the same cycle as First, just before it
  // in program order, on the Cortex-M7. Only used if one of them is an FP
  // instruction.
  bool canPairOnM7(const Instruction &First, const Instruction &Second) const;

  // Return true if no instruction in flight delays the operands of Inst.
  bool hasOperandsReady(ArrayRef<InstRef> IssuedInst,
                        const Instruction &Inst) const;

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
