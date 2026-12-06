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
#include "MCTargetDesc/ARMAddressingModes.h"
#include "MCTargetDesc/ARMBaseInfo.h"
#include "MCTargetDesc/ARMMCTargetDesc.h"
#include "TargetInfo/ARMTargetInfo.h"
#include "llvm/MC/TargetRegistry.h"

namespace llvm {
namespace mca {

namespace {
struct LoadAddress {
  MCRegister Base;
  int64_t Offset = 0;
  bool WriteBack = false;
  // The index register and its shift, for a register offset.
  MCRegister Index;
  int64_t Shift = 0;
};
} // namespace

// The address of a load of up to 4 bytes, if it is a base register plus an
// immediate offset, or a literal.
static std::optional<LoadAddress> getLoadAddress(const MCInst &MCI,
                                                 const MCInstrDesc &Desc) {
  if (!Desc.mayLoad() || Desc.mayStore())
    return std::nullopt;
  auto Op = [&](unsigned I) -> const MCOperand * {
    return I < MCI.getNumOperands() ? &MCI.getOperand(I) : nullptr;
  };
  auto RegImm = [&](unsigned BaseIdx, unsigned ImmIdx, int64_t Scale,
                    bool WriteBack) -> std::optional<LoadAddress> {
    const MCOperand *B = Op(BaseIdx), *O = Op(ImmIdx);
    if (!B || !B->isReg() || !O)
      return std::nullopt;
    if (O->isReg() && B->getReg() != ARM::PC)
      return LoadAddress{B->getReg(), 0, false, O->getReg(), 0};
    if (B->getReg() == ARM::PC || O->isExpr())
      return LoadAddress{ARM::PC, 0, false, MCRegister(), 0};
    if (!O->isImm())
      return std::nullopt;
    return LoadAddress{B->getReg(), O->getImm() * Scale, WriteBack,
                       MCRegister(), 0};
  };

  uint64_t TSFlags = Desc.TSFlags;
  unsigned IndexMode = (TSFlags & ARMII::IndexModeMask) >> ARMII::IndexModeShift;
  switch (TSFlags & ARMII::AddrModeMask) {
  case ARMII::AddrModeT2_i12:
  case ARMII::AddrModeT2_i8:
  case ARMII::AddrModeT2_i8pos:
  case ARMII::AddrModeT2_i8neg:
    if (IndexMode == ARMII::IndexModePre)
      return RegImm(2, 3, 1, true);
    if (IndexMode == ARMII::IndexModePost) {
      std::optional<LoadAddress> A = RegImm(2, 3, 1, true);
      if (A)
        A->Offset = 0;
      return A;
    }
    return RegImm(1, 2, 1, false);
  case ARMII::AddrModeT2_so: {
    const MCOperand *B = Op(1), *R = Op(2), *Sh = Op(3);
    if (!B || !B->isReg() || !R || !R->isReg() || !Sh || !Sh->isImm())
      return std::nullopt;
    return LoadAddress{B->getReg(), 0, false, R->getReg(), Sh->getImm()};
  }
  case ARMII::AddrModeT2_pc:
    return LoadAddress{ARM::PC, 0, false, MCRegister(), 0};
  case ARMII::AddrModeT1_1:
    return RegImm(1, 2, 1, false);
  case ARMII::AddrModeT1_2:
    return RegImm(1, 2, 2, false);
  case ARMII::AddrModeT1_4:
    return RegImm(1, 2, 4, false);
  case ARMII::AddrModeT1_s:
    if (MCI.getOpcode() == ARM::tLDRpci)
      return LoadAddress{ARM::PC, 0, false, MCRegister(), 0};
    return RegImm(1, 2, 4, false);
  case ARMII::AddrMode5:
  case ARMII::AddrMode5FP16: {
    if (MCI.getOpcode() != ARM::VLDRS && MCI.getOpcode() != ARM::VLDRH)
      return std::nullopt;
    const MCOperand *B = Op(1), *O = Op(2);
    if (!B || !B->isReg() || !O)
      return std::nullopt;
    if (B->getReg() == ARM::PC || O->isExpr())
      return LoadAddress{ARM::PC, 0, false, MCRegister(), 0};
    if (!O->isImm())
      return std::nullopt;
    bool FP16 = (TSFlags & ARMII::AddrModeMask) == ARMII::AddrMode5FP16;
    int64_t Imm = O->getImm();
    int64_t Offset = FP16 ? ARM_AM::getAM5FP16Offset(Imm) * 2
                          : ARM_AM::getAM5Offset(Imm) * 4;
    ARM_AM::AddrOpc Sign =
        FP16 ? ARM_AM::getAM5FP16Op(Imm) : ARM_AM::getAM5Op(Imm);
    return LoadAddress{B->getReg(), Sign == ARM_AM::sub ? -Offset : Offset,
                       false, MCRegister(), 0};
  }
  default:
    return std::nullopt;
  }
}

void ARMInstrPostProcess::postProcessInstruction(Instruction &Inst,
                                                 const MCInst &MCI) {
  if (STI.hasFeature(ARM::ProcM4)) {
    // The Cortex-M4 custom behaviour needs the base register of the loads and
    // stores of one word or less.
    int Idx = ARM_MC::getM4SingleAccessBaseIdx(MCII.get(MCI.getOpcode()));
    if (Idx >= 0 && unsigned(Idx) < MCI.getNumOperands() &&
        MCI.getOperand(Idx).isReg()) {
      MCAOperand Op = MCAOperand::createReg(MCI.getOperand(Idx).getReg());
      Op.setIndex(0);
      Inst.addOperand(Op);
    }
    return;
  }
  if (!STI.hasFeature(ARM::ProcM7))
    return;
  std::optional<LoadAddress> A = getLoadAddress(MCI, MCII.get(MCI.getOpcode()));
  if (!A)
    return;
  MCAOperand Ops[] = {
      MCAOperand::createReg(A->Base), MCAOperand::createImm(A->Offset),
      MCAOperand::createImm(A->WriteBack), MCAOperand::createReg(A->Index),
      MCAOperand::createImm(A->Shift)};
  for (unsigned I = 0; I < std::size(Ops); ++I) {
    Ops[I].setIndex(I);
    Inst.addOperand(Ops[I]);
  }
}

// Return true if Inst writes Reg.
static bool writes(const Instruction &Inst, MCRegister Reg) {
  return any_of(Inst.getDefs(),
                [&](const WriteState &D) { return D.getRegisterID() == Reg; });
}

// Return true if Second overwrites the result of First, a multiply-accumulate,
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

// The data TCM has two 32-bit interfaces, D0TCM and D1TCM, selected on bit 2 of
// the address, and each can perform one access per cycle (Cortex-M7 TRM, 5.7).
// As in the post-RA scheduler, the TCM is assumed to be in use, and two loads
// are assumed to use the same interface unless they are known not to: same base
// register, not written back by the first load, and offsets with a different
// bit 2; or a literal, in the ITCM, and a load from the data TCM. Loads from
// unrelated addresses usually read arrays aligned to 8 bytes, at the same
// offset in the array.
bool ARMCustomBehaviour::sameM7DTCMPort(const Instruction &First,
                                        const Instruction &Second) const {
  if (First.getNumOperands() != 5 || Second.getNumOperands() != 5)
    return false;
  MCRegister Base1 = First.getOperand(0)->getReg();
  MCRegister Base2 = Second.getOperand(0)->getReg();
  if ((Base1 == ARM::PC) != (Base2 == ARM::PC))
    return false;
  if (Base1 != Base2 || Base1 == ARM::PC || First.getOperand(2)->getImm() ||
      First.getOperand(3)->getReg() || Second.getOperand(3)->getReg())
    return true;
  // The first load must not change the base register.
  for (const WriteState &Def : First.getDefs())
    if (Def.getRegisterID() == Base1)
      return true;
  int64_t Offset1 = First.getOperand(1)->getImm();
  int64_t Offset2 = Second.getOperand(1)->getImm();
  return ((Offset1 ^ Offset2) & 4) == 0;
}

// Fetch the next block, if there is room for all its instructions. The code is
// assumed to start at the beginning of a block. If it ends with a branch, this
// is taken and the next iteration starts with a new block.
void ARMCustomBehaviour::fetchM7Block() {
  ArrayRef<SourceMgr::UniqueInst> Code = SrcMgr.getInstructions();
  unsigned Index = NumFetched;
  int Offset = FetchOffset;
  while (Offset < M7FetchBytes) {
    const MCInstrDesc &Desc = MCII.get(Code[Index % Code.size()]->getOpcode());
    // The last bytes of this instruction are in the next block.
    if (Offset + int(Desc.getSize()) > M7FetchBytes)
      break;
    Offset += Desc.getSize();
    ++Index;
    if (Index % Code.size() == 0 && Desc.isBranch()) {
      Offset = M7FetchBytes;
      break;
    }
  }
  if (Index - NextToIssue > M7FetchQueueSize)
    return;
  NumFetched = Index;
  FetchOffset = Offset - M7FetchBytes;
}

void ARMCustomBehaviour::initM4() {
  ArrayRef<SourceMgr::UniqueInst> Code = SrcMgr.getInstructions();
  unsigned Offset = 0;
  for (const auto &I : Code) {
    M4Offsets.push_back(Offset);
    const MCInstrDesc &Desc = MCII.get(I->getOpcode());
    Offset += Desc.getSize();
    // An unconditional or indirect branch is taken; its target is assumed to
    // be aligned.
    if (Desc.isUnconditionalBranch() || Desc.isIndirectBranch())
      Offset = alignTo(Offset, 4);
  }
  M4EndsWithBranch = MCII.get(Code.back()->getOpcode()).isBranch();
  // Iterations of a loop start at an aligned word, far enough from each other
  // that the words fetched past the branch are not those of the next one.
  M4Stride = M4EndsWithBranch ? alignTo(Offset, 4) + 256 : Offset;
  IsM4 = true;
}

int64_t ARMCustomBehaviour::getM4Address(unsigned Index) const {
  unsigned N = M4Offsets.size();
  return int64_t(Index / N) * M4Stride + M4Offsets[Index % N];
}

void ARMCustomBehaviour::retireM4(unsigned Index, unsigned IssueCycle) {
  ArrayRef<SourceMgr::UniqueInst> Code = SrcMgr.getInstructions();
  unsigned N = Code.size();
  const MCInstrDesc &Desc = MCII.get(Code[Index % N]->getOpcode());
  if (ARM_MC::isM4VLDR32(Desc.getOpcode()) &&
      Code[Index % N]->getNumOperands() &&
      Code[Index % N]->getOperand(0)->getReg() != ARM::PC)
    M4VLDRCycle = IssueCycle;
  // The previous instruction leaves decode when this one does, unless this one
  // was not fetched yet: then a bubble pushes it out in the next cycle.
  int64_t Start = getM4Address(Index);
  int64_t End = Start + Desc.getSize();
  unsigned FetchedBy = 0;
  for (const M4Word &W : M4Queue)
    if (W.Addr < End && W.Addr + 4 > Start)
      FetchedBy = std::max(FetchedBy, W.FetchCycle + 1);
  unsigned PrevLeaves =
      FetchedBy > M4PrevIssue + 1 ? M4PrevIssue + 1 : IssueCycle;
  M4PrevIssue = IssueCycle;
  if ((M4EndsWithBranch && Index % N == N - 1) ||
      Desc.isUnconditionalBranch() || Desc.isIndirectBranch()) {
    // Taken branch: refetch from its target.
    M4Queue.clear();
    M4NextFetch = getM4Address(Index + 1);
    M4FetchBlockedUntil = IssueCycle;
    return;
  }
  bool Holds = Desc.mayLoad() || Desc.mayStore() || ARM_MC::isM7FP(Desc);
  for (M4Word &W : M4Queue) {
    if (Index && W.Holder == Index - 1) {
      unsigned C = PrevLeaves + M4FetchHoldAfterNext;
      W.MinRelease = std::max(W.MinRelease, C);
      if (W.ReleaseCycle != ~0u)
        W.ReleaseCycle = std::max(W.ReleaseCycle, C);
    }
    if (Holds && W.Addr < End && W.Addr + 4 > Start)
      W.Holder = Index;
    if (W.Addr + 4 <= End && W.ReleaseCycle == ~0u)
      W.ReleaseCycle =
          std::max(IssueCycle + (Holds ? M4FetchHold : 0), W.MinRelease);
  }
}

void ARMCustomBehaviour::cycleStartM4() {
  ++Cycle;
  // The instruction that passed the fetch check in a previous cycle issued.
  if (M4PendingIndex != ~0u && M4PendingCycle < Cycle &&
      M4PendingIndex >= M4Retired) {
    retireM4(M4PendingIndex, M4PendingCycle);
    M4Retired = M4PendingIndex + 1;
  }
  llvm::erase_if(M4Queue, [&](const M4Word &W) {
    // The release cycle of the words of a holding instruction is final once
    // the instruction after it has issued.
    return W.ReleaseCycle != ~0u && W.ReleaseCycle <= Cycle &&
           (W.Holder == ~0u || W.Holder + 2 <= M4Retired);
  });
  if (Cycle > M4FetchBlockedUntil && M4Queue.size() < M4FetchQueueSize) {
    M4Queue.push_back({M4NextFetch, Cycle, ~0u, 0, ~0u});
    M4NextFetch += 4;
  }
}

unsigned ARMCustomBehaviour::checkM4Hazard(const InstRef &IR) {
  unsigned Index = IR.getSourceIndex();
  // Already checked and retired: it was delayed by something else.
  if (Index < M4Retired)
    return 0;
  const MCInstrDesc &Desc = MCII.get(IR.getInstruction()->getOpcode());
  int64_t Addr = getM4Address(Index);
  int64_t W0 = Addr & ~int64_t(3), W1 = (Addr + Desc.getSize() - 1) & ~int64_t(3);
  auto Ready = [&](int64_t W) {
    return any_of(M4Queue, [&](const M4Word &X) {
      return X.Addr == W && X.FetchCycle < Cycle;
    });
  };
  if (!Ready(W0) || !Ready(W1))
    return 1;
  // A load or store of a word with base R0 does not overlap with the data
  // phase of a VLDR issued in the previous cycle.
  const Instruction &Inst = *IR.getInstruction();
  if (M4VLDRCycle + 1 == int64_t(Cycle) && Inst.getNumOperands() &&
      Inst.getOperand(0)->getReg() == ARM::R0)
    return 1;
  M4PendingIndex = Index;
  M4PendingCycle = Cycle;
  return 0;
}

void ARMCustomBehaviour::cycleStart() {
  if (SrcMgr.getInstructions().empty())
    return;
  if (STI.hasFeature(ARM::ProcM4)) {
    if (!IsM4)
      initM4();
    cycleStartM4();
    return;
  }
  if (!STI.hasFeature(ARM::ProcM7))
    return;
  // The first block is available in the first cycle.
  if (!NumFetched)
    fetchM7Block();
  NumAvailable = NumFetched;
  fetchM7Block();
  ++Cycle;
}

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
      if (none_of(Def.getDefs(), [&](const WriteState &D) {
            return D.getRegisterID() == Reg;
          }))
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

