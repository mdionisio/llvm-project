//===- ARMSchedScore.cpp - Estimated cycles of the final code -------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
/// \file
/// Estimate the cycles of a block after register allocation and scheduling:
/// simulate its in-order issue with the scheduling model and the hazards of the
/// target (the hazard recognizer for code that is already scheduled). Used by
/// the post-RA scheduler of the Cortex-M7, and printed for each function,
/// weighed with the block frequency, with -arm-print-sched-score.
//===----------------------------------------------------------------------===//

#include "ARM.h"
#include "ARMSubtarget.h"
#include "MCTargetDesc/ARMM4Fetch.h"
#include "llvm/CodeGen/MachineBlockFrequencyInfo.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/MachineLoopInfo.h"
#include "llvm/CodeGen/MachineScheduler.h"
#include "llvm/CodeGen/ScheduleHazardRecognizer.h"
#include "llvm/CodeGen/TargetInstrInfo.h"
#include "llvm/CodeGen/TargetSchedule.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/Debug.h"
#include "llvm/Support/raw_ostream.h"

using namespace llvm;

#define DEBUG_TYPE "arm-sched-score"

namespace {
class ARMSchedScore : public MachineFunctionPass {
public:
  static char ID;
  ARMSchedScore() : MachineFunctionPass(ID) {}
  StringRef getPassName() const override { return "ARM schedule score"; }
  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.setPreservesAll();
    AU.addRequired<MachineBlockFrequencyInfoWrapperPass>();
    MachineFunctionPass::getAnalysisUsage(AU);
  }
  bool runOnMachineFunction(MachineFunction &MF) override;
};

struct Def {
  const MachineInstr *MI = nullptr;
  unsigned OpIdx = 0;
  unsigned Cycle = 0;
};
} // namespace

char ARMSchedScore::ID = 0;

