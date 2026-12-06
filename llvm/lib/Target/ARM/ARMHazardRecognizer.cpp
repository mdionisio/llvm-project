//===-- ARMHazardRecognizer.cpp - ARM postra hazard recognizer ------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "ARMHazardRecognizer.h"
#include "ARM.h"
#include "ARMBaseInstrInfo.h"
#include "ARMSubtarget.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/Analysis/ValueTracking.h"
#include "llvm/CodeGen/MachineFrameInfo.h"
#include "llvm/CodeGen/MachineInstr.h"
#include "llvm/CodeGen/ScheduleDAG.h"
#include "llvm/CodeGen/TargetRegisterInfo.h"
#include "llvm/Support/CommandLine.h"

using namespace llvm;

static cl::opt<int> DataBankMask("arm-data-bank-mask", cl::init(-1),
                                 cl::Hidden);
static cl::opt<bool> AssumeITCMConflict("arm-assume-itcm-bankconflict",
                                        cl::init(false), cl::Hidden);

static bool hasRAWHazard(MachineInstr *DefMI, MachineInstr *MI,
                         const TargetRegisterInfo &TRI) {
  // FIXME: Detect integer instructions properly.
  const MCInstrDesc &MCID = MI->getDesc();
  unsigned Domain = MCID.TSFlags & ARMII::DomainMask;
  if (MI->mayStore())
    return false;
  unsigned Opcode = MCID.getOpcode();
  if (Opcode == ARM::VMOVRS || Opcode == ARM::VMOVRRD)
    return false;
  if ((Domain & ARMII::DomainVFP) || (Domain & ARMII::DomainNEON))
    return MI->readsRegister(DefMI->getOperand(0).getReg(), &TRI);
  return false;
}

ScheduleHazardRecognizer::HazardType
ARMHazardRecognizerFPMLx::getHazardType(SUnit *SU, int Stalls) {
  assert(Stalls == 0 && "ARM hazards don't support scoreboard lookahead");

  MachineInstr *MI = SU->getInstr();

  if (!MI->isDebugInstr()) {
    // Look for special VMLA / VMLS hazards. A VMUL / VADD / VSUB following
    // a VMLA / VMLS will cause 4 cycle stall.
    const MCInstrDesc &MCID = MI->getDesc();
    if (LastMI && (MCID.TSFlags & ARMII::DomainMask) != ARMII::DomainGeneral) {
      MachineInstr *DefMI = LastMI;
      const MCInstrDesc &LastMCID = LastMI->getDesc();
      const MachineFunction *MF = MI->getParent()->getParent();
      const ARMBaseInstrInfo &TII = *static_cast<const ARMBaseInstrInfo *>(
                                        MF->getSubtarget().getInstrInfo());

      // Skip over one non-VFP / NEON instruction.
      if (!LastMI->isBarrier() &&
          !(TII.getSubtarget().hasMuxedUnits() && LastMI->mayLoadOrStore()) &&
          (LastMCID.TSFlags & ARMII::DomainMask) == ARMII::DomainGeneral) {
        MachineBasicBlock::iterator I = LastMI;
        if (I != LastMI->getParent()->begin()) {
          I = std::prev(I);
          DefMI = &*I;
        }
      }

      if (TII.isFpMLxInstruction(DefMI->getOpcode()) &&
          (TII.canCauseFpMLxStall(MI->getOpcode()) ||
           hasRAWHazard(DefMI, MI, TII.getRegisterInfo()))) {
        // Try to schedule another instruction for the next 4 cycles.
        if (FpMLxStalls == 0)
          FpMLxStalls = 4;
        return Hazard;
      }
    }
  }
  return NoHazard;
}

void ARMHazardRecognizerFPMLx::Reset() {
  LastMI = nullptr;
  FpMLxStalls = 0;
}

void ARMHazardRecognizerFPMLx::EmitInstruction(SUnit *SU) {
  MachineInstr *MI = SU->getInstr();
  if (!MI->isDebugInstr()) {
    LastMI = MI;
    FpMLxStalls = 0;
  }
}

void ARMHazardRecognizerFPMLx::AdvanceCycle() {
  if (FpMLxStalls && --FpMLxStalls == 0)
    // Stalled for 4 cycles but still can't schedule any other instructions.
    LastMI = nullptr;
}

