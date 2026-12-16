//===- RuntimeLibcallInfo.cpp ---------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/Analysis/RuntimeLibcallInfo.h"

using namespace llvm;

RTLIB::RuntimeLibcallsInfo RuntimeLibraryAnalysis::run(const Module &M) {
  return RTLIB::RuntimeLibcallsInfo(M, ABIName, VecLib);
}

PASS_INFO(RuntimeLibraryInfoWrapper, "Runtime Library Function Analysis", false,
          true)

RuntimeLibraryInfoWrapper::RuntimeLibraryInfoWrapper() : ImmutablePass(ID) {}

RuntimeLibraryInfoWrapper::RuntimeLibraryInfoWrapper(StringRef ABIName,
                                                     VectorLibrary VecLib)
    : ImmutablePass(ID), RTLA(ABIName, VecLib) {}

void RuntimeLibraryInfoWrapper::getAnalysisUsage(AnalysisUsage &AU) const {
  AU.setPreservesAll();
}
