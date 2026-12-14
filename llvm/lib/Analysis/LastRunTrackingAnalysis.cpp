//===- LastRunTrackingAnalysis.cpp - Avoid running redundant pass -*- C++ -*-=//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This is an analysis pass to track a set of passes that have been run, so that
// we can avoid running a pass again if there is no change since the last run of
// the pass.
//
//===----------------------------------------------------------------------===//

#include "llvm/Analysis/LastRunTrackingAnalysis.h"

using namespace llvm;

AnalysisKey LastRunTrackingAnalysis::Key;

LastRunTrackingInfo LastRunTrackingAnalysis::run(Function &F,
                                                 FunctionAnalysisManager &) {
  return LastRunTrackingInfo();
}

LastRunTrackingInfo LastRunTrackingAnalysis::run(Module &M,
                                                 ModuleAnalysisManager &) {
  return LastRunTrackingInfo();
}
