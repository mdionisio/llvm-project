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

#include "MCTargetDesc/ARMM4Fetch.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/MCA/CustomBehaviour.h"

namespace llvm {
namespace mca {

// Record the address of the loads of up to 4 bytes as operands of the
// mca::Instruction: base register (PC for a literal), byte offset, 1 if the
// base register is written back, and the index register and its shift for a
// register offset.
class ARMInstrPostProcess : public InstrPostProcess {
public:
  ARMInstrPostProcess(const MCSubtargetInfo &STI, const MCInstrInfo &MCII)
      : InstrPostProcess(STI, MCII) {}

  void postProcessInstruction(Instruction &Inst, const MCInst &MCI) override;
};

class ARMCustomBehaviour : public CustomBehaviour {
  // The instructions are fetched in aligned blocks of 8 bytes, one per cycle,
  // and they can issue in the cycle after. These are source indices.
  static constexpr int M7FetchBytes = 8;
  static constexpr unsigned M7FetchQueueSize = 8;
  unsigned NumFetched = 0;
  unsigned NumAvailable = 0;
  // The first instruction that has not issued yet.
  unsigned NextToIssue = 0;
  // The cycle, and the issue cycle of the recent instructions, by source index.
  static constexpr unsigned M7IssueHistory = 64;
  unsigned Cycle = 0;
  unsigned IssueIndex[M7IssueHistory] = {};
  unsigned IssueCycle[M7IssueHistory] = {};
  // A multiply-accumulate issued in this cycle that does not pair with a
  // following instruction that writes NoPairReg.
  unsigned NoPairIndex = ~0u;
  MCRegister NoPairReg;
  // Offset of the next instruction to fetch from the start of the next block.
  // It is negative if the instruction starts in the previous one.
  int FetchOffset = 0;

  void fetchM7Block();

  unsigned checkM7Hazard(ArrayRef<InstRef> IssuedInst, const InstRef &IR);

  // Return true if the two loads, the first issued in this cycle, use the same
  // 32-bit port of the data TCM.
  bool sameM7DTCMPort(const Instruction &First,
                      const Instruction &Second) const;

  // Return true if Second can issue in the same cycle as First, just before it
  // in program order, on the Cortex-M7. Only used if one of them is an FP
  // instruction.
  bool canPairOnM7(const Instruction &First, const Instruction &Second) const;

  void recordM7Issue(unsigned Index);

  // Return true if the instruction issued in the previous cycle, without
  // another one.
  bool issuedAloneInPreviousCycle(unsigned Index) const;

  // Return an operand of Inst written by a load issued alone in the previous
  // cycle, or no register.
  MCRegister getM7LoadedRegister(unsigned Index, const Instruction &Inst) const;

  // Return true if no instruction in flight delays the operands of Inst.
  bool hasOperandsReady(ArrayRef<InstRef> IssuedInst,
                        const Instruction &Inst) const;

  // Cortex-M4 and M33: the instruction fetch. The branch that closes the loop
  // empties the queue, and the next iteration starts at an aligned word.
  bool IsM4 = false;
  bool IsM33 = false;
  SmallVector<unsigned, 32> M4Offsets;
  unsigned M4Stride = 0;
  bool M4EndsWithBranch = false;
  ARM_MC::M4FetchQueue M4Fetch;
  // The last instruction that passed the fetch check, and when.
  unsigned M4PendingIndex = ~0u;
  unsigned M4PendingCycle = 0;
  // Instructions before this one have issued.
  unsigned M4Retired = 0;
  // The cycle in which the last single-precision VLDR issued: a load or store
  // of a word with base R0 cannot issue in the next one.
  int64_t M4VLDRCycle = -2;

  void initM4();
  int64_t getM4Address(unsigned Index) const;
  void retireM4(unsigned Index, unsigned IssueCycle);
  void cycleStartM4();
  unsigned checkM4Hazard(const InstRef &IR);
  bool foldsM33Branch(unsigned Index) const;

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
