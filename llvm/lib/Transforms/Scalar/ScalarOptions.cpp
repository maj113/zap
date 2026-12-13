//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "ScalarOptions.h"
#include "llvm/Analysis/LoopInfo.h"

using namespace llvm;

const ScalarOptions &llvm::getScalarOptions(const Loop &L) {
  return getScalarOptions(L.getHeader()->getContext());
}
