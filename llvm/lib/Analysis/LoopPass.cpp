//===- LoopPass.cpp - Loop passes of code generation ----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements runLoopPasses (see LoopPass.h).
//
//===----------------------------------------------------------------------===//

#include "llvm/Analysis/LoopPass.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/Analysis/LoopInfo.h"
#include "llvm/IR/LegacyPassManagers.h"
#include "llvm/IR/Module.h"

using namespace llvm;

static void addLoopIntoQueue(Loop *L, SmallVectorImpl<Loop *> &LQ) {
  LQ.push_back(L);
  for (Loop *I : reverse(*L))
    addLoopIntoQueue(I, LQ);
}

bool llvm::runLoopPasses(Function &F, LoopInfo &LI,
                         ArrayRef<LoopPassBody> Passes) {
  // LoopInfo::iterator visits loops in reverse program order. Here,
  // reverse_iterator gives us a forward order, and the queue reverses the
  // order a third time by popping from the back.
  SmallVector<Loop *, 8> LQ;
  for (Loop *L : reverse(LI))
    addLoopIntoQueue(L, LQ);
  if (LQ.empty())
    return false;

  Module &M = *F.getParent();
  bool Changed = false;
  unsigned InstrCount, FunctionSize = 0;
  StringMap<std::pair<unsigned, unsigned>> FunctionToInstrCount;
  bool EmitICRemark = M.shouldEmitInstrCountChangedRemark();
  // Collect the initial size of the module and the function we're looking at.
  if (EmitICRemark) {
    InstrCount = PMDataManager::initSizeRemarkInfo(M, FunctionToInstrCount);
    FunctionSize = F.getInstructionCount();
  }
  while (!LQ.empty()) {
    Loop &L = *LQ.pop_back_val();
    for (const LoopPassBody &P : Passes) {
      Changed |= P.Run(L);
      if (EmitICRemark) {
        // Update the size of the function, emit a remark, and update the
        // size of the module.
        unsigned NewSize = F.getInstructionCount();
        if (NewSize != FunctionSize) {
          int64_t Delta = static_cast<int64_t>(NewSize) -
                          static_cast<int64_t>(FunctionSize);
          PMDataManager::emitInstrCountChangedRemark(
              P.Name, M, Delta, InstrCount, FunctionToInstrCount, &F);
          InstrCount = static_cast<int64_t>(InstrCount) + Delta;
          FunctionSize = NewSize;
        }
      }
      L.verifyLoop();
    }
  }
  return Changed;
}
