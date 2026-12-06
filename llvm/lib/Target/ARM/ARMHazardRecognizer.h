//===-- ARMHazardRecognizer.h - ARM Hazard Recognizers ----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines hazard recognizers for scheduling ARM functions.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TARGET_ARM_ARMHAZARDRECOGNIZER_H
#define LLVM_LIB_TARGET_ARM_ARMHAZARDRECOGNIZER_H

#include "ARMBaseInstrInfo.h"
#include "llvm/ADT/BitmaskEnum.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/CodeGen/ScheduleHazardRecognizer.h"
#include "llvm/CodeGen/TargetSchedule.h"
#include "llvm/Support/DataTypes.h"
#include <initializer_list>

namespace llvm {

class DataLayout;
class MachineFunction;
class MachineInstr;
class ScheduleDAG;

// Hazards related to FP MLx instructions
class ARMHazardRecognizerFPMLx : public ScheduleHazardRecognizer {
  MachineInstr *LastMI = nullptr;
  unsigned FpMLxStalls = 0;

public:
  ARMHazardRecognizerFPMLx() { MaxLookAhead = 1; }

  HazardType getHazardType(SUnit *SU, int Stalls) override;
  void Reset() override;
  void EmitInstruction(SUnit *SU) override;
  void AdvanceCycle() override;
  void RecedeCycle() override;
};

// Hazards related to bank conflicts
class ARMBankConflictHazardRecognizer : public ScheduleHazardRecognizer {
  SmallVector<MachineInstr *, 8> Accesses;
  const MachineFunction &MF;
  const DataLayout &DL;
  int64_t DataMask;
  bool AssumeITCMBankConflict;

public:
  ARMBankConflictHazardRecognizer(const ScheduleDAG *DAG, int64_t DDM,
                                  bool ABC);
  ARMBankConflictHazardRecognizer(const MachineFunction &MF, int64_t DDM,
                                  bool ABC);
  HazardType getHazardType(SUnit *SU, int Stalls) override;
  void Reset() override;
  void EmitInstruction(SUnit *SU) override;
  // For code that is already scheduled.
  unsigned PreEmitNoops(MachineInstr *MI) override;
  void EmitInstruction(MachineInstr *MI) override;
  void AdvanceCycle() override;
  void RecedeCycle() override;

private:
  inline HazardType CheckOffsets(unsigned O0, unsigned O1);
  HazardType checkLoad(MachineInstr &L0);
};

// Cortex-M7: after a single-precision multiply-accumulate, the other FP
// instructions wait until it is almost complete, unless they issue in the same
// cycle or go through the multiplier. Group the multiply-accumulates, so that
// this happens once per group.
class ARMM7FPMACHazardRecognizer : public ScheduleHazardRecognizer {
  // Null for code that is already scheduled.
  const ScheduleDAG *DAG;
  // For code that is already scheduled.
  TargetSchedModel SchedModelStorage;
  const TargetSchedModel *SchedModel = nullptr;
  unsigned NumIssued = 0;
  unsigned Cycle = 0;
  // Cycles to wait for the multiply-accumulates of the previous cycles.
  unsigned Wait = 0;
  // Whether a multiply-accumulate was issued in the current cycle.
  bool IssuedMAC = false;
  // The results of the multiply-accumulates issued in this cycle, and of the
  // ones issued in the previous cycles with their cycle.
  SmallVector<Register, 4> CurrentMACDefs;
  SmallVector<std::pair<Register, unsigned>, 8> MACDefs;
  // The results of the multiply-accumulates that the instructions still wait
  // for.
  SmallVector<Register, 8> waitedMACDefs() const;
  // The instructions issued in the current and in the previous cycle.
  SmallVector<const MachineInstr *, 2> Current, Previous;
  // Set if a multiply-accumulate issued first in the current cycle does not
  // pair with a following instruction that writes this register.
  Register NoPairReg;
  // For code that is already scheduled: the last write of each register unit
  // and its cycle, to know whether the operands of an instruction are ready.
  struct LastDef {
    const MachineInstr *MI;
    unsigned OpIdx;
    unsigned Cycle;
  };
  DenseMap<unsigned, LastDef> Defs;

public:
  ARMM7FPMACHazardRecognizer(const ScheduleDAG *DAG) : DAG(DAG) {
    MaxLookAhead = 1;
  }
  // For code that is already scheduled.
  ARMM7FPMACHazardRecognizer(const TargetSubtargetInfo &STI) : DAG(nullptr) {
    SchedModelStorage.init(&STI);
    SchedModel = &SchedModelStorage;
    MaxLookAhead = 1;
  }

  HazardType getHazardType(SUnit *SU, int Stalls) override;
  void Reset() override;
  void EmitInstruction(SUnit *SU) override;
  // For code that is already scheduled.
  unsigned PreEmitNoops(MachineInstr *MI) override;
  void EmitInstruction(MachineInstr *MI) override;
  void AdvanceCycle() override;
  void RecedeCycle() override;

private:
  bool canScheduleMACBefore(const SUnit &SU) const;
  bool canPair(const MachineInstr &First, const MachineInstr &Second) const;
  Register getLoadedRegister(const MachineInstr &MI) const;
  bool breaksPair(const MachineInstr &MI) const;
  static bool writesAny(const MachineInstr &MI, ArrayRef<Register> Regs);
  bool hasOperandsReady(const MachineInstr &MI) const;
};

// Cortex-M4: a load or store of one word or less with base R0 issues a cycle
// later when a single-precision VLDR was issued in the previous cycle (see
// ARM_MC::getM4SingleAccessBaseIdx). Measured on a STM32L496; llvm-mca applies
// the same rule.
class ARMM4VLDRBaseHazardRecognizer : public ScheduleHazardRecognizer {
  // A VLDR was issued in the current cycle, in the previous one.
  bool CurrentVLDR = false, PreviousVLDR = false;

  bool waits(const MachineInstr &MI) const;
  static bool isVLDR(const MachineInstr &MI);

public:
  ARMM4VLDRBaseHazardRecognizer() { MaxLookAhead = 1; }

  HazardType getHazardType(SUnit *SU, int Stalls) override;
  void Reset() override { CurrentVLDR = PreviousVLDR = false; }
  void EmitInstruction(SUnit *SU) override;
  // For code that is already scheduled.
  unsigned PreEmitNoops(MachineInstr *MI) override;
  void EmitInstruction(MachineInstr *MI) override;
  void AdvanceCycle() override {
    PreviousVLDR = CurrentVLDR;
    CurrentVLDR = false;
  }
  void RecedeCycle() override {
    CurrentVLDR = PreviousVLDR;
    PreviousVLDR = false;
  }
};

} // end namespace llvm

#endif