void ARMHazardRecognizerFPMLx::RecedeCycle() {
  llvm_unreachable("reverse ARM hazard checking unsupported");
}

///////// Bank conflicts handled as hazards //////////////

static bool getBaseOffset(const MachineInstr &MI, const MachineOperand *&BaseOp,
                          int64_t &Offset) {

  uint64_t TSFlags = MI.getDesc().TSFlags;
  unsigned AddrMode = (TSFlags & ARMII::AddrModeMask);
  unsigned IndexMode =
      (TSFlags & ARMII::IndexModeMask) >> ARMII::IndexModeShift;

  // Address mode tells us what we want to know about operands for T2
  // instructions (but not size).  It tells us size (but not about operands)
  // for T1 instructions.
  switch (AddrMode) {
  default:
    return false;
  case ARMII::AddrModeT2_i8:
    // t2LDRBT, t2LDRB_POST, t2LDRB_PRE, t2LDRBi8,
    // t2LDRHT, t2LDRH_POST, t2LDRH_PRE, t2LDRHi8,
    // t2LDRSBT, t2LDRSB_POST, t2LDRSB_PRE, t2LDRSBi8,
    // t2LDRSHT, t2LDRSH_POST, t2LDRSH_PRE, t2LDRSHi8,
    // t2LDRT, t2LDR_POST, t2LDR_PRE, t2LDRi8
    BaseOp = &MI.getOperand(1);
    Offset = (IndexMode == ARMII::IndexModePost)
                 ? 0
                 : (IndexMode == ARMII::IndexModePre ||
                    IndexMode == ARMII::IndexModeUpd)
                       ? MI.getOperand(3).getImm()
                       : MI.getOperand(2).getImm();
    return true;
  case ARMII::AddrModeT2_i12:
    // t2LDRBi12, t2LDRHi12
    // t2LDRSBi12, t2LDRSHi12
    // t2LDRi12
    BaseOp = &MI.getOperand(1);
    Offset = MI.getOperand(2).getImm();
    return true;
  case ARMII::AddrModeT2_i8s4:
    // t2LDRD_POST, t2LDRD_PRE, t2LDRDi8
    BaseOp = &MI.getOperand(2);
    Offset = (IndexMode == ARMII::IndexModePost)
                 ? 0
                 : (IndexMode == ARMII::IndexModePre ||
                    IndexMode == ARMII::IndexModeUpd)
                       ? MI.getOperand(4).getImm()
                       : MI.getOperand(3).getImm();
    return true;
  case ARMII::AddrModeT1_1:
    // tLDRBi, tLDRBr (watch out!), TLDRSB
  case ARMII::AddrModeT1_2:
    // tLDRHi, tLDRHr (watch out!), TLDRSH
  case ARMII::AddrModeT1_4:
    // tLDRi, tLDRr (watch out!)
    BaseOp = &MI.getOperand(1);
    Offset = MI.getOperand(2).isImm() ? MI.getOperand(2).getImm() : 0;
    return MI.getOperand(2).isImm();
  }
  return false;
}

ARMBankConflictHazardRecognizer::ARMBankConflictHazardRecognizer(
    const ScheduleDAG *DAG, int64_t CPUBankMask, bool CPUAssumeITCMConflict)
    : MF(DAG->MF), DL(DAG->MF.getDataLayout()),
      DataMask(DataBankMask.getNumOccurrences() ? int64_t(DataBankMask)
                                                : CPUBankMask),
      AssumeITCMBankConflict(AssumeITCMConflict.getNumOccurrences()
                                 ? AssumeITCMConflict
                                 : CPUAssumeITCMConflict) {
  MaxLookAhead = 1;
}

ScheduleHazardRecognizer::HazardType
ARMBankConflictHazardRecognizer::CheckOffsets(unsigned O0, unsigned O1) {
  return (((O0 ^ O1) & DataMask) != 0) ? NoHazard : Hazard;
}

ARMBankConflictHazardRecognizer::ARMBankConflictHazardRecognizer(
    const MachineFunction &MF, int64_t CPUBankMask, bool CPUAssumeITCMConflict)
    : MF(MF), DL(MF.getDataLayout()),
      DataMask(DataBankMask.getNumOccurrences() ? int64_t(DataBankMask)
                                                : CPUBankMask),
      AssumeITCMBankConflict(AssumeITCMConflict.getNumOccurrences()
                                 ? AssumeITCMConflict
                                 : CPUAssumeITCMConflict) {
  MaxLookAhead = 1;
}