// Cycles to issue the block, or of an iteration of it in steady state if it is
// a loop.
static unsigned simulate(ArrayRef<const MachineBasicBlock *> Blocks,
                         const TargetSchedModel &SM,
                         const TargetRegisterInfo &TRI,
                         ScheduleHazardRecognizer *HR, bool AsLoop) {
  const MachineBasicBlock &MBB = *Blocks.front();
  unsigned HRCycle = 0;
  if (HR)
    HR->Reset();
  auto AdvanceTo = [&](unsigned C) {
    for (; HR && HRCycle < C; ++HRCycle)
      HR->AdvanceCycle();
  };
  const unsigned NumIter = AsLoop || MBB.isSuccessor(&MBB) ? 4 : 1;
  const unsigned Width = SM.getIssueWidth();
  SmallVector<SmallVector<unsigned, 2>, 16> Free(SM.getNumProcResourceKinds());
  for (unsigned I = 1, E = SM.getNumProcResourceKinds(); I < E; ++I)
    Free[I].assign(SM.getProcResource(I)->NumUnits, 0);
  auto FindUnit = [&](unsigned PIdx) -> unsigned & {
    const MCProcResourceDesc &PR = *SM.getProcResource(PIdx);
    if (!PR.SubUnitsIdxBegin)
      return *min_element(Free[PIdx]);
    unsigned *Best = nullptr;
    for (unsigned U = 0; U != PR.NumUnits; ++U)
      for (unsigned &F : Free[PR.SubUnitsIdxBegin[U]])
        if (!Best || F < *Best)
          Best = &F;
    return *Best;
  };

  // The instruction fetch of the Cortex-M4 in a loop, as in llvm-mca: the loop
  // starts at an aligned word, an unconditional branch jumps to the next
  // aligned word, and the branch at the end of the loop is taken.
  const ARMSubtarget &ST = MBB.getParent()->getSubtarget<ARMSubtarget>();
  const bool Fetch = ST.isCortexM4() && NumIter > 1;
  struct Place {
    int64_t Offset;
    unsigned Size;
    // The offset of the next instruction if the instruction is a taken
    // branch, or -1.
    int64_t Target;
  };
  DenseMap<const MachineInstr *, Place> Layout;
  int64_t Stride = 0;
  ARM_MC::M4FetchQueue FetchQueue;
  unsigned FetchCycle = 0, FetchIndex = 0;
  if (Fetch) {
    Place *Last = nullptr;
    const MachineInstr *LastMI = nullptr;
    int64_t Offset = 0;
    SmallVector<unsigned, 32> Sizes;
    for (const MachineBasicBlock *B : Blocks) {
      getReducedThumb2Sizes(*B, Sizes);
      for (auto [MI, Size] : zip(*B, Sizes)) {
        if (MI.isMetaInstruction() || MI.isDebugInstr() || !Size)
          continue;
        Place &P = Layout[&MI];
        P = {Offset, Size, -1};
        Offset += Size;
        if (MI.isUnconditionalBranch() || MI.isIndirectBranch()) {
          Offset = alignTo(Offset, 4);
          P.Target = Offset;
        }
        Last = &P;
        LastMI = &MI;
      }
    }
    Stride = Offset;
    if (LastMI && LastMI->isBranch()) {
      Stride = alignTo(Offset, 4) + 256;
      Last->Target = Stride;
    }
    FetchQueue.redirect(0, 0);
  }
  auto AdvanceFetchTo = [&](unsigned C) {
    for (; FetchCycle < C; FetchQueue.startCycle(++FetchCycle))
      ;
  };

  DenseMap<unsigned, Def> Defs; // By register unit.
  unsigned Cycle = 0, MOps = 0, Start = 0, LastStart = 0;
  for (unsigned Iter = 0; Iter != NumIter; ++Iter) {
    LastStart = Start;
    Start = Cycle;
    for (const MachineBasicBlock *B : Blocks)
      for (MachineInstr &MI : const_cast<MachineBasicBlock &>(*B)) {
        if (MI.isMetaInstruction() || MI.isDebugInstr())
          continue;
        auto It = Fetch ? Layout.find(&MI) : Layout.end();
        const Place *P = It != Layout.end() ? &It->second : nullptr;
        int64_t Addr = P ? Iter * Stride + P->Offset : 0;
        unsigned Ready = Cycle;
        for (const MachineOperand &MO : MI.all_uses()) {
          if (!MO.getReg().isPhysical())
            continue;
          for (MCRegUnit U : TRI.regunits(MO.getReg().asMCReg())) {
            auto It = Defs.find(static_cast<unsigned>(U));
            if (It == Defs.end())
              continue;
            const Def &D = It->second;
            // The latencies of the implicit operands are not in the model.
            unsigned Lat =
                D.OpIdx < D.MI->getDesc().getNumOperands() &&
                        MO.getOperandNo() < MI.getDesc().getNumOperands()
                    ? SM.computeOperandLatency(D.MI, D.OpIdx, &MI,
                                               MO.getOperandNo())
                    : SM.computeInstrLatency(D.MI);
            Ready = std::max(Ready, D.Cycle + Lat);
          }
        }
        const MCSchedClassDesc *SC = SM.resolveSchedClass(&MI);
        SmallVector<std::pair<unsigned *, unsigned>, 4> Uses;
        if (SC && SC->isValid()) {
          auto ProcRes = make_range(SM.getWriteProcResBegin(SC),
                                    SM.getWriteProcResEnd(SC));
          for (const MCWriteProcResEntry &PE : ProcRes) {
            const MCProcResourceDesc &PR =
                *SM.getProcResource(PE.ProcResourceIdx);
            if (PR.SubUnitsIdxBegin &&
                any_of(ProcRes, [&](const MCWriteProcResEntry &Other) {
                  return is_contained(
                      ArrayRef(PR.SubUnitsIdxBegin, PR.NumUnits),
                      Other.ProcResourceIdx);
                }))
              continue;
            // As in llvm-mca, a resource with a buffer of one entry still
            // delays the instructions of an in-order core: the Cortex-M4 uses
            // one for the data phase of the loads.
            if (PR.BufferSize > 1)
              continue;
            unsigned &F = FindUnit(PE.ProcResourceIdx);
            Ready = std::max(Ready, F);
            Uses.push_back({&F, PE.ReleaseAtCycle});
          }
        }
        unsigned N = SC && SC->isValid() ? SM.getNumMicroOps(&MI, SC) : 1;
        bool Alone = SC && SC->isValid() && SM.mustBeginGroup(&MI, SC);
        if (Ready > Cycle) {
          Cycle = Ready;
          MOps = 0;
        } else if (MOps && (Alone || MOps + N > Width)) {
          ++Cycle;
          MOps = 0;
        }
        if (P) {
          AdvanceFetchTo(Cycle);
          while (!FetchQueue.isFetched(Addr, P->Size, Cycle)) {
            AdvanceFetchTo(++Cycle);
            MOps = 0;
          }
        }
        AdvanceTo(Cycle);
        if (unsigned Stalls = HR ? HR->PreEmitNoops(&MI) : 0) {
          Cycle += Stalls;
          MOps = 0;
          AdvanceTo(Cycle);
          if (P)
            AdvanceFetchTo(Cycle);
        }
        if (P) {
          FetchQueue.issued(FetchIndex++, Addr, P->Size,
                            ARM_MC::M4FetchQueue::holdsWords(MI.getDesc()),
                            Cycle);
          if (P->Target >= 0)
            FetchQueue.redirect(Iter * Stride + P->Target, Cycle);
        }
        if (HR)
          HR->EmitInstruction(&MI);
        if (Iter == NumIter - 1)
          DEBUG_WITH_TYPE("arm-sched-sim",
                          dbgs() << "  sim " << Cycle - Start << "  " << MI);
        for (auto [F, Release] : Uses)
          *F = std::max(*F, Cycle + Release);
        for (const MachineOperand &MO : MI.all_defs()) {
          if (!MO.getReg().isPhysical())
            continue;
          for (MCRegUnit U : TRI.regunits(MO.getReg().asMCReg()))
            Defs[static_cast<unsigned>(U)] = {&MI, MO.getOperandNo(), Cycle};
        }
        MOps += N;
        if (MOps >= Width ||
            (SC && SC->isValid() && SM.mustEndGroup(&MI, SC))) {
          Cycle += std::max(1u, MOps / Width);
          MOps = 0;
        }
      }
    if (MOps)
      ++Cycle;
    MOps = 0;
  }
  return NumIter == 1 ? Cycle : Start - LastStart;
}

