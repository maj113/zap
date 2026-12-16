//===-- LiveStacks.cpp - Live Stack Slot Analysis -------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements the live stack slot analysis pass. It is analogous to
// live interval analysis except it's analyzing liveness of stack slots rather
// than registers.
//
//===----------------------------------------------------------------------===//

#include "llvm/CodeGen/LiveStacks.h"
#include "llvm/CodeGen/Passes.h"
using namespace llvm;

#define DEBUG_TYPE "livestacks"

PASS_INFO(LiveStacksWrapperLegacy, "Live Stack Slot Analysis", false, true)

void LiveStacksWrapperLegacy::getAnalysisUsage(AnalysisUsage &AU) const {
  AU.setPreservesAll();
  AU.addPreserved<SlotIndexesWrapperPass>();
  AU.addRequiredTransitive<SlotIndexesWrapperPass>();
  MachineFunctionPass::getAnalysisUsage(AU);
}

LiveInterval &LiveStacks::getOrCreateInterval(int Slot) {
  assert(Slot >= 0 && "Spill slot indice must be >= 0");
  if (unsigned(Slot) >= S2IMap.size())
    S2IMap.resize(Slot + 1);
  std::unique_ptr<LiveInterval> &LI = S2IMap[Slot];
  if (!LI)
    LI = std::make_unique<LiveInterval>(Register::index2StackSlot(Slot), 0.0F);
  return *LI;
}

bool LiveStacksWrapperLegacy::runOnMachineFunction(MachineFunction &MF) {
  // The register allocators fill in the intervals.
  Impl = LiveStacks();
  return false;
}

void LiveStacksWrapperLegacy::releaseMemory() { Impl = LiveStacks(); }