ScheduleHazardRecognizer::HazardType
ARMBankConflictHazardRecognizer::getHazardType(SUnit *SU, int Stalls) {
  return checkLoad(*SU->getInstr());
}

unsigned ARMBankConflictHazardRecognizer::PreEmitNoops(MachineInstr *MI) {
  return checkLoad(*MI) == Hazard ? 1 : 0;
}

ScheduleHazardRecognizer::HazardType
ARMBankConflictHazardRecognizer::checkLoad(MachineInstr &L0) {
  if (!L0.mayLoad() || L0.mayStore() || L0.getNumMemOperands() != 1)
    return NoHazard;

  auto MO0 = *L0.memoperands().begin();
  auto BaseVal0 = MO0->getValue();
  auto BasePseudoVal0 = MO0->getPseudoValue();
  int64_t Offset0 = 0;

  if (!MO0->getSize().hasValue() || MO0->getSize().getValue() > 4)
    return NoHazard;

  const MachineOperand *Base0 = nullptr;
  int64_t BaseOffset0 = 0;
  bool HasBase0 = getBaseOffset(L0, Base0, BaseOffset0);
  bool IsLiteral0 = BasePseudoVal0 && BasePseudoVal0->isConstantPool();

  // The loads are assumed to use the same bank unless they are known not to.
  // Loads from unrelated addresses usually read arrays that are aligned to 8
  // bytes, at the same offset.
  for (auto L1 : Accesses) {
    auto MO1 = *L1->memoperands().begin();
    auto BaseVal1 = MO1->getValue();
    auto BasePseudoVal1 = MO1->getPseudoValue();
    int64_t Offset1 = 0;

    // Constant pools (likely in ITCM, which has one bank) and data.
    bool IsLiteral1 = BasePseudoVal1 && BasePseudoVal1->isConstantPool();
    if (IsLiteral0 != IsLiteral1)
      continue;
    if (IsLiteral0) {
      if (AssumeITCMBankConflict)
        return Hazard;
      continue;
    }

    // Pointers to the same object
    if (BaseVal0 && BaseVal1) {
      const Value *Ptr0, *Ptr1;
      Ptr0 = GetPointerBaseWithConstantOffset(BaseVal0, Offset0, DL, true);
      Ptr1 = GetPointerBaseWithConstantOffset(BaseVal1, Offset1, DL, true);
      if (Ptr0 == Ptr1 && Ptr0) {
        if (CheckOffsets(Offset0, Offset1) == Hazard)
          return Hazard;
        continue;
      }
    }

    if (BasePseudoVal0 && BasePseudoVal1 &&
        BasePseudoVal0->kind() == BasePseudoVal1->kind() &&
        BasePseudoVal0->kind() == PseudoSourceValue::FixedStack) {
      // Spills/fills
      auto FS0 = cast<FixedStackPseudoSourceValue>(BasePseudoVal0);
      auto FS1 = cast<FixedStackPseudoSourceValue>(BasePseudoVal1);
      Offset0 = MF.getFrameInfo().getObjectOffset(FS0->getFrameIndex());
      Offset1 = MF.getFrameInfo().getObjectOffset(FS1->getFrameIndex());
      if (CheckOffsets(Offset0, Offset1) == Hazard)
        return Hazard;
      continue;
    }

    // The same base register, not changed by the first load, such as SP for
    // different objects in the stack frame.
    const MachineOperand *Base1;
    int64_t BaseOffset1;
    if (HasBase0 && getBaseOffset(*L1, Base1, BaseOffset1) &&
        Base0->getReg() == Base1->getReg() &&
        !L1->modifiesRegister(Base1->getReg(), nullptr)) {
      if (CheckOffsets(BaseOffset0, BaseOffset1) == Hazard)
        return Hazard;
      continue;
    }

    return Hazard;
  }

  return NoHazard;
}

void ARMBankConflictHazardRecognizer::Reset() { Accesses.clear(); }

void ARMBankConflictHazardRecognizer::EmitInstruction(SUnit *SU) {
  EmitInstruction(SU->getInstr());
}

