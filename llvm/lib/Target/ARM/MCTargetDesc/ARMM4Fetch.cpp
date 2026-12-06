//===-- ARMM4Fetch.cpp - Instruction fetch of the Cortex-M4 ---------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "ARMM4Fetch.h"
#include "ARMMCTargetDesc.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/MC/MCInstrDesc.h"
#include <algorithm>

using namespace llvm;
using namespace llvm::ARM_MC;

bool M4FetchQueue::holdsWords(const MCInstrDesc &Desc) {
  return Desc.mayLoad() || Desc.mayStore() || isM7FP(Desc);
}

void M4FetchQueue::redirect(int64_t Addr, unsigned Cycle, bool FetchNow) {
  Queue.clear();
  NextFetch = Addr & ~int64_t(3);
  FetchBlockedUntil = Cycle;
  if (FetchNow) {
    Queue.push_back({NextFetch, Cycle, ~0u, 0, ~0u});
    NextFetch += 4;
  }
}

void M4FetchQueue::startCycle(unsigned Cycle) {
  erase_if(Queue, [&](const Word &W) {
    // The release cycle of the words of a holding instruction is final once
    // the instruction after it has issued.
    return W.ReleaseCycle != ~0u && W.ReleaseCycle <= Cycle &&
           (W.Holder == ~0u || W.Holder + 2 <= Issued);
  });
  if (Cycle > FetchBlockedUntil && Queue.size() < QueueSize) {
    Queue.push_back({NextFetch, Cycle, ~0u, 0, ~0u});
    NextFetch += 4;
  }
}

bool M4FetchQueue::isFetched(int64_t Addr, unsigned Size,
                             unsigned Cycle) const {
  auto Fetched = [&](int64_t A) {
    return any_of(Queue, [&](const Word &W) {
      return W.Addr == A && W.FetchCycle < Cycle;
    });
  };
  return Fetched(Addr & ~int64_t(3)) &&
         Fetched((Addr + Size - 1) & ~int64_t(3));
}

void M4FetchQueue::issued(unsigned Index, int64_t Addr, unsigned Size,
                          bool Holds, unsigned IssueCycle) {
  Holds &= HoldWords;
  int64_t End = Addr + Size;
  unsigned FetchedBy = 0;
  for (const Word &W : Queue)
    if (W.Addr < End && W.Addr + 4 > Addr)
      FetchedBy = std::max(FetchedBy, W.FetchCycle + 1);
  unsigned PrevLeaves =
      FetchedBy > PrevIssueCycle + 1 ? PrevIssueCycle + 1 : IssueCycle;
  PrevIssueCycle = IssueCycle;
  Issued = Index + 1;
  for (Word &W : Queue) {
    if (Index && W.Holder == Index - 1) {
      unsigned C = PrevLeaves + HoldAfterNext;
      W.MinRelease = std::max(W.MinRelease, C);
      if (W.ReleaseCycle != ~0u)
        W.ReleaseCycle = std::max(W.ReleaseCycle, C);
    }
    if (Holds && W.Addr < End && W.Addr + 4 > Addr)
      W.Holder = Index;
    if (W.Addr + 4 <= End && W.ReleaseCycle == ~0u)
      W.ReleaseCycle = std::max(IssueCycle + (Holds ? Hold : 0), W.MinRelease);
  }
}
