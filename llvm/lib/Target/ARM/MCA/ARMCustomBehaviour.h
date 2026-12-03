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
  unsigned checkM7Hazard(ArrayRef<InstRef> IssuedInst, const InstRef &IR);

  // Return true if Second can issue in the same cycle as First, just before it
  // in program order, on the Cortex-M7. Only used if one of them is an FP
  // instruction.
  bool canPairOnM7(const Instruction &First, const Instruction &Second) const;

public:
  ARMCustomBehaviour(const MCSubtargetInfo &STI, const mca::SourceMgr &SrcMgr,
                     const MCInstrInfo &MCII)
      : CustomBehaviour(STI, SrcMgr, MCII) {}

  unsigned checkCustomHazard(ArrayRef<InstRef> IssuedInst,
                             const InstRef &IR) override;
};

} // namespace mca
} // namespace llvm

#endif
