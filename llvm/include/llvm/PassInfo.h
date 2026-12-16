//===- llvm/PassInfo.h - Pass Info class ------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines the PassInfo class.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_PASSINFO_H
#define LLVM_PASSINFO_H

#include "llvm/ADT/StringRef.h"
#include <cassert>

namespace llvm {

class Pass;

//===---------------------------------------------------------------------------
/// PassInfo class - The identity of a pass: each pass class has one constant
/// PassInfo, its static ID member, defined with the PASS_INFO macro. Its
/// address is the pass's AnalysisID.
///
class PassInfo {
public:
  using NormalCtor_t = Pass *(*)();

private:
  StringRef PassName;      // Nice name for Pass
  NormalCtor_t NormalCtor; // Creates the pass; null if it never is.
  bool IsCFGOnlyPass;      // Pass only looks at the CFG.
  bool IsAnalysis;         // True if an analysis pass.
  bool RunsLoopPasses;     // A function pass that runs loop passes.

public:
  constexpr PassInfo(StringRef name, NormalCtor_t normal, bool isCFGOnly,
                     bool is_analysis, bool runsLoopPasses = false)
      : PassName(name), NormalCtor(normal), IsCFGOnlyPass(isCFGOnly),
        IsAnalysis(is_analysis), RunsLoopPasses(runsLoopPasses) {}

  PassInfo(const PassInfo &) = delete;
  PassInfo &operator=(const PassInfo &) = delete;

  /// getPassName - Return the friendly name for the pass, never returns null
  StringRef getPassName() const { return PassName; }

  bool isAnalysis() const { return IsAnalysis; }

  /// isCFGOnlyPass - return true if this pass only looks at the CFG for the
  /// function.
  bool isCFGOnlyPass() const { return IsCFGOnlyPass; }

  /// Whether the pass is a function pass that runs loop passes
  /// (llvm/Analysis/LoopPass.h). The pass manager treats it as the loop pass
  /// manager that ran them: it is the last user of the module-level analyses
  /// that it uses (so they are freed after it unless a later pass of the same
  /// function pass manager uses them), and it emits the size remarks
  /// (-Rpass-analysis=size-info) of its passes, so the pass manager emits none
  /// for it.
  bool runsLoopPasses() const { return RunsLoopPasses; }

  /// createPass() - Use this method to create an instance of this pass.
  Pass *createPass() const {
    assert(NormalCtor && "Cannot call createPass on PassInfo without ctor!");
    return NormalCtor();
  }
};

} // end namespace llvm

#endif // LLVM_PASSINFO_H
