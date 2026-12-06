//===-- ARMM4Fetch.h - Instruction fetch of the Cortex-M4 -------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
/// \file
/// The instruction fetch of the Cortex-M4, shared by llvm-mca and by the cycle
/// estimate of the post-RA scheduler so that both follow the same rules.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TARGET_ARM_MCTARGETDESC_ARMM4FETCH_H
#define LLVM_LIB_TARGET_ARM_MCTARGETDESC_ARMM4FETCH_H

#include "llvm/ADT/SmallVector.h"
#include <cstdint>

namespace llvm {
class MCInstrDesc;

namespace ARM_MC {

/// One aligned word is fetched per cycle into a queue of QueueSize words. An
/// instruction issues in a cycle after all its words have been fetched. A word
/// leaves the queue when the instruction that ends in it, or after it, issues.
/// On the Cortex-M4 the words of an FP, load or store instruction stay Hold
/// cycles after it issues, and HoldAfterNext cycles after the next instruction
/// leaves decode. The next instruction leaves decode when it issues, unless it
/// was waiting for its own fetch: then a bubble moves the previous one on in
/// the cycle after it issued. The Cortex-M33, which fetches through its
/// instruction cache, does not hold the words. A taken branch empties the
/// queue.
class M4FetchQueue {
public:
  static constexpr unsigned QueueSize = 4;
  static constexpr unsigned Hold = 3;
  static constexpr unsigned HoldAfterNext = 2;

  /// HoldWords: the words of an FP, load or store instruction stay in the
  /// queue after it issues, as on the Cortex-M4.
  explicit M4FetchQueue(bool HoldWords = true) : HoldWords(HoldWords) {}

  /// Return true if the words of the instruction holds in the queue after it
  /// issues.
  static bool holdsWords(const MCInstrDesc &Desc);

  /// Empty the queue and fetch from Addr after cycle Cycle, or from cycle
  /// Cycle if FetchNow.
  void redirect(int64_t Addr, unsigned Cycle, bool FetchNow = false);

  /// Start cycle Cycle, after the previous one: release the words and fetch
  /// one.
  void startCycle(unsigned Cycle);

  /// Return true if the instruction at [Addr, Addr + Size) has been fetched
  /// before cycle Cycle.
  bool isFetched(int64_t Addr, unsigned Size, unsigned Cycle) const;

  /// The instruction number Index, at [Addr, Addr + Size), issued in cycle
  /// IssueCycle. Instructions issue in order, with consecutive numbers.
  void issued(unsigned Index, int64_t Addr, unsigned Size, bool Holds,
              unsigned IssueCycle);

private:
  struct Word {
    int64_t Addr;
    unsigned FetchCycle;
    unsigned ReleaseCycle;
    // Not released before this cycle.
    unsigned MinRelease;
    // The last FP, load or store instruction that uses the word, or ~0u.
    unsigned Holder;
  };
  bool HoldWords;
  SmallVector<Word, 8> Queue;
  int64_t NextFetch = 0;
  unsigned FetchBlockedUntil = 0;
  // Instructions before this one have issued.
  unsigned Issued = 0;
  unsigned PrevIssueCycle = 0;
};

} // namespace ARM_MC
} // namespace llvm

#endif