void ARMBankConflictHazardRecognizer::EmitInstruction(MachineInstr *MIP) {
  MachineInstr &MI = *MIP;
  if (!MI.mayLoad() || MI.mayStore() || MI.getNumMemOperands() != 1)
    return;

  auto MO = *MI.memoperands().begin();
  LocationSize Size1 = MO->getSize();
  if (Size1.hasValue() && Size1.getValue() > 4)
    return;
  Accesses.push_back(&MI);
}

void ARMBankConflictHazardRecognizer::AdvanceCycle() { Accesses.clear(); }

void ARMBankConflictHazardRecognizer::RecedeCycle() { Accesses.clear(); }

///////// Cortex-M7 FP multiply-accumulates //////////////

// Return true if a multiply-accumulate that does not depend on SU is still to
// be scheduled and can be ready in the next cycle, as far as we know.
bool ARMM7FPMACHazardRecognizer::canScheduleMACBefore(const SUnit &SU) const {
  SmallVector<const SUnit *, 8> MACs;
  for (const SUnit &Other : DAG->SUnits)
    if (!Other.isScheduled &&
        ARM_MC::isM7FPMAC(Other.getInstr()->getOpcode()) &&
        (Other.NumPredsLeft || Other.TopReadyCycle <= Cycle + 1))
      MACs.push_back(&Other);
  if (MACs.empty())
    return false;

  SmallPtrSet<const SUnit *, 16> Dependent;
  SmallVector<const SUnit *, 16> Worklist(1, &SU);
  while (!Worklist.empty())
    for (const SDep &Succ : Worklist.pop_back_val()->Succs)
      if (!Succ.getSUnit()->isBoundaryNode() &&
          Dependent.insert(Succ.getSUnit()).second)
        Worklist.push_back(Succ.getSUnit());
  return any_of(MACs, [&](const SUnit *MAC) { return !Dependent.count(MAC); });
}

// If MI is a multiply-accumulate, return an operand written by a load issued
// alone in the previous cycle. As in llvm-mca
// (ARMCustomBehaviour::getM7LoadedRegister), the multiply-accumulate then does
// not pair with a following load of the same register.
Register
ARMM7FPMACHazardRecognizer::getLoadedRegister(const MachineInstr &MI) const {
  if (!ARM_MC::isM7FPMAC(MI.getOpcode()) || Previous.size() != 1 ||
      !Previous.front()->mayLoad())
    return Register();
  const TargetRegisterInfo *TRI = MI.getMF()->getSubtarget().getRegisterInfo();
  for (const MachineOperand &Def : Previous.front()->all_defs())
    if (Def.getReg() && MI.readsRegister(Def.getReg(), TRI) &&
        none_of(Current, [&](const MachineInstr *I) {
          return I->modifiesRegister(Def.getReg(), TRI);
        }))
      return Def.getReg();
  return Register();
}

SmallVector<Register, 8> ARMM7FPMACHazardRecognizer::waitedMACDefs() const {
  SmallVector<Register, 8> Regs;
  for (auto [R, C] : MACDefs)
    Regs.push_back(R);
  return Regs;
}

bool ARMM7FPMACHazardRecognizer::writesAny(const MachineInstr &MI,
                                           ArrayRef<Register> Regs) {
  const TargetRegisterInfo *TRI = MI.getMF()->getSubtarget().getRegisterInfo();
  return any_of(Regs, [&](Register R) {
    return MI.modifiesRegister(R, TRI) && !MI.readsRegister(R, TRI);
  });
}

// Return true if MI cannot issue with the instruction issued in this cycle. As
// in llvm-mca, an instruction that writes the result of a multiply-accumulate
// does not issue with it.
bool ARMM7FPMACHazardRecognizer::breaksPair(const MachineInstr &MI) const {
  return NumIssued == 1 &&
         ((NoPairReg &&
           MI.modifiesRegister(NoPairReg,
                               MI.getMF()->getSubtarget().getRegisterInfo())) ||
          writesAny(MI, CurrentMACDefs));
}

