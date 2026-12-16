//===- LoopPass.h - Loop passes of code generation ------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Code generation runs its loop passes (loop strength reduction, the AArch64
// SVE shuffle optimizations) from function passes. A function pass that runs
// loop passes requires the analyses that they require, LoopInfo and the
// dominator tree, and preserves all analyses, as the loop pass manager that
// ran them did; its PassInfo has the runsLoopPasses flag.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_ANALYSIS_LOOPPASS_H
#define LLVM_ANALYSIS_LOOPPASS_H

#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/STLFunctionalExtras.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Compiler.h"

namespace llvm {

class Function;
class Loop;
class LoopInfo;

/// One loop pass: its name (for the size remarks) and its body, which returns
/// whether it changed the IR.
struct LoopPassBody {
  StringRef Name;
  function_ref<bool(Loop &)> Run;
};

/// Runs \p Passes on each loop of \p LI, all passes on one loop before the
/// next loop, in the order of the loop pass manager: the reverse of a preorder
/// walk of the loop nests, so inner loops come before their outer loop. Emits
/// the size remarks (-Rpass-analysis=size-info) of each pass. Returns whether
/// a pass changed the IR.
LLVM_ABI bool runLoopPasses(Function &F, LoopInfo &LI,
                            ArrayRef<LoopPassBody> Passes);

} // end namespace llvm

#endif
