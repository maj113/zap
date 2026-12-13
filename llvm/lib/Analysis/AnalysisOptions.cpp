//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "AnalysisOptions.h"
#include "llvm/Analysis/BlockFrequencyInfo.h"
#include "llvm/Analysis/LoopInfo.h"
#include "llvm/IR/Module.h"

using namespace llvm;

const AnalysisOptions &llvm::getAnalysisOptions(const Module &M) {
  return getAnalysisOptions(M.getContext());
}

const AnalysisOptions &llvm::getAnalysisOptions(const Loop &L) {
  return getAnalysisOptions(L.getHeader()->getContext());
}