ScheduleHazardRecognizer::HazardType
ARMM7FPMACHazardRecognizer::getHazardType(SUnit *SU, int Stalls) {
  if (breaksPair(*SU->getInstr()))
    return Hazard;
  // Only delay the instruction if a multiply-accumulate can go first. Otherwise
  // nothing is gained, and the wait can overlap with the latency between two
  // multiply-accumulates.
  // An instruction that writes the result of a multiply-accumulate waits for
  // it, as in llvm-mca.
  if (writesAny(*SU->getInstr(), waitedMACDefs()))
    return Hazard;
  return !ARMM7DisableFPMACHazard && Wait &&
                 ARM_MC::waitsForM7FPMAC(SU->getInstr()->getDesc()) &&
                 (!DAG || canScheduleMACBefore(*SU))
             ? Hazard
             : NoHazard;
}

void ARMM7FPMACHazardRecognizer::Reset() {
  Cycle = Wait = NumIssued = 0;
  IssuedMAC = false;
  Current.clear();
  Previous.clear();
  NoPairReg = Register();
  Defs.clear();
  CurrentMACDefs.clear();
  MACDefs.clear();
}

// Return true if the register operands of MI are ready in this cycle, as in
// llvm-mca (ARMCustomBehaviour::hasOperandsReady). Only for code that is
// already scheduled.
bool ARMM7FPMACHazardRecognizer::hasOperandsReady(
    const MachineInstr &MI) const {
  const TargetRegisterInfo *TRI = MI.getMF()->getSubtarget().getRegisterInfo();
  for (const MachineOperand &MO : MI.explicit_uses()) {
    if (!MO.isReg() || !MO.getReg().isPhysical())
      continue;
    for (MCRegUnit U : TRI->regunits(MO.getReg().asMCReg())) {
      auto It = Defs.find(static_cast<unsigned>(U));
      if (It == Defs.end())
        continue;
      const LastDef &D = It->second;
      unsigned Lat = SchedModel->computeOperandLatency(D.MI, D.OpIdx, &MI,
                                                       MO.getOperandNo());
      if (D.Cycle + Lat > Cycle)
        return false;
    }
  }
  return true;
}

void ARMM7FPMACHazardRecognizer::EmitInstruction(SUnit *SU) {
  EmitInstruction(SU->getInstr());
}

// Whether Second can issue together with First, just before it, as in
// llvm-mca (ARMCustomBehaviour::canPairOnM7).
bool ARMM7FPMACHazardRecognizer::canPair(const MachineInstr &First,
                                         const MachineInstr &Second) const {
  const MCSchedClassDesc *SC1 = SchedModel->resolveSchedClass(&First);
  const MCSchedClassDesc *SC2 = SchedModel->resolveSchedClass(&Second);
  if (SchedModel->mustEndGroup(&First, SC1) ||
      SchedModel->mustBeginGroup(&Second, SC2) ||
      SchedModel->getNumMicroOps(&First, SC1) +
              SchedModel->getNumMicroOps(&Second, SC2) >
          2)
    return false;
  const MCInstrDesc &D1 = First.getDesc(), &D2 = Second.getDesc();
  if (ARM_MC::usesM7FPPipeline(D1) && ARM_MC::usesM7FPPipeline(D2))
    return false;
  if (D1.mayStore() && D2.mayStore())
    return false;
  const TargetRegisterInfo *TRI =
      First.getMF()->getSubtarget().getRegisterInfo();
  for (const MachineOperand &Def : First.all_defs())
    if (Def.getReg() && Second.readsRegister(Def.getReg(), TRI))
      return false;
  // Nor write the result of a multiply-accumulate, as in llvm-mca.
  if (ARM_MC::isM7FPMAC(First.getOpcode()))
    for (const MachineOperand &Def : First.all_defs())
      if (Def.getReg() && Second.modifiesRegister(Def.getReg(), TRI))
        return false;
  return true;
}