static unsigned simulate(const MachineBasicBlock &MBB,
                         const TargetSchedModel &SM,
                         const TargetRegisterInfo &TRI,
                         ScheduleHazardRecognizer *HR, bool AsLoop = false) {
  const MachineBasicBlock *B = &MBB;
  return simulate(ArrayRef(B), SM, TRI, HR, AsLoop);
}

// In the loops of the Cortex-M7, schedule each region after register allocation
// with and without the hazard of the FP multiply-accumulates (grouping them can
// make the FP loads and stores of a dependent chain wait after each one), and
// keep the order with fewer estimated cycles. The estimate uses the same rules
// as llvm-mca.
// The same for the Cortex-M4 and the hazard of an access with base R0 after a
// VLDR: avoiding it can leave more loads that do not overlap with the next
// instruction.
namespace llvm {
bool ARMM7DisableFPMACHazard = false;
bool ARMM4DisableVLDRBaseHazard = false;
} // namespace llvm

namespace {
class ARMPostRASchedDAG : public ScheduleDAGMI {
public:
  ARMPostRASchedDAG(MachineSchedContext *C)
      : ScheduleDAGMI(C, std::make_unique<PostGenericScheduler>(C),
                      /*RemoveKillFlags=*/true) {}

  void schedule() override {
    const ARMSubtarget &ST = MF.getSubtarget<ARMSubtarget>();
    bool *Disable = ST.isCortexM7()   ? &ARMM7DisableFPMACHazard
                    : ST.isCortexM4() ? &ARMM4DisableVLDRBaseHazard
                                      : nullptr;
    if (!Disable || !MLI || !MLI->getLoopFor(BB)) {
      ScheduleDAGMI::schedule();
      return;
    }
    SmallVector<MachineInstr *, 64> Orig = order();
    *Disable = false;
    ScheduleDAGMI::schedule();
    SmallVector<MachineInstr *, 64> WithHazard = order();
    unsigned CyclesWith = estimate();
    restore(Orig);
    *Disable = true;
    ScheduleDAGMI::schedule();
    *Disable = false;
    unsigned CyclesWithout = estimate();
    LLVM_DEBUG(dbgs() << "arm-sched-try-both " << printMBBReference(*BB)
                      << " with " << CyclesWith << " without " << CyclesWithout
                      << "\n");
    if (CyclesWith <= CyclesWithout)
      restore(WithHazard);
  }

private:
  SmallVector<MachineInstr *, 64> order() const {
    SmallVector<MachineInstr *, 64> V;
    for (MachineInstr &MI : make_range(RegionBegin, RegionEnd))
      V.push_back(&MI);
    return V;
  }
  void restore(ArrayRef<MachineInstr *> Order) {
    for (MachineInstr *MI : Order)
      BB->splice(RegionEnd, BB, MI->getIterator());
    if (!Order.empty())
      RegionBegin = Order.front()->getIterator();
  }
  unsigned estimate() {
    TargetSchedModel SM;
    SM.init(&MF.getSubtarget());
    std::unique_ptr<ScheduleHazardRecognizer> HR(
        MF.getSubtarget().getInstrInfo()->CreateTargetPostRAHazardRecognizer(
            MF, nullptr));
    // The cycles of the innermost loop of the block in steady state, with its
    // blocks in layout order: the order of a block also changes the cycles of
    // the blocks around it.
    SmallVector<const MachineBasicBlock *, 8> Blocks;
    const MachineLoop *L = MLI->getLoopFor(BB);
    for (const MachineBasicBlock &B : MF)
      if (L->contains(&B))
        Blocks.push_back(&B);
    return simulate(Blocks, SM, *MF.getSubtarget().getRegisterInfo(), HR.get(),
                    /*AsLoop=*/true);
  }
};
} // namespace