  NextToIssue = IR.getSourceIndex();
  if (NextToIssue >= NumAvailable)
    return 1;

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
  // except for the data TCM interfaces used by two loads.
  if (any_of(IssuedInst, IssuedInThisCycle)) {
    for (const InstRef &Issued : IssuedInst)
      if (IssuedInThisCycle(Issued) &&
          (sameM7DTCMPort(*Issued.getInstruction(), Inst) ||
           writesMACResult(*Issued.getInstruction(), Inst) ||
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
  if (!(LoadedReg && writes(Next, LoadedReg)) &&
      IR.getSourceIndex() + 1 < NumAvailable && ARM_MC::isM7FP(NextDesc) &&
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
  if (IsM4)
    return checkM4Hazard(IR);
  return 0;
}

} // namespace mca
} // namespace llvm

using namespace llvm;
using namespace mca;

static InstrPostProcess *createARMInstrPostProcess(const MCSubtargetInfo &STI,
                                                   const MCInstrInfo &MCII) {
  return new ARMInstrPostProcess(STI, MCII);
}

static CustomBehaviour *createARMCustomBehaviour(const MCSubtargetInfo &STI,
                                                 const mca::SourceMgr &SrcMgr,
                                                 const MCInstrInfo &MCII) {
  return new ARMCustomBehaviour(STI, SrcMgr, MCII);
}

/// Extern function to initialize the targets for the ARM backend

extern "C" LLVM_C_ABI void LLVMInitializeARMTargetMCA() {
  for (Target *T : {&getTheARMLETarget(), &getTheARMBETarget(),
                    &getTheThumbLETarget(), &getTheThumbBETarget()})
  {
    TargetRegistry::RegisterCustomBehaviour(*T, createARMCustomBehaviour);
    TargetRegistry::RegisterInstrPostProcess(*T, createARMInstrPostProcess);
  }
}