// The same rule as llvm-mca (ARMCustomBehaviour::checkM7Hazard): the
// instructions of a pair are checked together, with the first one.
unsigned ARMM7FPMACHazardRecognizer::PreEmitNoops(MachineInstr *MI) {
  if (breaksPair(*MI))
    return 1;
  if (!Wait || !SchedModel || NumIssued)
    return 0;
  const MCInstrDesc &Desc = MI->getDesc();
  const MCSchedClassDesc *SC = SchedModel->resolveSchedClass(MI);
  bool Waits =
      (ARM_MC::waitsForM7FPMAC(Desc) && (ARM_MC::usesM7FPPipeline(Desc) ||
                                         (SchedModel->mustBeginGroup(MI, SC) &&
                                          SchedModel->mustEndGroup(MI, SC)))) ||
      writesAny(*MI, waitedMACDefs());
  const MachineInstr *Next = MI->getNextNode();
  while (Next && Next->isMetaInstruction())
    Next = Next->getNextNode();
  Register LoadedReg = getLoadedRegister(*MI);
  if (Next && ARM_MC::isM7FP(Next->getDesc()) && canPair(*MI, *Next) &&
      hasOperandsReady(*Next) &&
      !(LoadedReg &&
        Next->modifiesRegister(LoadedReg,
                               MI->getMF()->getSubtarget().getRegisterInfo())))
    Waits |= ARM_MC::waitsForM7FPMAC(Next->getDesc()) ||
             ARM_MC::waitsForM7FPMAC(Desc) || writesAny(*Next, waitedMACDefs());
  return Waits ? Wait : 0;
}

void ARMM7FPMACHazardRecognizer::EmitInstruction(MachineInstr *MI) {
  if (!NumIssued)
    NoPairReg = getLoadedRegister(*MI);
  if (ARM_MC::isM7FPMAC(MI->getOpcode())) {
    IssuedMAC = true;
    for (const MachineOperand &MO : MI->all_defs())
      if (MO.getReg())
        CurrentMACDefs.push_back(MO.getReg());
  }
  ++NumIssued;
  Current.push_back(MI);
  if (SchedModel) {
    const TargetRegisterInfo *TRI =
        MI->getMF()->getSubtarget().getRegisterInfo();
    for (const MachineOperand &MO : MI->all_defs())
      if (MO.getReg().isPhysical() && !MO.isImplicit())
        for (MCRegUnit U : TRI->regunits(MO.getReg().asMCReg()))
          Defs[static_cast<unsigned>(U)] = {MI, MO.getOperandNo(), Cycle};
  }
}

void ARMM7FPMACHazardRecognizer::AdvanceCycle() {
  ++Cycle;
  NumIssued = 0;
  Previous = std::move(Current);
  Current.clear();
  NoPairReg = Register();
  if (IssuedMAC)
    Wait = ARM_MC::M7FPMACWait;
  for (Register R : CurrentMACDefs)
    MACDefs.push_back({R, Cycle - 1});
  CurrentMACDefs.clear();
  erase_if(MACDefs, [&](const std::pair<Register, unsigned> &D) {
    return Cycle - D.second >= ARM_MC::M7FPMACWait;
  });
  IssuedMAC = false;
  if (Wait)
    --Wait;
}

void ARMM7FPMACHazardRecognizer::RecedeCycle() {
  llvm_unreachable("reverse ARM hazard checking unsupported");
}

bool ARMM4VLDRBaseHazardRecognizer::isVLDR(const MachineInstr &MI) {
  return ARM_MC::isM4VLDR32(MI.getOpcode()) && MI.getOperand(1).isReg() &&
         MI.getOperand(1).getReg() != ARM::PC;
}

bool ARMM4VLDRBaseHazardRecognizer::waits(const MachineInstr &MI) const {
  if (!PreviousVLDR)
    return false;
  int Idx = ARM_MC::getM4SingleAccessBaseIdx(MI.getDesc());
  return Idx >= 0 && unsigned(Idx) < MI.getNumOperands() &&
         MI.getOperand(Idx).isReg() && MI.getOperand(Idx).getReg() == ARM::R0;
}

ScheduleHazardRecognizer::HazardType
ARMM4VLDRBaseHazardRecognizer::getHazardType(SUnit *SU, int Stalls) {
  const MachineInstr *MI = SU->getInstr();
  return !ARMM4DisableVLDRBaseHazard && MI && waits(*MI) ? Hazard : NoHazard;
}

void ARMM4VLDRBaseHazardRecognizer::EmitInstruction(SUnit *SU) {
  if (const MachineInstr *MI = SU->getInstr())
    CurrentVLDR = isVLDR(*MI);
}

unsigned ARMM4VLDRBaseHazardRecognizer::PreEmitNoops(MachineInstr *MI) {
  return waits(*MI) ? 1 : 0;
}

void ARMM4VLDRBaseHazardRecognizer::EmitInstruction(MachineInstr *MI) {
  CurrentVLDR = isVLDR(*MI);
}