ScheduleDAGInstrs *llvm::createARMPostRASchedTryBoth(MachineSchedContext *C) {
  return new ARMPostRASchedDAG(C);
}

bool ARMSchedScore::runOnMachineFunction(MachineFunction &MF) {
  TargetSchedModel SM;
  SM.init(&MF.getSubtarget());
  const MachineBlockFrequencyInfo &MBFI =
      getAnalysis<MachineBlockFrequencyInfoWrapperPass>().getMBFI();
  std::unique_ptr<ScheduleHazardRecognizer> HR(
      MF.getSubtarget().getInstrInfo()->CreateTargetPostRAHazardRecognizer(
          MF, nullptr));
  double Score = 0;
  for (const MachineBasicBlock &MBB : MF) {
    double Freq = MBFI.getBlockFreqRelativeToEntryBlock(&MBB);
    unsigned Cycles =
        simulate(MBB, SM, *MF.getSubtarget().getRegisterInfo(), HR.get());
    LLVM_DEBUG(dbgs() << printMBBReference(MBB) << " freq " << Freq
                      << " cycles " << Cycles << " size " << MBB.size()
                      << " loop " << MBB.isSuccessor(&MBB) << " first "
                      << (MBB.empty()
                              ? StringRef("-")
                              : MF.getSubtarget().getInstrInfo()->getName(
                                    MBB.front().getOpcode()))
                      << "\n");
    Score += Freq * Cycles;
  }
  errs() << "arm-sched-score " << MF.getName() << " " << format("%.1f", Score)
         << "\n";
  return false;
}

FunctionPass *llvm::createARMSchedScorePass() { return new ARMSchedScore(); }
